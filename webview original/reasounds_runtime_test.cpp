#define RWV_WITH_WEBVIEW2
#include "predef.h"

#include "reasounds_runtime_test.h"

#include "api.h"
#include "globals.h"
#include "helpers.h"
#include "log.h"
#include "WDL/jsonparse.h"

#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <sstream>

namespace {

namespace fs = std::filesystem;

constexpr const char* kRuntimeCommandFileName = "reasounds_runtime_test_command.txt";
constexpr const char* kRuntimeDiagEnableFileName = "reasounds_runtime_diag.enable";
constexpr const char* kRuntimeDiagFileName = "reasounds_runtime_diag.txt";
constexpr const char* kRuntimeResultFileName = "reasounds_runtime_test_result.json";
constexpr DWORD kRuntimePollIntervalMs = 250;
constexpr int kDefaultRuntimeTimeoutMs = 45000;

struct RuntimeCommandSpec {
  std::string command = "smoke_search_save_insert";
  std::string query = "kick";
  int timeoutMs = kDefaultRuntimeTimeoutMs;
};

struct RuntimeHarnessState {
  bool commandLoaded = false;
  bool commandStarted = false;
  bool diagEnabled = false;
  bool executeInFlight = false;
  bool lastRunSucceeded = false;
  bool resultWritten = false;
  DWORD lastPollTick = 0;
  DWORD startedTick = 0;
  int itemCountAfter = 0;
  int itemCountBefore = 0;
  int projectStateAfter = 0;
  int projectStateBefore = 0;
  std::string commandError;
  std::string commandRaw;
  std::string lastFrontendProbeJson;
  std::string lastJsStateJson;
  std::string projectPath;
  std::string savedPath;
  std::string status = "idle";
  RuntimeCommandSpec spec;
};

RuntimeHarnessState g_runtimeHarness;

std::string Trim(std::string value)
{
  const size_t first = value.find_first_not_of(" \t\r\n");
  if (first == std::string::npos)
  {
    return {};
  }

  const size_t last = value.find_last_not_of(" \t\r\n");
  return value.substr(first, last - first + 1);
}

std::string ToLower(std::string value)
{
  std::transform(
    value.begin(),
    value.end(),
    value.begin(),
    [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return value;
}

std::string JsonEscape(const std::string& value)
{
  std::string out;
  out.reserve(value.size() + 16);

  for (unsigned char ch : value)
  {
    switch (ch)
    {
      case '\\': out += "\\\\"; break;
      case '"': out += "\\\""; break;
      case '\b': out += "\\b"; break;
      case '\f': out += "\\f"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (ch < 0x20)
        {
          char buffer[8];
          snprintf(buffer, sizeof(buffer), "\\u%04x", static_cast<unsigned int>(ch));
          out += buffer;
        }
        else
        {
          out.push_back(static_cast<char>(ch));
        }
        break;
    }
  }

  return out;
}

std::string JsonString(const std::string& value)
{
  return std::string("\"") + JsonEscape(value) + "\"";
}

std::string JsonBool(bool value)
{
  return value ? "true" : "false";
}

std::string ReadCurrentProjectPathForRuntime()
{
  char buffer[4096] = {};

  if (EnumProjects)
  {
    EnumProjects(-1, buffer, static_cast<int>(sizeof(buffer)));
    if (buffer[0])
    {
      return buffer;
    }
  }

  if (GetProjectPathEx)
  {
    GetProjectPathEx(nullptr, buffer, static_cast<int>(sizeof(buffer)));
    if (buffer[0])
    {
      return buffer;
    }
  }

  if (GetProjectPath)
  {
    GetProjectPath(buffer, static_cast<int>(sizeof(buffer)));
  }

  return buffer;
}

std::optional<fs::path> GetResourceDirectoryFs()
{
  const char* resourcePath = GetResourcePath ? GetResourcePath() : nullptr;
  if (!resourcePath || !resourcePath[0])
  {
    return std::nullopt;
  }

  return fs::u8path(resourcePath);
}

std::optional<fs::path> GetRuntimeFilePath(const char* fileName)
{
  const std::optional<fs::path> resourceDirectory = GetResourceDirectoryFs();
  if (!resourceDirectory || !fileName || !fileName[0])
  {
    return std::nullopt;
  }

  return *resourceDirectory / fileName;
}

bool ReadTextFile(const fs::path& path, std::string& outText)
{
  outText.clear();

  std::ifstream input(path, std::ios::binary);
  if (!input)
  {
    return false;
  }

  std::ostringstream buffer;
  buffer << input.rdbuf();
  outText = buffer.str();
  return true;
}

bool WriteTextFile(const fs::path& path, const std::string& text)
{
  std::error_code error;
  const fs::path parentPath = path.parent_path();
  if (!parentPath.empty())
  {
    fs::create_directories(parentPath, error);
  }

  std::ofstream output(path, std::ios::binary | std::ios::trunc);
  if (!output)
  {
    return false;
  }

  output << text;
  return output.good();
}

bool RuntimeFileExists(const fs::path& path)
{
  std::error_code error;
  return fs::exists(path, error);
}

std::string GetElementString(const wdl_json_element* element)
{
  if (!element)
  {
    return {};
  }

  const char* value = element->get_string_value(true);
  return value ? value : std::string();
}

int GetElementInt(const wdl_json_element* element, int fallback = 0)
{
  const std::string raw = GetElementString(element);
  if (raw.empty())
  {
    return fallback;
  }

  char* end = nullptr;
  const long parsed = std::strtol(raw.c_str(), &end, 10);
  if (end == raw.c_str())
  {
    return fallback;
  }

  return static_cast<int>(parsed);
}

wdl_json_element* GetObjectItem(wdl_json_element* element, const char* name)
{
  if (!element || !element->is_object() || !name || !name[0])
  {
    return nullptr;
  }

  return element->get_item_by_name(name);
}

RuntimeCommandSpec ParseRuntimeCommand(const std::string& rawCommand, std::string& errorMessage)
{
  RuntimeCommandSpec spec;
  errorMessage.clear();

  const std::string trimmed = Trim(rawCommand);
  if (trimmed.empty())
  {
    errorMessage = "Runtime command file is empty.";
    return spec;
  }

  if (trimmed.front() != '{')
  {
    spec.query = trimmed;
    return spec;
  }

  wdl_json_parser parser;
  wdl_json_element* root = parser.parse(trimmed.c_str(), static_cast<int>(trimmed.size()));
  if (!root || !root->is_object())
  {
    errorMessage = "Runtime command file is not valid JSON.";
    return spec;
  }

  const std::string command = GetElementString(GetObjectItem(root, "command"));
  const std::string query = GetElementString(GetObjectItem(root, "query"));
  const int timeoutMs = GetElementInt(GetObjectItem(root, "timeoutMs"), kDefaultRuntimeTimeoutMs);

  if (!command.empty())
  {
    spec.command = command;
  }

  if (!query.empty())
  {
    spec.query = query;
  }

  spec.timeoutMs = timeoutMs > 0 ? timeoutMs : kDefaultRuntimeTimeoutMs;
  return spec;
}

std::string BuildInjectedSmokeScript(const RuntimeCommandSpec& spec)
{
  const std::string configJson =
    std::string("{\"query\":") + JsonString(spec.query) +
    ",\"timeoutMs\":" + std::to_string(spec.timeoutMs) +
    "}";

  return
    "(function(){"
      "window.__reasoundsRuntimeTestState={status:'running',command:'smoke_search_save_insert',query:" + JsonString(spec.query) + "};"
      "(async function(){"
        "try{"
          "const result=await window.ReaSoundsTestApi.runSmoke(" + configJson + ");"
          "window.__reasoundsRuntimeTestState={status:'success',result:result};"
        "}catch(error){"
          "const detail=(error&&(error.stack||error.message))?(error.stack||error.message):String(error);"
          "window.__reasoundsRuntimeTestState={status:'failure',error:detail};"
        "}"
      "})();"
      "return true;"
    "})();";
}

std::string BuildFrontendReadyScript()
{
  return
    "(function(){"
      "return {"
        "hasBrowserPage:!!document.querySelector('[data-reasounds-page=\"browser\"]'),"
        "hasTestApi:!!window.ReaSoundsTestApi,"
        "href:String(window.location && window.location.href || ''),"
        "pathname:String(window.location && window.location.pathname || ''),"
        "readyState:String(document.readyState || '')"
      "};"
    "})();";
}

std::string BuildPollSmokeScript()
{
  return "(function(){ return window.__reasoundsRuntimeTestState || null; })();";
}

bool ExecuteScriptOnDefaultInstance(
  const std::string& script,
  const std::function<void(HRESULT, const std::string&)>& onComplete)
{
  WebViewInstanceRecord* record = GetInstanceById("wv_default");
  if (!record || !record->webview)
  {
    return false;
  }

  const std::wstring scriptWide = Widen(script);
  HRESULT hr = record->webview->ExecuteScript(
    scriptWide.c_str(),
    Microsoft::WRL::Callback<ICoreWebView2ExecuteScriptCompletedHandler>(
      [onComplete](HRESULT errorCode, PCWSTR resultObjectAsJson) -> HRESULT {
        std::string resultJson;
        if (resultObjectAsJson)
        {
          resultJson = Narrow(std::wstring(resultObjectAsJson));
        }

        onComplete(errorCode, resultJson);
        return S_OK;
      }).Get());

  return SUCCEEDED(hr);
}

bool IsRunnableProjectPath(const std::string& projectPath)
{
  if (projectPath.empty())
  {
    return false;
  }

  return ToLower(fs::path(projectPath).extension().string()) == ".rpp";
}

bool ParseBoolScriptResult(const std::string& resultJson)
{
  return Trim(resultJson) == "true";
}

bool ReadFrontendProbe(
  const std::string& probeJson,
  bool& hasTestApi,
  bool& hasBrowserPage,
  std::string& pathname)
{
  hasTestApi = false;
  hasBrowserPage = false;
  pathname.clear();

  wdl_json_parser parser;
  wdl_json_element* root = parser.parse(probeJson.c_str(), static_cast<int>(probeJson.size()));
  if (!root || !root->is_object())
  {
    return false;
  }

  hasBrowserPage = GetElementString(GetObjectItem(root, "hasBrowserPage")) == "true";
  hasTestApi = GetElementString(GetObjectItem(root, "hasTestApi")) == "true";
  pathname = GetElementString(GetObjectItem(root, "pathname"));
  return true;
}

bool ParseRuntimeStatus(const std::string& jsStateJson, std::string& status, std::string& errorMessage)
{
  status.clear();
  errorMessage.clear();

  wdl_json_parser parser;
  wdl_json_element* root = parser.parse(jsStateJson.c_str(), static_cast<int>(jsStateJson.size()));
  if (!root || !root->is_object())
  {
    errorMessage = "Runtime smoke state is not a JSON object.";
    return false;
  }

  status = GetElementString(GetObjectItem(root, "status"));
  errorMessage = GetElementString(GetObjectItem(root, "error"));
  return !status.empty();
}

bool ReadSmokeResultFields(
  const std::string& jsStateJson,
  std::string& outSavedPath,
  bool& outPreviewOk,
  std::string& outPreviewError)
{
  outSavedPath.clear();
  outPreviewOk = false;
  outPreviewError.clear();

  wdl_json_parser parser;
  wdl_json_element* root = parser.parse(jsStateJson.c_str(), static_cast<int>(jsStateJson.size()));
  if (!root || !root->is_object())
  {
    return false;
  }

  wdl_json_element* result = GetObjectItem(root, "result");
  if (!result || !result->is_object())
  {
    return false;
  }

  outSavedPath = GetElementString(GetObjectItem(result, "savedPath"));
  outPreviewOk = GetElementString(GetObjectItem(result, "previewOk")) == "true";
  outPreviewError = GetElementString(GetObjectItem(result, "previewError"));
  return true;
}

void WriteRuntimeResultFile()
{
  const std::optional<fs::path> resultPath = GetRuntimeFilePath(kRuntimeResultFileName);
  if (!resultPath)
  {
    return;
  }

  const bool savedFileExists =
    !g_runtimeHarness.savedPath.empty() &&
    RuntimeFileExists(fs::u8path(g_runtimeHarness.savedPath));

  const std::string resultJson =
    std::string("{\"command\":") + JsonString(g_runtimeHarness.spec.command) +
    ",\"itemCountAfter\":" + std::to_string(g_runtimeHarness.itemCountAfter) +
    ",\"itemCountBefore\":" + std::to_string(g_runtimeHarness.itemCountBefore) +
    ",\"jsState\":" + (g_runtimeHarness.lastJsStateJson.empty() ? "null" : g_runtimeHarness.lastJsStateJson) +
    ",\"lastError\":" + JsonString(g_runtimeHarness.commandError) +
    ",\"projectPath\":" + JsonString(g_runtimeHarness.projectPath) +
    ",\"projectStateAfter\":" + std::to_string(g_runtimeHarness.projectStateAfter) +
    ",\"projectStateBefore\":" + std::to_string(g_runtimeHarness.projectStateBefore) +
    ",\"query\":" + JsonString(g_runtimeHarness.spec.query) +
    ",\"savedFileExists\":" + JsonBool(savedFileExists) +
    ",\"savedPath\":" + JsonString(g_runtimeHarness.savedPath) +
    ",\"status\":" + JsonString(g_runtimeHarness.status) +
    ",\"success\":" + JsonBool(g_runtimeHarness.lastRunSucceeded) +
    "}";

  WriteTextFile(*resultPath, resultJson);
}

void FinalizeRuntimeCommand(bool success, const std::string& errorMessage = {})
{
  g_runtimeHarness.commandStarted = false;
  g_runtimeHarness.executeInFlight = false;
  g_runtimeHarness.itemCountAfter = CountMediaItems ? CountMediaItems(nullptr) : 0;
  g_runtimeHarness.projectStateAfter =
    GetProjectStateChangeCount ? GetProjectStateChangeCount(nullptr) : 0;

  std::string finalError = errorMessage;
  bool finalSuccess = success;

  if (finalSuccess)
  {
    const bool savedFileExists =
      !g_runtimeHarness.savedPath.empty() &&
      RuntimeFileExists(fs::u8path(g_runtimeHarness.savedPath));
    if (!savedFileExists)
    {
      finalSuccess = false;
      finalError = "Runtime smoke finished, but the rendered WAV was not written to disk.";
    }
    else if (g_runtimeHarness.itemCountAfter <= g_runtimeHarness.itemCountBefore)
    {
      finalSuccess = false;
      finalError = "Runtime smoke finished, but InsertMedia did not add a project media item.";
    }
  }

  g_runtimeHarness.lastRunSucceeded = finalSuccess;
  g_runtimeHarness.resultWritten = true;
  g_runtimeHarness.status = finalSuccess ? "success" : "failure";
  g_runtimeHarness.commandError = finalError;
  WriteRuntimeResultFile();
}

void WriteRuntimeDiagnostics()
{
  if (!g_runtimeHarness.diagEnabled && !g_runtimeHarness.commandLoaded)
  {
    return;
  }

  const std::optional<fs::path> diagPath = GetRuntimeFilePath(kRuntimeDiagFileName);
  if (!diagPath)
  {
    return;
  }

  WebViewInstanceRecord* record = GetInstanceById("wv_default");
  const bool windowExists = record && record->hwnd && IsWindow(record->hwnd);
  const bool windowVisible = windowExists && IsWindowVisible(record->hwnd);

  std::ostringstream diag;
  diag
    << "command_loaded=" << (g_runtimeHarness.commandLoaded ? 1 : 0) << "\n"
    << "command_started=" << (g_runtimeHarness.commandStarted ? 1 : 0) << "\n"
    << "command_status=" << g_runtimeHarness.status << "\n"
    << "execute_in_flight=" << (g_runtimeHarness.executeInFlight ? 1 : 0) << "\n"
    << "item_count_after=" << g_runtimeHarness.itemCountAfter << "\n"
    << "item_count_before=" << g_runtimeHarness.itemCountBefore << "\n"
    << "last_error=" << g_runtimeHarness.commandError << "\n"
    << "last_frontend_probe_json=" << g_runtimeHarness.lastFrontendProbeJson << "\n"
    << "last_js_state_json=" << g_runtimeHarness.lastJsStateJson << "\n"
    << "last_query=" << g_runtimeHarness.spec.query << "\n"
    << "last_saved_path=" << g_runtimeHarness.savedPath << "\n"
    << "project_path=" << g_runtimeHarness.projectPath << "\n"
    << "result_written=" << (g_runtimeHarness.resultWritten ? 1 : 0) << "\n"
    << "window_exists=" << (windowExists ? 1 : 0) << "\n"
    << "window_visible=" << (windowVisible ? 1 : 0) << "\n";

  WriteTextFile(*diagPath, diag.str());
}

void UpdateRuntimeDiagEnabled()
{
  const std::optional<fs::path> enablePath = GetRuntimeFilePath(kRuntimeDiagEnableFileName);
  g_runtimeHarness.diagEnabled = enablePath && RuntimeFileExists(*enablePath);
}

void LoadRuntimeCommandIfNeeded()
{
  if (g_runtimeHarness.commandLoaded)
  {
    return;
  }

  const std::optional<fs::path> commandPath = GetRuntimeFilePath(kRuntimeCommandFileName);
  if (!commandPath || !RuntimeFileExists(*commandPath))
  {
    return;
  }

  std::string commandText;
  if (!ReadTextFile(*commandPath, commandText))
  {
    g_runtimeHarness.commandLoaded = true;
    g_runtimeHarness.status = "failure";
    g_runtimeHarness.commandError = "Failed to read runtime command file.";
    WriteRuntimeResultFile();
    return;
  }

  std::string parseError;
  g_runtimeHarness.spec = ParseRuntimeCommand(commandText, parseError);
  g_runtimeHarness.commandRaw = commandText;
  g_runtimeHarness.commandLoaded = true;
  g_runtimeHarness.status = parseError.empty() ? "pending" : "failure";
  g_runtimeHarness.commandError = parseError;

  if (!parseError.empty())
  {
    WriteRuntimeResultFile();
  }
}

void InjectRuntimeSmokeScript()
{
  if (g_runtimeHarness.executeInFlight)
  {
    return;
  }

  g_runtimeHarness.executeInFlight = true;
  const bool started = ExecuteScriptOnDefaultInstance(
    BuildInjectedSmokeScript(g_runtimeHarness.spec),
    [](HRESULT errorCode, const std::string&) {
      g_runtimeHarness.executeInFlight = false;

      if (FAILED(errorCode))
      {
        FinalizeRuntimeCommand(false, "Failed to inject the runtime smoke script into WebView.");
        return;
      }

      g_runtimeHarness.status = "running";
    });

  if (!started)
  {
    g_runtimeHarness.executeInFlight = false;
  }
}

void PollFrontendReady()
{
  if (g_runtimeHarness.executeInFlight)
  {
    return;
  }

  g_runtimeHarness.executeInFlight = true;
  const bool started = ExecuteScriptOnDefaultInstance(
    BuildFrontendReadyScript(),
    [](HRESULT errorCode, const std::string& resultJson) {
      g_runtimeHarness.executeInFlight = false;

      if (FAILED(errorCode))
      {
        return;
      }

      g_runtimeHarness.lastFrontendProbeJson = Trim(resultJson);

      bool hasTestApi = false;
      bool hasBrowserPage = false;
      std::string pathname;
      if (ReadFrontendProbe(
            g_runtimeHarness.lastFrontendProbeJson,
            hasTestApi,
            hasBrowserPage,
            pathname))
      {
        if (!pathname.empty() && pathname != "/")
        {
          FinalizeRuntimeCommand(
            false,
            std::string("Frontend opened the wrong route: ") + pathname);
          return;
        }

        if (hasTestApi && hasBrowserPage)
        {
          InjectRuntimeSmokeScript();
        }
      }
    });

  if (!started)
  {
    g_runtimeHarness.executeInFlight = false;
  }
}

void PollRuntimeSmokeState()
{
  if (g_runtimeHarness.executeInFlight)
  {
    return;
  }

  g_runtimeHarness.executeInFlight = true;
  const bool started = ExecuteScriptOnDefaultInstance(
    BuildPollSmokeScript(),
    [](HRESULT errorCode, const std::string& resultJson) {
      g_runtimeHarness.executeInFlight = false;

      if (FAILED(errorCode))
      {
        FinalizeRuntimeCommand(false, "ExecuteScript poll failed.");
        return;
      }

      const std::string trimmed = Trim(resultJson);
      if (trimmed.empty() || trimmed == "null")
      {
        return;
      }

      g_runtimeHarness.lastJsStateJson = trimmed;

      std::string status;
      std::string errorMessage;
      if (!ParseRuntimeStatus(trimmed, status, errorMessage))
      {
        FinalizeRuntimeCommand(false, "Runtime smoke status payload is invalid.");
        return;
      }

      if (status == "running")
      {
        return;
      }

      if (status == "success")
      {
        bool previewOk = false;
        std::string previewError;
        if (!ReadSmokeResultFields(trimmed, g_runtimeHarness.savedPath, previewOk, previewError))
        {
          FinalizeRuntimeCommand(false, "Runtime smoke did not return a valid result payload.");
          return;
        }

        if (!previewOk)
        {
          FinalizeRuntimeCommand(
            false,
            previewError.empty()
              ? "Runtime smoke rendered and inserted audio, but preview playback did not succeed."
              : previewError);
          return;
        }

        FinalizeRuntimeCommand(true);
        return;
      }

      FinalizeRuntimeCommand(
        false,
        errorMessage.empty() ? "Runtime smoke reported failure." : errorMessage);
    });

  if (!started)
  {
    g_runtimeHarness.executeInFlight = false;
  }
}

void StartRuntimeSmokeIfReady()
{
  if (!g_runtimeHarness.commandLoaded ||
      g_runtimeHarness.commandStarted ||
      g_runtimeHarness.status == "failure" ||
      g_runtimeHarness.status == "success")
  {
    return;
  }

  const std::string projectPath = ReadCurrentProjectPathForRuntime();
  if (!IsRunnableProjectPath(projectPath))
  {
    return;
  }

  g_runtimeHarness.projectPath = projectPath;
  g_runtimeHarness.commandStarted = true;
  g_runtimeHarness.executeInFlight = false;
  g_runtimeHarness.startedTick = GetTickCount();
  g_runtimeHarness.status = "waiting_for_frontend";
  g_runtimeHarness.itemCountBefore = CountMediaItems ? CountMediaItems(nullptr) : 0;
  g_runtimeHarness.projectStateBefore =
    GetProjectStateChangeCount ? GetProjectStateChangeCount(nullptr) : 0;

  API_WEBVIEW_Navigate(
    "",
    "{\"InstanceId\":\"wv_default\",\"ShowPanel\":\"always\",\"SetTitle\":\"ReaSounds\"}");
}

void TickRuntimeSmokeCommand()
{
  if (!g_runtimeHarness.commandStarted)
  {
    return;
  }

  const DWORD now = GetTickCount();
  if (now - g_runtimeHarness.startedTick > static_cast<DWORD>(g_runtimeHarness.spec.timeoutMs))
  {
    FinalizeRuntimeCommand(false, "Runtime smoke timed out.");
    return;
  }

  if (now - g_runtimeHarness.lastPollTick < kRuntimePollIntervalMs)
  {
    return;
  }

  g_runtimeHarness.lastPollTick = now;

  if (g_runtimeHarness.status == "waiting_for_frontend")
  {
    PollFrontendReady();
    return;
  }

  if (g_runtimeHarness.status == "running")
  {
    PollRuntimeSmokeState();
  }
}

} // namespace

void InitializeReaSoundsRuntimeTest()
{
  g_runtimeHarness = RuntimeHarnessState{};
}

void ShutdownReaSoundsRuntimeTest()
{
  UpdateRuntimeDiagEnabled();
  WriteRuntimeDiagnostics();
}

void TickReaSoundsRuntimeTest()
{
  UpdateRuntimeDiagEnabled();
  LoadRuntimeCommandIfNeeded();
  StartRuntimeSmokeIfReady();
  TickRuntimeSmokeCommand();
  WriteRuntimeDiagnostics();
}
