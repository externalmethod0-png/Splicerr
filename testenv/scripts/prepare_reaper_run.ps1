param(
  [string]$RunName = "",
  [string]$TemplateDir = "",
  [string]$RunRoot = "",
  [string]$StageDll = "",
  [string]$StageFrontendDir = "",
  [string]$AudioConfigSourceFile = ""
)

Set-StrictMode -Version Latest
$ErrorActionPreference = "Stop"

$repoRoot = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if ([string]::IsNullOrWhiteSpace($TemplateDir)) {
  $TemplateDir = Join-Path $repoRoot "testenv\\reaper"
}
if ([string]::IsNullOrWhiteSpace($RunRoot)) {
  $RunRoot = Join-Path $repoRoot "testenv"
}
if ([string]::IsNullOrWhiteSpace($StageDll)) {
  $StageDll = Join-Path $repoRoot "standalone-dist\\UserPlugins\\reaper_reasounds.dll"
}

if (!(Test-Path -LiteralPath $TemplateDir)) {
  throw "Template REAPER resource directory does not exist: $TemplateDir"
}
if (!(Test-Path -LiteralPath $RunRoot)) {
  throw "Run root does not exist: $RunRoot"
}
if (!(Test-Path -LiteralPath $StageDll)) {
  throw "Staged ReaSounds DLL does not exist: $StageDll"
}
if (![string]::IsNullOrWhiteSpace($StageFrontendDir)) {
  if (!(Test-Path -LiteralPath $StageFrontendDir)) {
    throw "Staged ReaSounds frontend directory does not exist: $StageFrontendDir"
  }
  if (!(Test-Path -LiteralPath (Join-Path $StageFrontendDir "index.html"))) {
    throw "Staged ReaSounds frontend index does not exist: $StageFrontendDir\\index.html"
  }
}

function New-RunName {
  return "reaper_run_reasounds_{0}" -f (Get-Date -Format "yyyyMMdd_HHmmss")
}

