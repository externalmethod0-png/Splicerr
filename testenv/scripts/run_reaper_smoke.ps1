param(
  [string]$ReaperExe = "",
  [string]$ProjectFile = "",
  [string]$Query = "kick",
  [string]$RunName = "",
  [string]$TemplateDir = "",
  [string]$RunRoot = "",
  [string]$StageDll = "",
  [string]$StageFrontendDir = "",
  [string]$AudioConfigSourceFile = "",
  [int]$ResultWaitMs = 120000,
  [int]$ProjectWindowWaitMs = 45000,
  [switch]$CloseWhenDone
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

Add-Type -AssemblyName System.Windows.Forms
Add-Type -AssemblyName Microsoft.VisualBasic
Add-Type @"
using System;
using System.Runtime.InteropServices;

public static class ReaSoundsWin32 {
  [DllImport("user32.dll")]
  public static extern bool SetForegroundWindow(IntPtr hWnd);

  [DllImport("user32.dll")]
  public static extern bool ShowWindowAsync(IntPtr hWnd, int nCmdShow);
}
"@

function Focus-ReaperWindow {
  param(
    [System.Diagnostics.Process]$Process,
    [IntPtr]$WindowHandle
  )

  if (!$Process -or $Process.HasExited -or $WindowHandle -eq [IntPtr]::Zero) {
    return $false
  }

  [ReaSoundsWin32]::ShowWindowAsync($WindowHandle, 9) | Out-Null
  Start-Sleep -Milliseconds 150
  try {
    [Microsoft.VisualBasic.Interaction]::AppActivate($Process.Id) | Out-Null
  } catch {
  }
  Start-Sleep -Milliseconds 150
  [ReaSoundsWin32]::SetForegroundWindow($WindowHandle) | Out-Null
  Start-Sleep -Milliseconds 150
  return $true
}

function Wait-ForProjectWindow {
  param(
    [System.Diagnostics.Process]$Process,
    [string]$ExpectedTitleFragment,
    [int]$TimeoutMs
  )

  $deadline = (Get-Date).AddMilliseconds($TimeoutMs)
  $windowTitle = ""
  while ((Get-Date) -lt $deadline) {
    Start-Sleep -Milliseconds 250
    $Process.Refresh()
    if ($Process.HasExited) {
      throw "REAPER exited before the project window became ready."
    }
    if ($Process.MainWindowHandle -eq 0) {
      continue
    }

    $windowTitle = [string]$Process.MainWindowTitle
    if ($windowTitle -like "*EVALUATION LICENSE*") {
      Focus-ReaperWindow -Process $Process -WindowHandle ([IntPtr]$Process.MainWindowHandle) | Out-Null
      [System.Windows.Forms.SendKeys]::SendWait("{ENTER}")
      Start-Sleep -Milliseconds 1000
      continue
    }

    if ($windowTitle -like "*$ExpectedTitleFragment*") {
      return @{
        Handle = [IntPtr]$Process.MainWindowHandle
        Title = $windowTitle
      }
    }
  }

  throw "REAPER project window did not become ready within timeout. expected_fragment=$ExpectedTitleFragment actual_title=$windowTitle"
}

function Wait-ForResultFile {
  param(
    [string]$Path,
    [int]$TimeoutMs
  )

  $deadline = (Get-Date).AddMilliseconds($TimeoutMs)
  while ((Get-Date) -lt $deadline) {
    if (Test-Path -LiteralPath $Path) {
      try {
        $json = Get-Content -LiteralPath $Path -Raw | ConvertFrom-Json
        if ($json.status -and $json.status -ne "pending" -and $json.status -ne "waiting_for_frontend" -and $json.status -ne "running") {
          return $json
        }
      } catch {
      }
    }
    Start-Sleep -Milliseconds 250
  }

  throw "Runtime smoke result file was not produced within timeout: $Path"
}

function Write-RunMetadata {
  param(
    [string]$Path,
    [string]$RunDirectory,
    [string]$ProjectPath,
    [string]$ReaperPath,
    [string]$QueryText,
    [string]$ResultPath,
    [string]$DiagPath,
    [string]$WindowTitle,
    [int]$WindowDetectElapsedMs,
    [string]$FailureReason,
    [System.Diagnostics.Stopwatch]$Timer,
    [DateTime]$StartedAtUtc
  )

  $metadata = @(
    "run_dir=$RunDirectory"
    "project_file=$ProjectPath"
    "reaper_exe=$ReaperPath"
    "query=$QueryText"
    "result_file=$ResultPath"
    "diag_file=$DiagPath"
    "window_title=$WindowTitle"
    "window_detect_elapsed_ms=$WindowDetectElapsedMs"
    "started_utc=$($StartedAtUtc.ToString("o"))"
    "finished_utc=$([DateTime]::UtcNow.ToString("o"))"
    "elapsed_ms=$($Timer.ElapsedMilliseconds)"
    "status=$(if ([string]::IsNullOrWhiteSpace($FailureReason)) { 'success' } else { 'failure' })"
    "failure_reason=$FailureReason"
  )
  Set-Content -LiteralPath $Path -Value $metadata -Encoding ASCII
}

$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if ([string]::IsNullOrWhiteSpace($ReaperExe)) {
  $ReaperExe = Join-Path $repoRoot "testenv\\reaper-bin\\reaper.exe"
}
if ([string]::IsNullOrWhiteSpace($ProjectFile)) {
  $ProjectFile = Join-Path $repoRoot "testenv\\projects\\reasounds_smoke_project.rpp"
}

if (!(Test-Path -LiteralPath $ReaperExe)) {
  throw "REAPER executable does not exist: $ReaperExe"
}
if (!(Test-Path -LiteralPath $ProjectFile)) {
  throw "Project file does not exist: $ProjectFile"
}

$prepareScript = Join-Path $PSScriptRoot "prepare_reaper_run.ps1"
$runDir = & $prepareScript `
  -RunName $RunName `
  -TemplateDir $TemplateDir `
  -RunRoot $RunRoot `
  -StageDll $StageDll `
  -StageFrontendDir $StageFrontendDir `
  -AudioConfigSourceFile $AudioConfigSourceFile

$configFile = Join-Path $runDir "REAPER.ini"
$diagPath = Join-Path $runDir "reasounds_runtime_diag.txt"
$resultPath = Join-Path $runDir "reasounds_runtime_test_result.json"
$metadataPath = Join-Path $runDir "reasounds_run_metadata.txt"
$commandPath = Join-Path $runDir "reasounds_runtime_test_command.txt"

$commandJson = @{
  command = "smoke_search_save_insert"
  query = $Query
  timeoutMs = $ResultWaitMs
} | ConvertTo-Json -Compress
Set-Content -LiteralPath $commandPath -Value $commandJson -Encoding ASCII

$arguments = @("-newinst", "-cfgfile", $configFile, $ProjectFile)
$process = Start-Process -FilePath $ReaperExe -ArgumentList $arguments -PassThru
$stopwatch = [System.Diagnostics.Stopwatch]::StartNew()
$startedUtc = [DateTime]::UtcNow
$windowHandle = [IntPtr]::Zero
$windowTitle = ""
$windowDetectElapsedMs = 0
$failureReason = ""

try {
  $expectedTitleFragment = [System.IO.Path]::GetFileNameWithoutExtension($ProjectFile)
  try {
    $windowInfo = Wait-ForProjectWindow -Process $process -ExpectedTitleFragment $expectedTitleFragment -TimeoutMs $ProjectWindowWaitMs
    $windowHandle = [IntPtr]$windowInfo.Handle
    $windowTitle = [string]$windowInfo.Title
    $windowDetectElapsedMs = $stopwatch.ElapsedMilliseconds
  } catch {
    $process.Refresh()
    if (!$process.HasExited) {
      $windowHandle = [IntPtr]$process.MainWindowHandle
      $windowTitle = [string]$process.MainWindowTitle
    }
  }

  $result = Wait-ForResultFile -Path $resultPath -TimeoutMs $ResultWaitMs

  if ($result.status -ne "success" -or -not $result.success) {
    $failureReason = if ($result.lastError) { [string]$result.lastError } else { "Runtime smoke reported failure." }
    throw $failureReason
  }

  $stopwatch.Stop()
  Write-RunMetadata `
    -Path $metadataPath `
    -RunDirectory $runDir `
    -ProjectPath $ProjectFile `
    -ReaperPath $ReaperExe `
    -QueryText $Query `
    -ResultPath $resultPath `
    -DiagPath $diagPath `
    -WindowTitle $windowTitle `
    -WindowDetectElapsedMs $windowDetectElapsedMs `
    -FailureReason $failureReason `
    -Timer $stopwatch `
    -StartedAtUtc $startedUtc

  Write-Output "run_dir=$runDir"
  Write-Output "result_file=$resultPath"
  Write-Output "diag_file=$diagPath"
  Get-Content -LiteralPath $resultPath
}
catch {
  $failureReason = $_.Exception.Message
  if ($stopwatch.IsRunning) {
    $stopwatch.Stop()
  }
  Write-RunMetadata `
    -Path $metadataPath `
    -RunDirectory $runDir `
    -ProjectPath $ProjectFile `
    -ReaperPath $ReaperExe `
    -QueryText $Query `
    -ResultPath $resultPath `
    -DiagPath $diagPath `
    -WindowTitle $windowTitle `
    -WindowDetectElapsedMs $windowDetectElapsedMs `
    -FailureReason $failureReason `
    -Timer $stopwatch `
    -StartedAtUtc $startedUtc
  throw
}
finally {
  if ($CloseWhenDone -and $process -and !$process.HasExited) {
    Focus-ReaperWindow -Process $process -WindowHandle ([IntPtr]$process.MainWindowHandle) | Out-Null
    Start-Sleep -Milliseconds 300
    [System.Windows.Forms.SendKeys]::SendWait("%{F4}")
    Start-Sleep -Milliseconds 700
    [System.Windows.Forms.SendKeys]::SendWait("n")
    $process.WaitForExit(5000) | Out-Null
  }
}