function Copy-TemplateTree {
  param(
    [string]$SourceDir,
    [string]$DestinationDir
  )

  $excludedNames = @(
    "reaper_reasounds.dll",
    "reasounds_runtime_diag.enable",
    "reasounds_runtime_diag.txt",
    "reasounds_runtime_test_command.txt",
    "reasounds_runtime_test_result.json",
    "reasounds_run_metadata.txt"
  )

  foreach ($directory in Get-ChildItem -LiteralPath $SourceDir -Recurse -Directory -ErrorAction SilentlyContinue) {
    $relativePath = $directory.FullName.Substring($SourceDir.Length).TrimStart('\')
    $targetPath = Join-Path $DestinationDir $relativePath
    if (!(Test-Path -LiteralPath $targetPath)) {
      New-Item -ItemType Directory -Path $targetPath | Out-Null
    }
  }

  foreach ($file in Get-ChildItem -LiteralPath $SourceDir -Recurse -File -ErrorAction SilentlyContinue) {
    if ($excludedNames -contains $file.Name) {
      continue
    }

    $relativePath = $file.FullName.Substring($SourceDir.Length).TrimStart('\')
    $targetPath = Join-Path $DestinationDir $relativePath
    $targetParent = Split-Path -Parent $targetPath
    if (!(Test-Path -LiteralPath $targetParent)) {
      New-Item -ItemType Directory -Path $targetParent | Out-Null
    }
    Copy-Item -LiteralPath $file.FullName -Destination $targetPath -Force
  }
}

function Copy-AudioConfigSection {
  param(
    [string]$SourceFile,
    [string]$TargetFile
  )

  if ([string]::IsNullOrWhiteSpace($SourceFile) -or
      [string]::IsNullOrWhiteSpace($TargetFile) -or
      !(Test-Path -LiteralPath $SourceFile) -or
      !(Test-Path -LiteralPath $TargetFile)) {
    return
  }

  $targetLines = [System.Collections.Generic.List[string]]::new()
  foreach ($line in Get-Content -LiteralPath $TargetFile) {
    [void]$targetLines.Add($line)
  }
  if ($targetLines -contains "[audioconfig]") {
    return
  }

  $sourceLines = Get-Content -LiteralPath $SourceFile
  $sectionStart = -1
  for ($index = 0; $index -lt $sourceLines.Count; $index++) {
    if ($sourceLines[$index] -eq "[audioconfig]") {
      $sectionStart = $index
      break
    }
  }
  if ($sectionStart -lt 0) {
    return
  }

  $sectionLines = [System.Collections.Generic.List[string]]::new()
  for ($index = $sectionStart; $index -lt $sourceLines.Count; $index++) {
    $line = $sourceLines[$index]
    if ($index -gt $sectionStart -and $line.StartsWith("[")) {
      break
    }
    [void]$sectionLines.Add($line)
  }
  if ($sectionLines.Count -eq 0) {
    return
  }

  if ($targetLines.Count -gt 0 -and $targetLines[$targetLines.Count - 1] -ne "") {
    [void]$targetLines.Add("")
  }
  foreach ($line in $sectionLines) {
    [void]$targetLines.Add($line)
  }
  Set-Content -LiteralPath $TargetFile -Value $targetLines -Encoding ASCII
}

function Copy-FrontendApp {
  param(
    [string]$SourceDir,
    [string]$DestinationDir
  )

  if (Test-Path -LiteralPath $DestinationDir) {
    Remove-Item -LiteralPath $DestinationDir -Recurse -Force
  }

  New-Item -ItemType Directory -Path $DestinationDir | Out-Null

  foreach ($item in Get-ChildItem -LiteralPath $SourceDir -Force -ErrorAction SilentlyContinue) {
    if ($item.Name -eq "native-host") {
      continue
    }

    Copy-Item `
      -LiteralPath $item.FullName `
      -Destination (Join-Path $DestinationDir $item.Name) `
      -Recurse `
      -Force
  }
}

if ([string]::IsNullOrWhiteSpace($RunName)) {
  $RunName = New-RunName
}

$runDir = Join-Path $RunRoot $RunName
if (Test-Path -LiteralPath $runDir) {
  throw "Run directory already exists: $runDir"
}

New-Item -ItemType Directory -Path $runDir | Out-Null
Copy-TemplateTree -SourceDir $TemplateDir -DestinationDir $runDir

$configFile = Join-Path $runDir "REAPER.ini"
if (!(Test-Path -LiteralPath $configFile)) {
  Set-Content -LiteralPath $configFile -Value @("[reaper]") -Encoding ASCII
}

Copy-AudioConfigSection -SourceFile $AudioConfigSourceFile -TargetFile $configFile

if (![string]::IsNullOrWhiteSpace($AudioConfigSourceFile)) {
  $audioConfigDirectory = Split-Path -Parent $AudioConfigSourceFile
  if (![string]::IsNullOrWhiteSpace($audioConfigDirectory)) {
    $regInfoSourceFile = Join-Path $audioConfigDirectory "reaper-reginfo2.ini"
    $licenseSourceFile = Join-Path $audioConfigDirectory "reaper-license.rk"
    if (Test-Path -LiteralPath $regInfoSourceFile) {
      Copy-Item -LiteralPath $regInfoSourceFile -Destination (Join-Path $runDir "reaper-reginfo2.ini") -Force
    }
    if (Test-Path -LiteralPath $licenseSourceFile) {
      Copy-Item -LiteralPath $licenseSourceFile -Destination (Join-Path $runDir "reaper-license.rk") -Force
    }
  }
}

$userPluginsDir = Join-Path $runDir "UserPlugins"
if (!(Test-Path -LiteralPath $userPluginsDir)) {
  New-Item -ItemType Directory -Path $userPluginsDir | Out-Null
}
Copy-Item -LiteralPath $StageDll -Destination (Join-Path $userPluginsDir "reaper_reasounds.dll") -Force

if (![string]::IsNullOrWhiteSpace($StageFrontendDir)) {
  Copy-FrontendApp -SourceDir $StageFrontendDir -DestinationDir (Join-Path $runDir "ReaSoundsApp")
}

New-Item -ItemType File -Path (Join-Path $runDir "reasounds_runtime_diag.enable") -Force | Out-Null

Write-Output $runDir
