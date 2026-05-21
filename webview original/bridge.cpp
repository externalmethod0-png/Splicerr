#ifdef _WIN32
  #define RWV_WITH_WEBVIEW2 1
#endif
#include "bridge.h"

#include "embedded_splicerr.h"
#include "helpers.h"
#include "log.h"
#include "reagit_backend.h"

#include "WDL/jsonparse.h"
#include "WDL/wdl_base64.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cwctype>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#ifndef _WIN32
  #include <sys/stat.h>
#else
  #include <shellapi.h>
  #include <shobjidl.h>
  #include <wininet.h>
  #ifndef _DROPFILES_
    typedef struct _DROPFILES {
      DWORD pFiles;
      POINT pt;
      BOOL fNC;
      BOOL fWide;
    } DROPFILES, *LPDROPFILES;
  #endif
#endif
#include <sstream>
#include <string>
#include <unordered_set>

namespace {

namespace fs = std::filesystem;

constexpr const char* kBridgeVersion = "embedded-splicerr-1";
constexpr int kBridgeTimeoutMs = 10000;
constexpr int kHttpBridgeTimeoutMs = 120000;
constexpr size_t kHttpResponseLimitBytes = 32 * 1024 * 1024;
constexpr const char* kProjectRootsExtSection = "Splicerr";
constexpr const char* kProjectRootsExtKey = "project_roots_json";
constexpr const char* kProjectMediaSubdirectory = "Splicerr";

std::unordered_set<std::string> g_registeredProjectMediaKeys;

struct BridgeCapabilityDef {
  const char* id;
  const char* note;
  const char* scope;
  bool available;
};

struct NativeHttpResponse {
  bool ok = false;
  int statusCode = 0;
  std::vector<unsigned char> body;
  std::unordered_map<std::string, std::string> headers;
};

struct LoopFitKeyAnalysis {
  bool hasKey = false;
  std::string key;
  std::string chordType;
  double confidence = 0.0;
  int noteCount = 0;
  std::string source = "none";
};

struct LoopFitContextSnapshot {
  LoopFitKeyAnalysis keyAnalysis;
  std::string projectPath;
  double tempoBpm = 0.0;
};

struct InsertTargetSnapshot {
  double cursorPosition = 0.0;
  std::string projectPath;
  std::string trackGuid;
  int trackIndex = 0;
  std::string trackName;
};

struct PresetTrackRequest {
  double cursorPosition = 0.0;
  std::string sourceTrackGuid;
  int trackIndex = 0;
  std::string trackName;
};

constexpr std::array<const char*, 12> kPitchClassNames = {
  "C",
  "C#",
  "D",
  "D#",
  "E",
  "F",
  "F#",
  "G",
  "G#",
  "A",
  "A#",
  "B",
};

constexpr std::array<double, 12> kMajorKeyProfile = {
  6.35,
  2.23,
  3.48,
  2.33,
  4.38,
  4.09,
  2.52,
  5.19,
  2.39,
  3.66,
  2.29,
  2.88,
};

constexpr std::array<double, 12> kMinorKeyProfile = {
  6.33,
  2.68,
  3.52,
  5.38,
  2.60,
  3.53,
  2.54,
  4.75,
  3.98,
  2.69,
  3.34,
  3.17,
};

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
          char buf[8];
          snprintf(buf, sizeof(buf), "\\u%04x", (unsigned int)ch);
          out += buf;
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

std::string JsonNumberOrNull(double value)
{
  if (!std::isfinite(value))
  {
    return "null";
  }

  std::ostringstream stream;
  stream.setf(std::ios::fixed, std::ios::floatfield);
  stream.precision(4);
  stream << value;
  std::string out = stream.str();

  while (!out.empty() && out.back() == '0')
  {
    out.pop_back();
  }

  if (!out.empty() && out.back() == '.')
  {
    out.pop_back();
  }

  return out.empty() ? "0" : out;
}

std::string GetElementString(const wdl_json_element* element);
wdl_json_element* GetObjectItem(wdl_json_element* element, const char* name);
std::vector<std::string> ReadPersistedProjectRoots();

std::string ToLowerAscii(std::string value)
{
  std::transform(
    value.begin(),
    value.end(),
    value.begin(),
    [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return value;
}

std::string Trim(const std::string& value)
{
  const size_t first = value.find_first_not_of(" \t\r\n");
  if (first == std::string::npos)
  {
    return {};
  }

  const size_t last = value.find_last_not_of(" \t\r\n");
  return value.substr(first, last - first + 1);
}

std::string NormalizeBridgePath(std::string path)
{
  path = Trim(path);

  if (path.size() >= 2 && path.front() == '"' && path.back() == '"')
  {
    path = path.substr(1, path.size() - 2);
  }

#ifdef _WIN32
  path.erase(std::remove(path.begin(), path.end(), '"'), path.end());
  std::replace(path.begin(), path.end(), '/', '\\');
#else
  path.erase(std::remove(path.begin(), path.end(), '"'), path.end());
  std::replace(path.begin(), path.end(), '\\', '/');
#endif

  return path;
}

std::string BuildStringArrayJson(const std::vector<std::string>& values)
{
  std::string json = "[";

  for (size_t index = 0; index < values.size(); ++index)
  {
    if (index > 0)
    {
      json += ",";
    }

    json += JsonString(values[index]);
  }

  json += "]";
  return json;
}

std::string BuildPathRegistrationKey(std::string path)
{
  path = NormalizeBridgePath(path);
  if (path.empty())
  {
    return {};
  }

  std::error_code error;
  fs::path resolvedPath = fs::u8path(path);
  const fs::path absolutePath = fs::absolute(resolvedPath, error);
  if (!error && !absolutePath.empty())
  {
    resolvedPath = absolutePath;
  }

  error.clear();
  const fs::path canonicalPath = fs::weakly_canonical(resolvedPath, error);
  if (!error && !canonicalPath.empty())
  {
    resolvedPath = canonicalPath;
  }

#ifdef _WIN32
  std::wstring widePath = resolvedPath.wstring();
  std::transform(
    widePath.begin(),
    widePath.end(),
    widePath.begin(),
    [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
  return Narrow(widePath);
#else
  return resolvedPath.generic_u8string();
#endif
}

std::string BuildProjectMediaRegistrationKey(
  const std::string& projectIdentity,
  const std::string& normalizedPath)
{
  const std::string normalizedProjectIdentity =
    projectIdentity.rfind("project@", 0) == 0
      ? ToLowerAscii(projectIdentity)
      : BuildPathRegistrationKey(projectIdentity);
  std::ostringstream key;
  key << normalizedProjectIdentity << "|" << BuildPathRegistrationKey(normalizedPath);
  return key.str();
}

std::string BuildStringArrayJson(wdl_json_element* element)
{
  if (!element || !element->is_array())
  {
    return "[]";
  }

  std::string json = "[";

  for (int index = 0;; ++index)
  {
    wdl_json_element* item = element->enum_item(index);

    if (!item)
    {
      break;
    }

    if (!item->m_value_string)
    {
      continue;
    }

    if (json.size() > 1)
    {
      json += ",";
    }

    json += JsonString(GetElementString(item));
  }

  json += "]";
  return json;
}

std::vector<std::string> ReadStringArray(wdl_json_element* element)
{
  std::vector<std::string> values;

  if (!element || !element->is_array())
  {
    return values;
  }

  for (int index = 0;; ++index)
  {
    wdl_json_element* item = element->enum_item(index);

    if (!item)
    {
      break;
    }

    if (!item->m_value_string)
    {
      continue;
    }

    const std::string value = Trim(GetElementString(item));
    if (!value.empty())
    {
      values.push_back(value);
    }
  }

  return values;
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

double GetElementDouble(const wdl_json_element* element, double fallback = 0.0)
{
  const std::string raw = GetElementString(element);

  if (raw.empty())
  {
    return fallback;
  }

  char* end = nullptr;
  const double parsed = std::strtod(raw.c_str(), &end);
  if (end == raw.c_str())
  {
    return fallback;
  }

  return parsed;
}

bool IsTruthyValue(const std::string& value)
{
  return value == "true" || value == "1";
}

wdl_json_element* GetArrayItem(wdl_json_element* element, int index)
{
  if (!element || !element->is_array())
  {
    return nullptr;
  }

  return element->enum_item(index);
}

std::string BuildResponseJson(
  const std::string& id,
  bool ok,
  const std::string& resultJson,
  const std::string& errorMessage)
{
  std::string response =
    "{\"__splicerrBridge\":true,\"kind\":\"response\",\"id\":" + JsonString(id) +
    ",\"ok\":" + JsonBool(ok);

  if (ok)
  {
    response += ",\"result\":" + resultJson;
  }
  else
  {
    response += ",\"error\":" + JsonString(errorMessage);
  }

  response += "}";
  return response;
}

std::string BuildCapabilityListJson()
{
  const BridgeCapabilityDef capabilities[] = {
    {
      "platform-info",
      "Reports embedded host runtime metadata to the React shell.",
      "host",
      true,
    },
    {
      "project-context",
      "Reads the active REAPER project file path or recording directory.",
      "reaper",
      EnumProjects || GetProjectPathEx || GetProjectPath,
    },
    {
      "selection-context",
      "Counts selected tracks in the active REAPER project.",
      "reaper",
      CountSelectedTracks2 || CountSelectedTracks,
    },
    {
      "transport-state",
      "Reads REAPER transport state and supports transport toggling via action commands.",
      "reaper",
      GetPlayState != nullptr,
    },
    {
      "main-command",
      "Executes REAPER main-section commands through Main_OnCommand.",
      "reaper",
      Main_OnCommand != nullptr,
    },
    {
      "open-project",
      "Opens a project file through Main_openProject.",
      "reaper",
      Main_openProject != nullptr,
    },
    {
      "project-root-storage",
      "Persists Splicerr project-root folders in REAPER local ExtState on this machine.",
      "reaper",
      GetExtState != nullptr && SetExtState != nullptr,
    },
    {
      "project-cover-pipeline",
      "Stores project covers in each project folder, with random DuckDuckGo assignment and global dedupe.",
      "reaper",
      true,
    },
    {
      "workspace-scan",
      "Scans persisted project roots for .rpp and .rpp-bak files inside the DLL.",
      "reaper",
      GetExtState != nullptr,
    },
    {
      "project-rating",
      "Persists per-project star ratings in REAPER local ExtState.",
      "reaper",
      GetExtState != nullptr && SetExtState != nullptr,
    },
    {
      "project-time-tracking",
      "Accrues separate open/active timers for the current project and mirrors them into a Splicerr JSON export.",
      "reaper",
      EnumProjects != nullptr && SetExtState != nullptr,
    },
    {
      "project-text-diff",
      "Builds text diff reports between current and backup project files.",
      "reaper",
      true,
    },
  };

  std::string json = "[";

  for (size_t index = 0; index < (sizeof(capabilities) / sizeof(capabilities[0])); ++index)
  {
    if (index > 0)
    {
      json += ",";
    }

    const BridgeCapabilityDef& capability = capabilities[index];
    json +=
      std::string("{\"id\":") + JsonString(capability.id) +
      ",\"note\":" + JsonString(capability.note) +
      ",\"scope\":" + JsonString(capability.scope) +
      ",\"state\":" + JsonString(capability.available ? "available" : "planned") +
      "}";
  }

  json += "]";
  return json;
}

std::string BuildPlatformInfoJson()
{
  const char* resourcePath = GetResourcePath ? GetResourcePath() : "";

#ifdef _WIN32
  const char* platform = "windows";
  const char* browserBackend = "WebView2";
  const char* binaryKind = "reaper_splicerr.dll";
#else
  const char* platform = "macos";
  const char* browserBackend = "WKWebView";
  const char* binaryKind = "reaper_splicerr.dylib";
#endif

  return
    std::string("{\"binaryKind\":") + JsonString(binaryKind) +
    ",\"bridgeVersion\":" + JsonString(kBridgeVersion) +
    ",\"browserBackend\":" + JsonString(browserBackend) +
    ",\"localAppsRoot\":" + JsonString(resourcePath ? resourcePath : "") +
    ",\"localAppsRuntime\":false" +
    ",\"embeddedAppUrl\":" + JsonString(GetEmbeddedSplicerrUrl()) +
    ",\"platform\":" + JsonString(platform) +
    ",\"trustedLocalAppBridge\":true}";
}

std::string ReadCurrentProjectPath()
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

ReaProject* GetActiveProject(std::string* projectPathOut = nullptr)
{
  char projectPathBuffer[4096] = {};

  if (EnumProjects)
  {
    ReaProject* project =
      EnumProjects(-1, projectPathBuffer, static_cast<int>(sizeof(projectPathBuffer)));
    if (projectPathOut)
    {
      *projectPathOut = projectPathBuffer;
    }
    return project;
  }

  if (projectPathOut)
  {
    *projectPathOut = ReadCurrentProjectPath();
  }

  return nullptr;
}

std::string NormalizeGuidString(std::string value)
{
  return ToLowerAscii(Trim(value));
}

std::string GuidToStringValue(const GUID* guid)
{
  if (!guid)
  {
    return {};
  }

  char buffer[64] = {};
  if (guidToString)
  {
    guidToString(guid, buffer);
    if (buffer[0])
    {
      return NormalizeGuidString(buffer);
    }
  }

  snprintf(
    buffer,
    sizeof(buffer),
    "{%08x-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}",
    static_cast<unsigned int>(guid->Data1),
    static_cast<unsigned int>(guid->Data2),
    static_cast<unsigned int>(guid->Data3),
    static_cast<unsigned int>(guid->Data4[0]),
    static_cast<unsigned int>(guid->Data4[1]),
    static_cast<unsigned int>(guid->Data4[2]),
    static_cast<unsigned int>(guid->Data4[3]),
    static_cast<unsigned int>(guid->Data4[4]),
    static_cast<unsigned int>(guid->Data4[5]),
    static_cast<unsigned int>(guid->Data4[6]),
    static_cast<unsigned int>(guid->Data4[7]));
  return NormalizeGuidString(buffer);
}

int ReadSelectedTrackCount(ReaProject* project)
{
  if (CountSelectedTracks2)
  {
    return CountSelectedTracks2(project, false);
  }

  if (CountSelectedTracks)
  {
    return CountSelectedTracks(project);
  }

  return 0;
}

MediaTrack* ReadSelectedTrack(ReaProject* project)
{
  if (GetSelectedTrack2)
  {
    return GetSelectedTrack2(project, 0, false);
  }

  if (GetSelectedTrack)
  {
    return GetSelectedTrack(project, 0);
  }

  return nullptr;
}

int FindTrackIndex(ReaProject* project, MediaTrack* track)
{
  if (!track || !CountTracks || !GetTrack)
  {
    return 0;
  }

  const int trackCount = CountTracks(project);
  for (int trackIndex = 0; trackIndex < trackCount; ++trackIndex)
  {
    if (GetTrack(project, trackIndex) == track)
    {
      return trackIndex + 1;
    }
  }

  return 0;
}

std::string ReadTrackNameValue(MediaTrack* track, int trackIndex = 0)
{
  if (track && GetTrackName)
  {
    char buffer[512] = {};
    if (GetTrackName(track, buffer, static_cast<int>(sizeof(buffer))) && buffer[0])
    {
      return buffer;
    }
  }

  if (trackIndex > 0)
  {
    return std::string("Track ") + std::to_string(trackIndex);
  }

  return "Selected track";
}

MediaTrack* FindTrackByGuid(ReaProject* project, const std::string& trackGuid)
{
  const std::string normalizedTrackGuid = NormalizeGuidString(trackGuid);
  if (normalizedTrackGuid.empty() || !CountTracks || !GetTrack || !GetTrackGUID)
  {
    return nullptr;
  }

  const int trackCount = CountTracks(project);
  for (int trackIndex = 0; trackIndex < trackCount; ++trackIndex)
  {
    MediaTrack* track = GetTrack(project, trackIndex);
    if (!track)
    {
      continue;
    }

    if (GuidToStringValue(GetTrackGUID(track)) == normalizedTrackGuid)
    {
      return track;
    }
  }

  return nullptr;
}

bool CaptureInsertTargetSnapshot(InsertTargetSnapshot& snapshot, std::string& errorMessage)
{
  errorMessage.clear();
  snapshot = InsertTargetSnapshot();

  ReaProject* project = GetActiveProject(&snapshot.projectPath);
  if (!GetCursorPositionEx && !GetCursorPosition)
  {
    errorMessage = "Edit cursor API is unavailable.";
    return false;
  }

  const int selectedTrackCount = ReadSelectedTrackCount(project);
  if (selectedTrackCount != 1)
  {
    errorMessage =
      selectedTrackCount == 0
        ? "Select exactly one REAPER track before adding to the queue."
        : "More than one REAPER track is selected. Select exactly one track before adding to the queue.";
    return false;
  }

  MediaTrack* selectedTrack = ReadSelectedTrack(project);
  if (!selectedTrack)
  {
    errorMessage = "Couldn't resolve the selected REAPER track.";
    return false;
  }

  if (!GetTrackGUID)
  {
    errorMessage = "Track GUID API is unavailable.";
    return false;
  }

  snapshot.trackGuid = GuidToStringValue(GetTrackGUID(selectedTrack));
  if (snapshot.trackGuid.empty())
  {
    errorMessage = "Couldn't read the selected REAPER track GUID.";
    return false;
  }

  snapshot.cursorPosition =
    GetCursorPositionEx ? GetCursorPositionEx(project) : GetCursorPosition();
  snapshot.trackIndex = FindTrackIndex(project, selectedTrack);
  snapshot.trackName = ReadTrackNameValue(selectedTrack, snapshot.trackIndex);
  return true;
}

std::string BuildInsertTargetJson(const InsertTargetSnapshot& snapshot)
{
  return
    std::string("{\"cursorPosition\":") + JsonNumberOrNull(snapshot.cursorPosition) +
    ",\"projectPath\":" +
      (snapshot.projectPath.empty() ? "null" : JsonString(snapshot.projectPath)) +
    ",\"trackGuid\":" + JsonString(snapshot.trackGuid) +
    ",\"trackIndex\":" + std::to_string(snapshot.trackIndex) +
    ",\"trackName\":" + JsonString(snapshot.trackName) +
    "}";
}

std::string BuildInsertTargetArrayJson(const std::vector<InsertTargetSnapshot>& snapshots)
{
  std::string json = "[";

  for (size_t index = 0; index < snapshots.size(); ++index)
  {
    if (index > 0)
    {
      json += ",";
    }

    json += BuildInsertTargetJson(snapshots[index]);
  }

  json += "]";
  return json;
}

std::string BuildPresetTrackName(const std::string& trackName, int trackIndex, int fallbackIndex)
{
  const std::string normalizedTrackName = Trim(trackName);
  if (!normalizedTrackName.empty())
  {
    return normalizedTrackName;
  }

  const int displayIndex = trackIndex > 0 ? trackIndex : fallbackIndex + 1;
  return std::string("Track ") + std::to_string(displayIndex);
}

bool ParsePresetTrackRequests(
  wdl_json_element* element,
  std::vector<PresetTrackRequest>& requests,
  std::string& errorMessage)
{
  errorMessage.clear();
  requests.clear();

  if (!element || !element->is_array())
  {
    errorMessage = "Preset track list is missing.";
    return false;
  }

  for (int index = 0;; ++index)
  {
    wdl_json_element* item = element->enum_item(index);
    if (!item)
    {
      break;
    }

    if (!item->is_object())
    {
      continue;
    }

    PresetTrackRequest request;
    request.cursorPosition = GetElementDouble(GetObjectItem(item, "cursorPosition"), 0.0);
    if (!std::isfinite(request.cursorPosition) || request.cursorPosition < 0.0)
    {
      request.cursorPosition = 0.0;
    }

    request.sourceTrackGuid =
      NormalizeGuidString(GetElementString(GetObjectItem(item, "sourceTrackGuid")));
    request.trackIndex = GetElementInt(GetObjectItem(item, "trackIndex"), index + 1);
    request.trackName = BuildPresetTrackName(
      GetElementString(GetObjectItem(item, "trackName")),
      request.trackIndex,
      index);

    requests.push_back(request);
  }

  if (requests.empty())
  {
    errorMessage = "Preset does not contain any tracks to create.";
    return false;
  }

  return true;
}

bool CreatePresetInsertTargets(
  wdl_json_element* element,
  std::vector<InsertTargetSnapshot>& snapshots,
  std::string& errorMessage)
{
  errorMessage.clear();
  snapshots.clear();

  if (!CountTracks || !GetTrack || !InsertTrackAtIndex || !GetTrackGUID)
  {
    errorMessage = "REAPER track creation API is unavailable.";
    return false;
  }

  if (!GetSetMediaTrackInfo_String)
  {
    errorMessage = "REAPER track naming API is unavailable.";
    return false;
  }

  std::vector<PresetTrackRequest> requests;
  if (!ParsePresetTrackRequests(element, requests, errorMessage))
  {
    return false;
  }

  std::string projectPath;
  ReaProject* project = GetActiveProject(&projectPath);
  snapshots.reserve(requests.size());

  for (const PresetTrackRequest& request : requests)
  {
    const int insertIndex = std::max(0, CountTracks(project));
    InsertTrackAtIndex(insertIndex, true);

    MediaTrack* track = GetTrack(project, insertIndex);
    if (!track)
    {
      errorMessage = "REAPER created a preset track but it could not be resolved.";
      return false;
    }

    std::vector<char> trackName(request.trackName.begin(), request.trackName.end());
    trackName.push_back('\0');
    GetSetMediaTrackInfo_String(track, "P_NAME", trackName.data(), true);

    InsertTargetSnapshot snapshot;
    snapshot.cursorPosition = request.cursorPosition;
    snapshot.projectPath = projectPath;
    snapshot.trackGuid = GuidToStringValue(GetTrackGUID(track));
    snapshot.trackIndex = FindTrackIndex(project, track);
    snapshot.trackName = ReadTrackNameValue(track, snapshot.trackIndex);

    if (snapshot.trackGuid.empty())
    {
      errorMessage = "REAPER created a preset track but did not return its GUID.";
      return false;
    }

    snapshots.push_back(snapshot);
  }

  if (TrackList_AdjustWindows)
  {
    TrackList_AdjustWindows(false);
  }

  if (UpdateArrange)
  {
    UpdateArrange();
  }

  if (Undo_OnStateChange2)
  {
    Undo_OnStateChange2(project, "Splicerr: create queue preset tracks");
  }
  else if (Undo_OnStateChange)
  {
    Undo_OnStateChange("Splicerr: create queue preset tracks");
  }

  return true;
}

bool PrepareInsertTargetSnapshot(const InsertTargetSnapshot& snapshot, std::string& errorMessage)
{
  errorMessage.clear();

  if (!SetOnlyTrackSelected)
  {
    errorMessage = "Track selection API is unavailable.";
    return false;
  }

  if (!SetEditCurPos2 && !SetEditCurPos)
  {
    errorMessage = "Edit cursor API is unavailable.";
    return false;
  }

  std::string activeProjectPath;
  ReaProject* project = GetActiveProject(&activeProjectPath);

  if (!snapshot.projectPath.empty() && !activeProjectPath.empty())
  {
    if (BuildPathRegistrationKey(snapshot.projectPath) != BuildPathRegistrationKey(activeProjectPath))
    {
      errorMessage = "The active REAPER project no longer matches this queued insert target.";
      return false;
    }
  }

  MediaTrack* targetTrack = FindTrackByGuid(project, snapshot.trackGuid);
  if (!targetTrack)
  {
    errorMessage =
      snapshot.trackName.empty()
        ? "The queued REAPER track could not be found in the active project."
        : std::string("The queued REAPER track could not be found: ") + snapshot.trackName;
    return false;
  }

  SetOnlyTrackSelected(targetTrack);
  if (SetEditCurPos2)
  {
    SetEditCurPos2(project, snapshot.cursorPosition, false, false);
  }
  else
  {
    SetEditCurPos(snapshot.cursorPosition, false, false);
  }

  return true;
}

void AccumulateMidiTakePitchClasses(
  MediaItem_Take* take,
  std::array<double, 12>& histogram,
  int& noteCount)
{
  if (!take || !TakeIsMIDI || !MIDI_CountEvts || !MIDI_GetNote || !TakeIsMIDI(take))
  {
    return;
  }

  int noteEvents = 0;
  int ccEvents = 0;
  int textEvents = 0;
  MIDI_CountEvts(take, &noteEvents, &ccEvents, &textEvents);

  for (int noteIndex = 0; noteIndex < noteEvents; ++noteIndex)
  {
    bool selected = false;
    bool muted = false;
    double startPpq = 0.0;
    double endPpq = 0.0;
    int channel = 0;
    int pitch = 0;
    int velocity = 0;

    if (!MIDI_GetNote(
          take,
          noteIndex,
          &selected,
          &muted,
          &startPpq,
          &endPpq,
          &channel,
          &pitch,
          &velocity) ||
        muted)
    {
      continue;
    }

    const int pitchClass = ((pitch % 12) + 12) % 12;
    const double durationWeight = std::max(1.0, endPpq - startPpq);
    const double velocityWeight = std::max(1, velocity);
    histogram[static_cast<size_t>(pitchClass)] += durationWeight * velocityWeight;
    ++noteCount;
  }
}

bool AccumulateMediaItemPitchClasses(
  MediaItem* item,
  std::array<double, 12>& histogram,
  int& noteCount)
{
  if (!item)
  {
    return false;
  }

  MediaItem_Take* take = GetActiveTake ? GetActiveTake(item) : nullptr;
  if (!take && GetMediaItemTake)
  {
    take = GetMediaItemTake(item, 0);
  }

  const int noteCountBefore = noteCount;
  AccumulateMidiTakePitchClasses(take, histogram, noteCount);
  return noteCount > noteCountBefore;
}

bool AccumulateTrackPitchClasses(
  MediaTrack* track,
  std::array<double, 12>& histogram,
  int& noteCount)
{
  if (!track || !CountTrackMediaItems || !GetTrackMediaItem)
  {
    return false;
  }

  bool accumulated = false;
  const int itemCount = CountTrackMediaItems(track);
  for (int itemIndex = 0; itemIndex < itemCount; ++itemIndex)
  {
    accumulated =
      AccumulateMediaItemPitchClasses(GetTrackMediaItem(track, itemIndex), histogram, noteCount) ||
      accumulated;
  }

  return accumulated;
}

LoopFitKeyAnalysis DetectLoopFitKeyFromHistogram(
  const std::array<double, 12>& histogram,
  int noteCount,
  const std::string& source)
{
  LoopFitKeyAnalysis analysis;
  analysis.noteCount = noteCount;
  analysis.source = source.empty() ? "none" : source;

  double totalWeight = 0.0;
  for (double value : histogram)
  {
    totalWeight += value;
  }

  if (noteCount <= 0 || totalWeight <= 0.0)
  {
    return analysis;
  }

  struct CandidateScore {
    double score = 0.0;
    int tonic = 0;
    const char* chordType = "";
  };

  auto scoreProfile = [&](int tonic, const std::array<double, 12>& profile) {
    double dot = 0.0;
    double histogramNorm = 0.0;
    double profileNorm = 0.0;

    for (int pitchClass = 0; pitchClass < 12; ++pitchClass)
    {
      const double histogramValue = histogram[static_cast<size_t>(pitchClass)] / totalWeight;
      const double profileValue =
        profile[static_cast<size_t>((pitchClass - tonic + 12) % 12)];
      dot += histogramValue * profileValue;
      histogramNorm += histogramValue * histogramValue;
      profileNorm += profileValue * profileValue;
    }

    if (histogramNorm <= 0.0 || profileNorm <= 0.0)
    {
      return 0.0;
    }

    return dot / std::sqrt(histogramNorm * profileNorm);
  };

  std::array<CandidateScore, 24> candidates = {};
  int candidateIndex = 0;
  for (int tonic = 0; tonic < 12; ++tonic)
  {
    candidates[static_cast<size_t>(candidateIndex++)] = {
      scoreProfile(tonic, kMajorKeyProfile),
      tonic,
      "major",
    };
    candidates[static_cast<size_t>(candidateIndex++)] = {
      scoreProfile(tonic, kMinorKeyProfile),
      tonic,
      "minor",
    };
  }

  std::sort(
    candidates.begin(),
    candidates.end(),
    [](const CandidateScore& left, const CandidateScore& right) {
      return left.score > right.score;
    });

  const CandidateScore& best = candidates.front();
  const CandidateScore& runnerUp = candidates[1];
  const double margin =
    std::max(0.0, best.score - runnerUp.score) / std::max(0.0001, std::fabs(best.score));
  const double noteDensityWeight =
    std::min(1.0, static_cast<double>(noteCount) / 24.0);

  analysis.hasKey = true;
  analysis.key = kPitchClassNames[static_cast<size_t>(best.tonic)];
  analysis.chordType = best.chordType;
  analysis.confidence = std::clamp(margin * noteDensityWeight, 0.0, 1.0);
  return analysis;
}

LoopFitKeyAnalysis AnalyzeProjectMidiForLoopFit(ReaProject* project)
{
  std::array<double, 12> histogram = {};
  int noteCount = 0;

  if (CountSelectedMediaItems && GetSelectedMediaItem)
  {
    const int selectedItemCount = CountSelectedMediaItems(project);
    for (int itemIndex = 0; itemIndex < selectedItemCount; ++itemIndex)
    {
      AccumulateMediaItemPitchClasses(
        GetSelectedMediaItem(project, itemIndex),
        histogram,
        noteCount);
    }

    if (noteCount > 0)
    {
      return DetectLoopFitKeyFromHistogram(histogram, noteCount, "selected-items");
    }
  }

  histogram.fill(0.0);
  noteCount = 0;
  if (CountSelectedTracks2 && GetSelectedTrack)
  {
    const int selectedTrackCount = CountSelectedTracks2(project, false);
    for (int trackIndex = 0; trackIndex < selectedTrackCount; ++trackIndex)
    {
      AccumulateTrackPitchClasses(
        GetSelectedTrack(project, trackIndex),
        histogram,
        noteCount);
    }

    if (noteCount > 0)
    {
      return DetectLoopFitKeyFromHistogram(histogram, noteCount, "selected-tracks");
    }
  }

  histogram.fill(0.0);
  noteCount = 0;
  if (CountTracks && GetTrack)
  {
    const int trackCount = CountTracks(project);
    for (int trackIndex = 0; trackIndex < trackCount; ++trackIndex)
    {
      AccumulateTrackPitchClasses(GetTrack(project, trackIndex), histogram, noteCount);
    }

    if (noteCount > 0)
    {
      return DetectLoopFitKeyFromHistogram(histogram, noteCount, "project-midi");
    }
  }

  LoopFitKeyAnalysis analysis;
  analysis.source = "none";
  return analysis;
}

LoopFitContextSnapshot ReadLoopFitContext()
{
  LoopFitContextSnapshot snapshot;
  ReaProject* project = GetActiveProject(&snapshot.projectPath);

  double cursorPosition = 0.0;
  if (GetCursorPositionEx)
  {
    cursorPosition = GetCursorPositionEx(project);
  }
  else if (GetCursorPosition)
  {
    cursorPosition = GetCursorPosition();
  }

  if (TimeMap2_GetDividedBpmAtTime)
  {
    snapshot.tempoBpm = TimeMap2_GetDividedBpmAtTime(project, cursorPosition);
  }
  else if (Master_GetTempo)
  {
    snapshot.tempoBpm = Master_GetTempo();
  }

  snapshot.keyAnalysis = AnalyzeProjectMidiForLoopFit(project);
  return snapshot;
}

std::string BuildLoopFitContextJson()
{
  const LoopFitContextSnapshot snapshot = ReadLoopFitContext();

  return
    std::string("{\"confidence\":") + JsonNumberOrNull(snapshot.keyAnalysis.confidence) +
    ",\"key\":" +
      (snapshot.keyAnalysis.hasKey ? JsonString(snapshot.keyAnalysis.key) : "null") +
    ",\"chordType\":" +
      (snapshot.keyAnalysis.hasKey ? JsonString(snapshot.keyAnalysis.chordType) : "null") +
    ",\"noteCount\":" + std::to_string(snapshot.keyAnalysis.noteCount) +
    ",\"projectPath\":" +
      (snapshot.projectPath.empty() ? "null" : JsonString(snapshot.projectPath)) +
    ",\"source\":" + JsonString(snapshot.keyAnalysis.source) +
    ",\"tempoBpm\":" + JsonNumberOrNull(snapshot.tempoBpm) +
    "}";
}

std::string BuildSoundBrowserSnapshotJson()
{
  const std::string projectPath = ReadCurrentProjectPath();
  std::string projectMediaDirectory;

  if (!projectPath.empty())
  {
    fs::path projectDirectory = fs::path(projectPath);
    if (projectDirectory.has_extension())
    {
      projectDirectory = projectDirectory.parent_path();
    }

    if (!projectDirectory.empty())
    {
      projectMediaDirectory = (projectDirectory / "Media" / "Splicerr").string();
    }
  }

  const std::string notice =
    projectPath.empty()
      ? "Embedded Splicerr host is running, but no active project path is available yet. Showing the web shell fallback catalog."
      : "Embedded Splicerr host is running. Splice search, preview decode, WAV render and native drag are wired in this build, and saved WAVs are registered with the active REAPER project.";

  return
    std::string("{\"bridgeMode\":\"Embedded Splicerr host\"") +
    ",\"dataMode\":\"native-shell\"" +
    ",\"notice\":" + JsonString(notice) +
    ",\"projectPath\":" + JsonString(projectPath) +
    ",\"projectMediaDirectory\":" + JsonString(projectMediaDirectory) +
    ",\"capabilities\":[" +
      "{\"detail\":\"Reads the active REAPER project path and derives a target Media/Splicerr folder.\",\"id\":\"project-context\",\"label\":\"Project context\",\"status\":\"available\"}," +
      "{\"detail\":\"Queries the Splice catalog with native HTTP and structured filters.\",\"id\":\"splice-search\",\"label\":\"Splice search\",\"status\":\"available\"}," +
      "{\"detail\":\"Descrambles previews, decodes audio, renders a clean WAV and registers it with the active REAPER project.\",\"id\":\"wav-render\",\"label\":\"Preview to WAV\",\"status\":\"available\"}," +
      "{\"detail\":\"Starts a native file drag using the rendered audio file as the payload.\",\"id\":\"native-drag\",\"label\":\"Native drag-out\",\"status\":\"available\"}," +
      "{\"detail\":\"Imports the rendered file into the current project arrange view through InsertMedia.\",\"id\":\"arrange-insert\",\"label\":\"Arrange insert\",\"status\":\"available\"}" +
    "],\"samples\":[]}";
}

std::string ReadPersistedProjectRootsJson()
{
  return BuildStringArrayJson(NormalizeAndResolveProjectRoots(ReadPersistedProjectRoots()));
}

std::vector<std::string> ReadPersistedProjectRoots()
{
  if (!GetExtState)
  {
    return {};
  }

  const char* rawValue = GetExtState(kProjectRootsExtSection, kProjectRootsExtKey);

  if (!rawValue || !rawValue[0])
  {
    return {};
  }

  wdl_json_parser parser;
  wdl_json_element* root = parser.parse(rawValue, static_cast<int>(strlen(rawValue)));

  if (!root)
  {
    return {};
  }

  std::vector<std::string> projectRoots;

  for (int index = 0;; ++index)
  {
    wdl_json_element* item = root->enum_item(index);

    if (!item)
    {
      break;
    }

    if (!item->m_value_string)
    {
      continue;
    }

    const std::string projectRoot = GetElementString(item);
    if (!projectRoot.empty())
    {
      projectRoots.push_back(projectRoot);
    }
  }

  delete root;
  return projectRoots;
}

std::string BuildProjectCoverMapJson(wdl_json_element* element)
{
  if (!element || !element->is_array())
  {
    return "{}";
  }

  std::string json = "{";

  for (int index = 0;; ++index)
  {
    wdl_json_element* item = element->enum_item(index);

    if (!item)
    {
      break;
    }

    if (!item->m_value_string)
    {
      continue;
    }

    const std::string projectId = GetElementString(item);

    if (projectId.empty())
    {
      continue;
    }

    const std::string coverDataUrl = GetProjectCoverDataUrl(projectId);
    if (coverDataUrl.empty())
    {
      continue;
    }

    if (json.size() > 1)
    {
      json += ",";
    }

    json += JsonString(projectId);
    json += ":";
    json += JsonString(coverDataUrl);
  }

  json += "}";
  return json;
}

std::string BuildProjectCoverResultJson(const ReaGitProjectCoverResult& result)
{
  return
    std::string("{\"coverDataUrl\":") + JsonString(result.coverDataUrl) +
    ",\"query\":" + JsonString(result.query) +
    ",\"sourceDomain\":" + JsonString(result.sourceDomain) +
    ",\"sourcePageUrl\":" + JsonString(result.sourcePageUrl) +
    "}";
}

bool FileExists(const std::string& path)
{
  const std::string normalizedPath = NormalizeBridgePath(path);

  if (normalizedPath.empty())
  {
    return false;
  }

  std::error_code error;
  const fs::path candidate = fs::u8path(normalizedPath);
  return fs::exists(candidate, error);
}

bool RegularFileExists(const std::string& path)
{
  const std::string normalizedPath = NormalizeBridgePath(path);

  if (normalizedPath.empty())
  {
    return false;
  }

  std::error_code error;
  const fs::path candidate = fs::u8path(normalizedPath);
  return fs::exists(candidate, error) && fs::is_regular_file(candidate, error);
}

bool EnsureDirectoryExists(const std::string& path, std::string& errorMessage)
{
  errorMessage.clear();

  const std::string normalizedPath = NormalizeBridgePath(path);
  if (normalizedPath.empty())
  {
    errorMessage = "Directory path is empty.";
    return false;
  }

  const fs::path directoryPath = fs::u8path(normalizedPath);
  std::error_code error;
  fs::create_directories(directoryPath, error);
  if (error)
  {
    errorMessage = "Could not create directory.";
    return false;
  }

  if (!fs::exists(directoryPath, error) || !fs::is_directory(directoryPath, error))
  {
    errorMessage = "Directory does not exist after create attempt.";
    return false;
  }

  return true;
}

bool EnsureParentDirectoryExists(const fs::path& filePath, std::string& errorMessage)
{
  errorMessage.clear();

  const fs::path parentPath = filePath.parent_path();
  if (parentPath.empty())
  {
    return true;
  }

  std::error_code error;
  fs::create_directories(parentPath, error);
  if (error)
  {
    errorMessage = "Could not create parent directory.";
    return false;
  }

  return true;
}

std::string Base64Encode(const std::vector<unsigned char>& bytes)
{
  if (bytes.empty())
  {
    return {};
  }

  const size_t encodedLength = ((bytes.size() + 2) / 3) * 4;
  std::string encoded(encodedLength + 1, '\0');
  wdl_base64encode(bytes.data(), encoded.data(), static_cast<int>(bytes.size()));
  encoded.resize(strlen(encoded.c_str()));
  return encoded;
}

bool DecodeBase64(const std::string& encoded, std::vector<unsigned char>& bytes)
{
  if (encoded.empty())
  {
    bytes.clear();
    return true;
  }

  const size_t maxDecodedLength = ((encoded.size() + 3) / 4) * 3;
  bytes.assign(maxDecodedLength + 4, 0);
  const int decodedLength =
    wdl_base64decode(encoded.c_str(), bytes.data(), static_cast<int>(bytes.size()));
  if (decodedLength < 0)
  {
    bytes.clear();
    return false;
  }

  bytes.resize(static_cast<size_t>(decodedLength));
  return true;
}

bool ReadBinaryFile(
  const std::string& path,
  std::vector<unsigned char>& bytes,
  std::string& errorMessage)
{
  bytes.clear();
  errorMessage.clear();

  const std::string normalizedPath = NormalizeBridgePath(path);
  if (normalizedPath.empty())
  {
    errorMessage = "File path is empty.";
    return false;
  }

  const fs::path filePath = fs::u8path(normalizedPath);
  std::ifstream stream(filePath, std::ios::binary);
  if (!stream)
  {
    errorMessage = "File could not be opened for reading.";
    return false;
  }

  stream.seekg(0, std::ios::end);
  const std::streamoff length = stream.tellg();
  stream.seekg(0, std::ios::beg);

  if (length < 0)
  {
    errorMessage = "File length could not be determined.";
    return false;
  }

  bytes.resize(static_cast<size_t>(length));
  if (!bytes.empty())
  {
    stream.read(reinterpret_cast<char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }

  if (!stream.good() && !stream.eof())
  {
    errorMessage = "File could not be fully read.";
    bytes.clear();
    return false;
  }

  return true;
}

bool WriteBinaryFile(
  const std::string& path,
  const std::vector<unsigned char>& bytes,
  std::string& errorMessage)
{
  errorMessage.clear();

  const std::string normalizedPath = NormalizeBridgePath(path);
  if (normalizedPath.empty())
  {
    errorMessage = "File path is empty.";
    return false;
  }

  const fs::path filePath = fs::u8path(normalizedPath);
  if (!EnsureParentDirectoryExists(filePath, errorMessage))
  {
    return false;
  }

  std::ofstream stream(filePath, std::ios::binary | std::ios::trunc);
  if (!stream)
  {
    errorMessage = "File could not be opened for writing.";
    return false;
  }

  if (!bytes.empty())
  {
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }

  if (!stream.good())
  {
    errorMessage = "File could not be written.";
    return false;
  }

  return true;
}

bool ReadTextFile(
  const std::string& path,
  std::string& text,
  std::string& errorMessage)
{
  std::vector<unsigned char> bytes;
  if (!ReadBinaryFile(path, bytes, errorMessage))
  {
    text.clear();
    return false;
  }

  text.assign(bytes.begin(), bytes.end());
  return true;
}

bool WriteTextFile(
  const std::string& path,
  const std::string& text,
  std::string& errorMessage)
{
  return WriteBinaryFile(
    path,
    std::vector<unsigned char>(text.begin(), text.end()),
    errorMessage);
}

std::string BuildFileStatJson(const std::string& path)
{
  const std::string normalizedPath = NormalizeBridgePath(path);
  std::error_code error;

  if (normalizedPath.empty())
  {
    return "{\"isDirectory\":false,\"isFile\":false}";
  }

  const fs::path candidate = fs::u8path(normalizedPath);
  const bool exists = fs::exists(candidate, error);
  const bool isDirectory = exists && fs::is_directory(candidate, error);
  const bool isFile = exists && fs::is_regular_file(candidate, error);

  return
    std::string("{\"isDirectory\":") + JsonBool(isDirectory) +
    ",\"isFile\":" + JsonBool(isFile) +
    "}";
}

wdl_json_element* GetObjectItem(wdl_json_element* element, const char* name)
{
  if (!element || !element->is_object() || !name || !name[0])
  {
    return nullptr;
  }

  return element->get_item_by_name(name);
}

std::unordered_map<std::string, std::string> ReadStringObject(wdl_json_element* element)
{
  std::unordered_map<std::string, std::string> values;

  if (!element || !element->is_object())
  {
    return values;
  }

  for (int index = 0;; ++index)
  {
    wdl_json_element* item = element->enum_item(index);
    const char* name = element->enum_item_name(index);

    if (!item || !name)
    {
      break;
    }

    values[std::string(name)] = GetElementString(item);
  }

  return values;
}

bool ParseInsertTargetSnapshot(
  wdl_json_element* element,
  InsertTargetSnapshot& snapshot,
  std::string& errorMessage)
{
  errorMessage.clear();
  snapshot = InsertTargetSnapshot();

  if (!element || !element->is_object())
  {
    errorMessage = "Insert target payload is missing.";
    return false;
  }

  snapshot.cursorPosition = GetElementDouble(GetObjectItem(element, "cursorPosition"), -1.0);
  snapshot.projectPath = NormalizeBridgePath(GetElementString(GetObjectItem(element, "projectPath")));
  snapshot.trackGuid = NormalizeGuidString(GetElementString(GetObjectItem(element, "trackGuid")));
  snapshot.trackIndex = GetElementInt(GetObjectItem(element, "trackIndex"), 0);
  snapshot.trackName = Trim(GetElementString(GetObjectItem(element, "trackName")));

  if (!std::isfinite(snapshot.cursorPosition) || snapshot.cursorPosition < 0.0)
  {
    errorMessage = "Insert target cursor position is invalid.";
    return false;
  }

  if (snapshot.trackGuid.empty())
  {
    errorMessage = "Insert target track GUID is missing.";
    return false;
  }

  if (snapshot.trackName.empty())
  {
    snapshot.trackName = ReadTrackNameValue(nullptr, snapshot.trackIndex);
  }

  return true;
}

std::string BuildHeadersJson(const std::unordered_map<std::string, std::string>& headers)
{
  std::string json = "{";
  bool first = true;

  for (const auto& entry : headers)
  {
    if (!first)
    {
      json += ",";
    }

    first = false;
    json += JsonString(entry.first);
    json += ":";
    json += JsonString(entry.second);
  }

  json += "}";
  return json;
}

std::string BuildNativeHttpResponseJson(const NativeHttpResponse& response)
{
  return
    std::string("{\"bodyBase64\":") + JsonString(Base64Encode(response.body)) +
    ",\"headers\":" + BuildHeadersJson(response.headers) +
    ",\"ok\":" + JsonBool(response.ok) +
    ",\"status\":" + std::to_string(response.statusCode) +
    "}";
}

void ParseRawHeaders(
  const std::string& rawHeaders,
  std::unordered_map<std::string, std::string>& headers)
{
  std::istringstream stream(rawHeaders);
  std::string line;
  bool firstLine = true;

  while (std::getline(stream, line))
  {
    if (!line.empty() && line.back() == '\r')
    {
      line.pop_back();
    }

    if (line.empty())
    {
      continue;
    }

    if (firstLine)
    {
      firstLine = false;
      continue;
    }

    const size_t colon = line.find(':');
    if (colon == std::string::npos)
    {
      continue;
    }

    const std::string key = Trim(line.substr(0, colon));
    const std::string value = Trim(line.substr(colon + 1));
    if (!key.empty())
    {
      headers[key] = value;
    }
  }
}

#ifdef _WIN32
bool IsAllowedHttpUrl(const std::string& url)
{
  const std::string lowerUrl = ToLowerAscii(Trim(url));
  return lowerUrl.rfind("https://", 0) == 0 || lowerUrl.rfind("http://", 0) == 0;
}

bool HttpRequestWindows(
  const std::string& method,
  const std::string& url,
  const std::unordered_map<std::string, std::string>& headers,
  const std::string& body,
  NativeHttpResponse& response,
  std::string& errorMessage)
{
  response = NativeHttpResponse{};
  errorMessage.clear();

  if (!IsAllowedHttpUrl(url))
  {
    errorMessage = "Only http/https URLs are allowed for Splicerr HTTP requests.";
    return false;
  }

  const std::wstring wideUrl = Widen(url);
  if (wideUrl.empty())
  {
    errorMessage = "HTTP request URL is empty.";
    return false;
  }

  URL_COMPONENTSW components{};
  components.dwStructSize = sizeof(components);
  components.dwSchemeLength = static_cast<DWORD>(-1);
  components.dwHostNameLength = static_cast<DWORD>(-1);
  components.dwUrlPathLength = static_cast<DWORD>(-1);
  components.dwExtraInfoLength = static_cast<DWORD>(-1);

  if (!InternetCrackUrlW(wideUrl.c_str(), 0, 0, &components))
  {
    errorMessage = "HTTP request URL could not be parsed.";
    return false;
  }

  const std::wstring host(
    components.lpszHostName,
    components.dwHostNameLength);
  std::wstring objectPath(
    components.lpszUrlPath ? components.lpszUrlPath : L"/",
    components.dwUrlPathLength);
  if (objectPath.empty())
  {
    objectPath = L"/";
  }
  if (components.lpszExtraInfo && components.dwExtraInfoLength > 0)
  {
    objectPath.append(components.lpszExtraInfo, components.dwExtraInfoLength);
  }

  const std::wstring wideMethod = Widen(method.empty() ? "GET" : method);
  const bool secure = components.nScheme == INTERNET_SCHEME_HTTPS;

  HINTERNET session = InternetOpenW(
    L"Splicerr/1.0",
    INTERNET_OPEN_TYPE_PRECONFIG,
    nullptr,
    nullptr,
    0);
  if (!session)
  {
    errorMessage = "HTTP session could not be created.";
    return false;
  }

  constexpr DWORD kConnectTimeoutMs = 10000;
  constexpr DWORD kSendTimeoutMs = 30000;
  constexpr DWORD kReceiveTimeoutMs = 30000;
  InternetSetOptionW(
    session,
    INTERNET_OPTION_CONNECT_TIMEOUT,
    const_cast<DWORD*>(&kConnectTimeoutMs),
    sizeof(kConnectTimeoutMs));
  InternetSetOptionW(
    session,
    INTERNET_OPTION_SEND_TIMEOUT,
    const_cast<DWORD*>(&kSendTimeoutMs),
    sizeof(kSendTimeoutMs));
  InternetSetOptionW(
    session,
    INTERNET_OPTION_RECEIVE_TIMEOUT,
    const_cast<DWORD*>(&kReceiveTimeoutMs),
    sizeof(kReceiveTimeoutMs));

  HINTERNET connection = InternetConnectW(
    session,
    host.c_str(),
    components.nPort,
    nullptr,
    nullptr,
    INTERNET_SERVICE_HTTP,
    0,
    0);
  if (!connection)
  {
    InternetCloseHandle(session);
    errorMessage = "HTTP connection could not be created.";
    return false;
  }

  const wchar_t* acceptTypes[] = {L"*/*", nullptr};
  DWORD requestFlags =
    INTERNET_FLAG_RELOAD |
    INTERNET_FLAG_NO_CACHE_WRITE |
    INTERNET_FLAG_KEEP_CONNECTION |
    INTERNET_FLAG_NO_UI |
    INTERNET_FLAG_NO_AUTH;
  if (secure)
  {
    requestFlags |= INTERNET_FLAG_SECURE;
  }

  HINTERNET request = HttpOpenRequestW(
    connection,
    wideMethod.c_str(),
    objectPath.c_str(),
    nullptr,
    nullptr,
    acceptTypes,
    requestFlags,
    0);
  if (!request)
  {
    InternetCloseHandle(connection);
    InternetCloseHandle(session);
    errorMessage = "HTTP request could not be created.";
    return false;
  }

  std::wstring rawHeadersWide;
  for (const auto& header : headers)
  {
    rawHeadersWide += Widen(header.first);
    rawHeadersWide += L": ";
    rawHeadersWide += Widen(header.second);
    rawHeadersWide += L"\r\n";
  }

  const BOOL sendResult = HttpSendRequestW(
    request,
    rawHeadersWide.empty() ? nullptr : rawHeadersWide.c_str(),
    rawHeadersWide.empty() ? 0 : static_cast<DWORD>(-1),
    body.empty() ? nullptr : const_cast<char*>(body.data()),
    static_cast<DWORD>(body.size()));
  if (!sendResult)
  {
    InternetCloseHandle(request);
    InternetCloseHandle(connection);
    InternetCloseHandle(session);
    errorMessage = "HTTP request could not be sent.";
    return false;
  }

  DWORD statusCode = 0;
  DWORD statusCodeSize = sizeof(statusCode);
  if (HttpQueryInfoW(
        request,
        HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER,
        &statusCode,
        &statusCodeSize,
        nullptr))
  {
    response.statusCode = static_cast<int>(statusCode);
  }

  DWORD rawHeadersSize = 0;
  HttpQueryInfoW(request, HTTP_QUERY_RAW_HEADERS_CRLF, nullptr, &rawHeadersSize, nullptr);
  if (GetLastError() == ERROR_INSUFFICIENT_BUFFER && rawHeadersSize > 0)
  {
    std::wstring rawHeaders(rawHeadersSize / sizeof(wchar_t), L'\0');
    if (HttpQueryInfoW(
          request,
          HTTP_QUERY_RAW_HEADERS_CRLF,
          rawHeaders.data(),
          &rawHeadersSize,
          nullptr))
    {
      if (!rawHeaders.empty() && rawHeaders.back() == L'\0')
      {
        rawHeaders.pop_back();
      }
      ParseRawHeaders(Narrow(rawHeaders), response.headers);
    }
  }

  for (;;)
  {
    unsigned char buffer[16 * 1024];
    DWORD readSize = 0;
    if (!InternetReadFile(request, buffer, static_cast<DWORD>(sizeof(buffer)), &readSize))
    {
      errorMessage = "HTTP response body could not be read.";
      break;
    }

    if (readSize == 0)
    {
      break;
    }

    if (response.body.size() + static_cast<size_t>(readSize) > kHttpResponseLimitBytes)
    {
      errorMessage = "HTTP response exceeded Splicerr bridge size limit.";
      break;
    }

    response.body.insert(response.body.end(), buffer, buffer + readSize);
  }

  InternetCloseHandle(request);
  InternetCloseHandle(connection);
  InternetCloseHandle(session);

  if (!errorMessage.empty())
  {
    response = NativeHttpResponse{};
    return false;
  }

  response.ok = response.statusCode >= 200 && response.statusCode < 300;
  return true;
}

bool OpenExternalUrl(const std::string& url)
{
  const std::string trimmed = Trim(url);
  if (trimmed.empty())
  {
    return false;
  }

  return reinterpret_cast<INT_PTR>(
           ShellExecuteW(
             g_hwndParent ? g_hwndParent : GetForegroundWindow(),
             L"open",
             Widen(trimmed).c_str(),
             nullptr,
             nullptr,
             SW_SHOWNORMAL)) > 32;
}

std::string PickDirectoryPath()
{
  HRESULT initResult = CoInitializeEx(
    nullptr,
    COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
  const bool shouldUninitialize = SUCCEEDED(initResult);

  std::string selectedPath;
  IFileOpenDialog* dialog = nullptr;
  if (SUCCEEDED(CoCreateInstance(
        CLSID_FileOpenDialog,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&dialog))) &&
      dialog)
  {
    DWORD options = 0;
    dialog->GetOptions(&options);
    dialog->SetOptions(options | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);

    if (SUCCEEDED(dialog->Show(g_hwndParent ? g_hwndParent : GetForegroundWindow())))
    {
      IShellItem* item = nullptr;
      if (SUCCEEDED(dialog->GetResult(&item)) && item)
      {
        PWSTR fileSystemPath = nullptr;
        if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &fileSystemPath)) && fileSystemPath)
        {
          selectedPath = Narrow(fileSystemPath);
          CoTaskMemFree(fileSystemPath);
        }
        item->Release();
      }
    }

    dialog->Release();
  }

  if (shouldUninitialize)
  {
    CoUninitialize();
  }

  return selectedPath;
}

bool SetActiveWebViewZoom(double zoomFactor)
{
  if (zoomFactor <= 0.0)
  {
    return false;
  }

  WebViewInstanceRecord* record = nullptr;
  if (!g_activeInstanceId.empty())
  {
    record = GetInstanceById(g_activeInstanceId);
  }
  if (!record && !g_instanceId.empty())
  {
    record = GetInstanceById(g_instanceId);
  }

  if (!record || !record->controller)
  {
    return false;
  }

  return SUCCEEDED(record->controller->put_ZoomFactor(zoomFactor));
}

bool InsertMediaFileIntoProject(const std::string& path, std::string& errorMessage)
{
  errorMessage.clear();

  if (!InsertMedia)
  {
    errorMessage = "InsertMedia API is unavailable.";
    return false;
  }

  const std::string normalizedPath = NormalizeBridgePath(path);
  if (normalizedPath.empty())
  {
    errorMessage = "Media path is empty.";
    return false;
  }

  if (!RegularFileExists(normalizedPath))
  {
    errorMessage = "Media file does not exist.";
    return false;
  }

  const int result = InsertMedia(normalizedPath.c_str(), 0);
  if (UpdateArrange)
  {
    UpdateArrange();
  }

  if (result == 0)
  {
    errorMessage = "InsertMedia reported failure.";
    return false;
  }

  return true;
}

intptr_t ProjectMediaFileRegistrationCallback(void* userData, int msg, void* parm)
{
  (void)userData;
  (void)parm;

  if (msg == 0x100)
  {
    return reinterpret_cast<intptr_t>(kProjectMediaSubdirectory);
  }

  return 0;
}

bool RegisterProjectMediaFile(const std::string& path, std::string& errorMessage)
{
  errorMessage.clear();

  if (!plugin_register)
  {
    errorMessage = "plugin_register API is unavailable.";
    return false;
  }

  if (!EnumProjects)
  {
    errorMessage = "EnumProjects API is unavailable.";
    return false;
  }

  const std::string normalizedPath = NormalizeBridgePath(path);
  if (normalizedPath.empty())
  {
    errorMessage = "Media path is empty.";
    return false;
  }

  if (!RegularFileExists(normalizedPath))
  {
    errorMessage = "Media file does not exist.";
    return false;
  }

  char projectPathBuffer[4096] = {};
  ReaProject* project = EnumProjects(-1, projectPathBuffer, static_cast<int>(sizeof(projectPathBuffer)));
  if (!project)
  {
    errorMessage = "Active project is unavailable.";
    return false;
  }

  std::string projectIdentity = projectPathBuffer;
  if (projectIdentity.empty())
  {
    std::ostringstream fallbackProjectIdentity;
    fallbackProjectIdentity << "project@" << project;
    projectIdentity = fallbackProjectIdentity.str();
  }

  const std::string registrationKey =
    BuildProjectMediaRegistrationKey(projectIdentity, normalizedPath);
  if (g_registeredProjectMediaKeys.find(registrationKey) != g_registeredProjectMediaKeys.end())
  {
    return true;
  }

  void* registrationArgs[4] = {
    (void*)normalizedPath.c_str(),
    project,
    nullptr,
    reinterpret_cast<void*>(ProjectMediaFileRegistrationCallback),
  };

  const int registrationResult = plugin_register("file_in_project_ex2", registrationArgs);
  if (registrationResult == 0)
  {
    errorMessage = "REAPER rejected the project media registration.";
    return false;
  }

  g_registeredProjectMediaKeys.insert(registrationKey);
  return true;
}

class SingleFormatEtcEnumerator : public IEnumFORMATETC
{
public:
  explicit SingleFormatEtcEnumerator(const FORMATETC& format)
    : m_refCount(1), m_format(format)
  {
  }

  STDMETHODIMP QueryInterface(REFIID riid, void** ppvObject) override
  {
    if (!ppvObject)
    {
      return E_POINTER;
    }

    *ppvObject = nullptr;
    if (riid == IID_IUnknown || riid == IID_IEnumFORMATETC)
    {
      *ppvObject = static_cast<IEnumFORMATETC*>(this);
      AddRef();
      return S_OK;
    }

    return E_NOINTERFACE;
  }

  STDMETHODIMP_(ULONG) AddRef() override
  {
    return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
  }

  STDMETHODIMP_(ULONG) Release() override
  {
    const ULONG count = static_cast<ULONG>(InterlockedDecrement(&m_refCount));
    if (count == 0)
    {
      delete this;
    }
    return count;
  }

  STDMETHODIMP Next(
    ULONG celt,
    FORMATETC* rgelt,
    ULONG* pceltFetched) override
  {
    if (!rgelt)
    {
      return E_POINTER;
    }

    if (pceltFetched)
    {
      *pceltFetched = 0;
    }

    if (celt == 0 || m_consumed)
    {
      return S_FALSE;
    }

    rgelt[0] = m_format;
    m_consumed = true;
    if (pceltFetched)
    {
      *pceltFetched = 1;
    }

    return S_OK;
  }

  STDMETHODIMP Skip(ULONG celt) override
  {
    if (!m_consumed && celt > 0)
    {
      m_consumed = true;
      return S_OK;
    }

    return S_FALSE;
  }

  STDMETHODIMP Reset() override
  {
    m_consumed = false;
    return S_OK;
  }

  STDMETHODIMP Clone(IEnumFORMATETC** ppEnum) override
  {
    if (!ppEnum)
    {
      return E_POINTER;
    }

    *ppEnum = nullptr;
    auto* clone = new SingleFormatEtcEnumerator(m_format);
    clone->m_consumed = m_consumed;
    *ppEnum = clone;
    return S_OK;
  }

private:
  LONG m_refCount = 1;
  FORMATETC m_format{};
  bool m_consumed = false;
};

class FileDropDataObject : public IDataObject
{
public:
  explicit FileDropDataObject(std::vector<std::wstring> paths)
    : m_refCount(1), m_paths(std::move(paths))
  {
    m_format.cfFormat = CF_HDROP;
    m_format.dwAspect = DVASPECT_CONTENT;
    m_format.lindex = -1;
    m_format.ptd = nullptr;
    m_format.tymed = TYMED_HGLOBAL;
  }

  STDMETHODIMP QueryInterface(REFIID riid, void** ppvObject) override
  {
    if (!ppvObject)
    {
      return E_POINTER;
    }

    *ppvObject = nullptr;
    if (riid == IID_IUnknown || riid == IID_IDataObject)
    {
      *ppvObject = static_cast<IDataObject*>(this);
      AddRef();
      return S_OK;
    }

    return E_NOINTERFACE;
  }

  STDMETHODIMP_(ULONG) AddRef() override
  {
    return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
  }

  STDMETHODIMP_(ULONG) Release() override
  {
    const ULONG count = static_cast<ULONG>(InterlockedDecrement(&m_refCount));
    if (count == 0)
    {
      delete this;
    }
    return count;
  }

  STDMETHODIMP GetData(FORMATETC* pformatetcIn, STGMEDIUM* pmedium) override
  {
    if (!pformatetcIn || !pmedium)
    {
      return E_POINTER;
    }

    HRESULT queryResult = QueryGetData(pformatetcIn);
    if (FAILED(queryResult))
    {
      return queryResult;
    }

    HGLOBAL hGlobal = CreateHDropHandle();
    if (!hGlobal)
    {
      return E_OUTOFMEMORY;
    }

    pmedium->tymed = TYMED_HGLOBAL;
    pmedium->hGlobal = hGlobal;
    pmedium->pUnkForRelease = nullptr;
    return S_OK;
  }

  STDMETHODIMP GetDataHere(FORMATETC*, STGMEDIUM*) override
  {
    return DATA_E_FORMATETC;
  }

  STDMETHODIMP QueryGetData(FORMATETC* pformatetc) override
  {
    if (!pformatetc)
    {
      return E_POINTER;
    }

    if (pformatetc->cfFormat != CF_HDROP)
    {
      return DV_E_FORMATETC;
    }

    if (!(pformatetc->tymed & TYMED_HGLOBAL))
    {
      return DV_E_TYMED;
    }

    if (pformatetc->dwAspect != DVASPECT_CONTENT)
    {
      return DV_E_DVASPECT;
    }

    return S_OK;
  }

  STDMETHODIMP GetCanonicalFormatEtc(FORMATETC*, FORMATETC* pformatetcOut) override
  {
    if (pformatetcOut)
    {
      pformatetcOut->ptd = nullptr;
    }
    return E_NOTIMPL;
  }

  STDMETHODIMP SetData(FORMATETC*, STGMEDIUM*, BOOL) override
  {
    return E_NOTIMPL;
  }

  STDMETHODIMP EnumFormatEtc(DWORD dwDirection, IEnumFORMATETC** ppenumFormatEtc) override
  {
    if (!ppenumFormatEtc)
    {
      return E_POINTER;
    }

    *ppenumFormatEtc = nullptr;
    if (dwDirection != DATADIR_GET)
    {
      return E_NOTIMPL;
    }

    *ppenumFormatEtc = new SingleFormatEtcEnumerator(m_format);
    return S_OK;
  }

  STDMETHODIMP DAdvise(FORMATETC*, DWORD, IAdviseSink*, DWORD*) override
  {
    return OLE_E_ADVISENOTSUPPORTED;
  }

  STDMETHODIMP DUnadvise(DWORD) override
  {
    return OLE_E_ADVISENOTSUPPORTED;
  }

  STDMETHODIMP EnumDAdvise(IEnumSTATDATA**) override
  {
    return OLE_E_ADVISENOTSUPPORTED;
  }

private:
  HGLOBAL CreateHDropHandle() const
  {
    size_t characterCount = 1;
    for (const auto& path : m_paths)
    {
      characterCount += path.size() + 1;
    }

    const SIZE_T totalBytes =
      sizeof(DROPFILES) + (characterCount * sizeof(wchar_t));
    HGLOBAL hGlobal = GlobalAlloc(GHND | GMEM_SHARE, totalBytes);
    if (!hGlobal)
    {
      return nullptr;
    }

    auto* dropFiles = static_cast<DROPFILES*>(GlobalLock(hGlobal));
    if (!dropFiles)
    {
      GlobalFree(hGlobal);
      return nullptr;
    }

    dropFiles->pFiles = sizeof(DROPFILES);
    dropFiles->fWide = TRUE;

    auto* cursor = reinterpret_cast<wchar_t*>(
      reinterpret_cast<unsigned char*>(dropFiles) + sizeof(DROPFILES));
    for (const auto& path : m_paths)
    {
      memcpy(cursor, path.c_str(), (path.size() + 1) * sizeof(wchar_t));
      cursor += path.size() + 1;
    }
    *cursor = L'\0';

    GlobalUnlock(hGlobal);
    return hGlobal;
  }

  LONG m_refCount = 1;
  FORMATETC m_format{};
  std::vector<std::wstring> m_paths;
};

class SimpleDropSource : public IDropSource
{
public:
  STDMETHODIMP QueryInterface(REFIID riid, void** ppvObject) override
  {
    if (!ppvObject)
    {
      return E_POINTER;
    }

    *ppvObject = nullptr;
    if (riid == IID_IUnknown || riid == IID_IDropSource)
    {
      *ppvObject = static_cast<IDropSource*>(this);
      AddRef();
      return S_OK;
    }

    return E_NOINTERFACE;
  }

  STDMETHODIMP_(ULONG) AddRef() override
  {
    return static_cast<ULONG>(InterlockedIncrement(&m_refCount));
  }

  STDMETHODIMP_(ULONG) Release() override
  {
    const ULONG count = static_cast<ULONG>(InterlockedDecrement(&m_refCount));
    if (count == 0)
    {
      delete this;
    }
    return count;
  }

  STDMETHODIMP QueryContinueDrag(BOOL fEscapePressed, DWORD grfKeyState) override
  {
    if (fEscapePressed)
    {
      return DRAGDROP_S_CANCEL;
    }

    if (!(grfKeyState & MK_LBUTTON))
    {
      return DRAGDROP_S_DROP;
    }

    return S_OK;
  }

  STDMETHODIMP GiveFeedback(DWORD) override
  {
    return DRAGDROP_S_USEDEFAULTCURSORS;
  }

private:
  LONG m_refCount = 1;
};

bool StartFileDragOperation(const std::vector<std::string>& paths)
{
  std::vector<std::wstring> normalizedPaths;

  for (const std::string& path : paths)
  {
    const std::string normalizedPath = NormalizeBridgePath(path);
    if (normalizedPath.empty() || !RegularFileExists(normalizedPath))
    {
      continue;
    }

    normalizedPaths.push_back(Widen(normalizedPath));
  }

  if (normalizedPaths.empty())
  {
    return false;
  }

  HRESULT initResult = OleInitialize(nullptr);
  const bool shouldUninitialize = SUCCEEDED(initResult);

  auto* dataObject = new FileDropDataObject(normalizedPaths);
  auto* dropSource = new SimpleDropSource();
  DWORD effect = DROPEFFECT_NONE;
  const HRESULT dragResult = DoDragDrop(dataObject, dropSource, DROPEFFECT_COPY, &effect);
  dropSource->Release();
  dataObject->Release();

  if (shouldUninitialize)
  {
    OleUninitialize();
  }

  return dragResult == DRAGDROP_S_DROP || (SUCCEEDED(dragResult) && effect != DROPEFFECT_NONE);
}
#endif

std::string BuildBootstrapScript()
{
  char timeoutBuffer[16];
  snprintf(timeoutBuffer, sizeof(timeoutBuffer), "%d", kBridgeTimeoutMs);
  char httpTimeoutBuffer[16];
  snprintf(httpTimeoutBuffer, sizeof(httpTimeoutBuffer), "%d", kHttpBridgeTimeoutMs);

  return std::string(R"JS(
(function () {
  if (window.__splicerrBridgeBootstrapped) {
    if (window.ReaperAPI) {
      document.dispatchEvent(new Event('reaperapi-ready'));
    }
    return;
  }

  window.__splicerrBridgeBootstrapped = true;

  const pending = new Map();
  let nextRequestId = 1;
  const defaultTimeoutMs = )JS") + timeoutBuffer + R"JS(;
  const httpTimeoutMs = )JS" + httpTimeoutBuffer + R"JS(;

  function emitUnavailable() {
    document.dispatchEvent(new Event('reaperapi-unavailable'));
  }

  function onNativeMessage(payload) {
    if (!payload || payload.__splicerrBridge !== true || payload.kind !== 'response') {
      return;
    }

    const key = String(payload.id ?? '');
    const entry = pending.get(key);

    if (!entry) {
      return;
    }

    pending.delete(key);
    window.clearTimeout(entry.timeoutId);

    if (payload.ok) {
      entry.resolve(payload.result);
      return;
    }

    entry.reject(new Error(String(payload.error || 'Native bridge call failed')));
  }

  function postNative(payload) {
    if (window.chrome && window.chrome.webview && typeof window.chrome.webview.postMessage === 'function') {
      window.chrome.webview.postMessage(payload);
      return true;
    }

    const appleBridge =
      window.webkit &&
      window.webkit.messageHandlers &&
      window.webkit.messageHandlers.splicerrBridge;

    if (appleBridge && typeof appleBridge.postMessage === 'function') {
      appleBridge.postMessage(payload);
      return true;
    }

    return false;
  }

  if (window.chrome && window.chrome.webview && typeof window.chrome.webview.addEventListener === 'function') {
    window.chrome.webview.addEventListener('message', function (event) {
      onNativeMessage(event.data);
    });
  }

  window.addEventListener('splicerr-native-message', function (event) {
    onNativeMessage(event.detail);
  });

  function getNativeTimeoutMs(method, args) {
    if (method !== 'HttpRequest') {
      return defaultTimeoutMs;
    }

    const request = Array.isArray(args) ? args[0] : null;
    const requestedTimeoutMs = request && Number(request.timeoutMs);
    if (Number.isFinite(requestedTimeoutMs) && requestedTimeoutMs > 0) {
      return Math.max(defaultTimeoutMs, requestedTimeoutMs);
    }

    return httpTimeoutMs;
  }

  function callNative(method, args) {
    return new Promise(function (resolve, reject) {
      const id = String(nextRequestId++);
      const payload = {
        __splicerrBridge: true,
        kind: 'request',
        id: id,
        method: method,
        args: Array.isArray(args) ? args : [],
      };

      const timeoutId = window.setTimeout(function () {
        pending.delete(id);
        reject(new Error('Timed out waiting for native bridge response'));
      }, getNativeTimeoutMs(method, args));

      pending.set(id, { resolve: resolve, reject: reject, timeoutId: timeoutId });

      if (postNative(payload)) {
        return;
      }

      pending.delete(id);
      window.clearTimeout(timeoutId);
      reject(new Error('Native bridge transport unavailable'));
    });
  }

  function callFrontendRuntime(methodName, args) {
    const runtime = window.SplicerrRuntime;
    const runtimeMethod = runtime && runtime[methodName];

    if (typeof runtimeMethod !== 'function') {
      return null;
    }

    try {
      return Promise.resolve(runtimeMethod.apply(runtime, Array.isArray(args) ? args : []));
    } catch (error) {
      return Promise.reject(error);
    }
  }

  const reaperApi = {
    FileExists: function (path) {
      return callNative('FileExists', [path == null ? '' : String(path)]);
    },
    FileMkdir: function (path) {
      return callNative('FileMkdir', [path == null ? '' : String(path)]);
    },
    FileReadBinary: function (path) {
      return callNative('FileReadBinary', [path == null ? '' : String(path)]);
    },
    FileReadText: function (path) {
      return callNative('FileReadText', [path == null ? '' : String(path)]);
    },
    FileStat: function (path) {
      return callNative('FileStat', [path == null ? '' : String(path)]);
    },
    FileWriteBinary: function (path, dataBase64) {
      return callNative('FileWriteBinary', [path == null ? '' : String(path), dataBase64 == null ? '' : String(dataBase64)]);
    },
    FileWriteText: function (path, text) {
      return callNative('FileWriteText', [path == null ? '' : String(path), text == null ? '' : String(text)]);
    },
    GetCapabilities: function () {
      return callNative('GetCapabilities', []);
    },
    GetPlatformInfo: function () {
      return callNative('GetPlatformInfo', []);
    },
    GetProjectCovers: function (projectIds) {
      return callNative('GetProjectCovers', [Array.isArray(projectIds) ? projectIds : []]);
    },
    AutoAssignProjectCover: function (projectId, query, reroll) {
      return callNative('AutoAssignProjectCover', [projectId == null ? '' : String(projectId), query == null ? '' : String(query), Boolean(reroll)]);
    },
    GetProjectPath: function () {
      return callNative('GetProjectPath', []);
    },
    GetLoopFitContext: function () {
      return callNative('GetLoopFitContext', []);
    },
    CaptureInsertTarget: function () {
      return callNative('CaptureInsertTarget', []);
    },
    CreatePresetInsertTargets: function (tracks) {
      return callNative('CreatePresetInsertTargets', [Array.isArray(tracks) ? tracks : []]);
    },
    HttpRequest: function (request) {
      return callNative('HttpRequest', [request && typeof request === 'object' ? request : {}]);
    },
    InsertMediaFile: function (path) {
      return callNative('InsertMediaFile', [path == null ? '' : String(path)]);
    },
    RegisterProjectMediaFile: function (path) {
      return callNative('RegisterProjectMediaFile', [path == null ? '' : String(path)]);
    },
    OpenExternal: function (url) {
      return callNative('OpenExternal', [url == null ? '' : String(url)]);
    },
    GetProjectTextDiff: function (currentProjectPath, comparedProjectPath) {
      return callNative('GetProjectTextDiff', [currentProjectPath == null ? '' : String(currentProjectPath), comparedProjectPath == null ? '' : String(comparedProjectPath)]);
    },
    GetProjectRoots: function () {
      return callNative('GetProjectRoots', []);
    },
    GetSelectedTrackCount: function () {
      return callNative('GetSelectedTrackCount', []);
    },
    GetTransportState: function () {
      return callNative('GetTransportState', []);
    },
    GetWorkspaceSnapshot: function (projectRoots) {
      return callNative('GetWorkspaceSnapshot', [Array.isArray(projectRoots) ? projectRoots : []]);
    },
    GetSoundBrowserSnapshot: function () {
      return callNative('GetSoundBrowserSnapshot', []);
    },
    Main_OnCommand: function (commandId, flag) {
      return callNative('Main_OnCommand', [commandId, flag == null ? 0 : flag]);
    },
    OpenProject: function (projectPath) {
      return callNative('OpenProject', [projectPath]);
    },
    PreviewSample: function (sampleId) {
      const result = callFrontendRuntime('previewSample', [sampleId == null ? '' : String(sampleId)]);
      if (result) {
        return result;
      }

      return callNative('PreviewSample', [sampleId == null ? '' : String(sampleId)]);
    },
    PickDirectory: function () {
      return callNative('PickDirectory', []);
    },
    PrepareInsertTarget: function (target) {
      return callNative('PrepareInsertTarget', [target && typeof target === 'object' ? target : {}]);
    },
    SaveSampleToProjectMedia: function (sampleId) {
      const result = callFrontendRuntime('saveSampleToProjectMedia', [sampleId == null ? '' : String(sampleId)]);
      if (result) {
        return result;
      }

      return callNative('SaveSampleToProjectMedia', [sampleId == null ? '' : String(sampleId)]);
    },
    SetWebviewZoom: function (zoom) {
      return callNative('SetWebviewZoom', [zoom == null ? 1 : Number(zoom)]);
    },
    InsertSampleIntoProject: function (sampleId) {
      const result = callFrontendRuntime('insertSampleIntoProject', [sampleId == null ? '' : String(sampleId)]);
      if (result) {
        return result;
      }

      return callNative('InsertSampleIntoProject', [sampleId == null ? '' : String(sampleId)]);
    },
    StartSampleDrag: function (sampleId) {
      const result = callFrontendRuntime('startSampleDrag', [sampleId == null ? '' : String(sampleId)]);
      if (result) {
        return result;
      }

      return callNative('StartSampleDrag', [sampleId == null ? '' : String(sampleId)]);
    },
    StartFileDrag: function (paths, iconPath) {
      return callNative('StartFileDrag', [Array.isArray(paths) ? paths : [], iconPath == null ? '' : String(iconPath)]);
    },
    StopSamplePreview: function () {
      const result = callFrontendRuntime('stopSamplePreview', []);
      if (result) {
        return result;
      }

      return callNative('StopSamplePreview', []);
    },
    SetProjectCover: function (projectId, coverDataUrl) {
      return callNative('SetProjectCover', [projectId == null ? '' : String(projectId), coverDataUrl == null ? '' : String(coverDataUrl)]);
    },
    SetProjectRating: function (projectId, rating) {
      return callNative('SetProjectRating', [projectId == null ? '' : String(projectId), rating == null ? 0 : Number(rating)]);
    },
    SetProjectRoots: function (projectRoots) {
      return callNative('SetProjectRoots', [Array.isArray(projectRoots) ? projectRoots : []]);
    },
  };

  callNative('GetPlatformInfo', [])
    .then(function () {
      window.ReaperAPI = reaperApi;
      document.dispatchEvent(new Event('reaperapi-ready'));
    })
    .catch(function () {
      emitUnavailable();
    });
})();
)JS";
}

} // namespace

std::string GetSplicerrBridgeBootstrapScript()
{
  return BuildBootstrapScript();
}

bool HandleSplicerrBridgeRequestJson(
  const std::string& requestJson,
  std::string& responseJson,
  bool allowPrivilegedCalls)
{
  wdl_json_parser parser;
  wdl_json_element* root = parser.parse(requestJson.c_str(), static_cast<int>(requestJson.size()));

  if (!root)
  {
    return false;
  }

  bool handled = false;

  do
  {
    if (!root->is_object())
    {
      break;
    }

    if (!IsTruthyValue(GetElementString(root->get_item_by_name("__splicerrBridge"))))
    {
      break;
    }

    const std::string kind = GetElementString(root->get_item_by_name("kind"));

    if (kind == "ping")
    {
      handled = true;
      break;
    }

    if (kind != "request")
    {
      break;
    }

    const std::string id = GetElementString(root->get_item_by_name("id"));
    const std::string method = GetElementString(root->get_item_by_name("method"));
    wdl_json_element* args = root->get_item_by_name("args");

    if (id.empty() || method.empty())
    {
      break;
    }

    if (!allowPrivilegedCalls)
    {
      responseJson = BuildResponseJson(
        id,
        false,
        {},
        "Splicerr bridge is unavailable for the current page.");
      handled = true;
      break;
    }

    if (method == "FileExists")
    {
      responseJson = BuildResponseJson(
        id,
        true,
        JsonBool(FileExists(GetElementString(GetArrayItem(args, 0)))),
        {});
      handled = true;
      break;
    }

    if (method == "FileMkdir")
    {
      std::string errorMessage;
      const bool ok = EnsureDirectoryExists(GetElementString(GetArrayItem(args, 0)), errorMessage);
      responseJson = ok
        ? BuildResponseJson(id, true, JsonBool(true), {})
        : BuildResponseJson(id, false, {}, errorMessage);
      handled = true;
      break;
    }

    if (method == "FileReadBinary")
    {
      std::vector<unsigned char> bytes;
      std::string errorMessage;
      const bool ok = ReadBinaryFile(GetElementString(GetArrayItem(args, 0)), bytes, errorMessage);
      responseJson = ok
        ? BuildResponseJson(id, true, JsonString(Base64Encode(bytes)), {})
        : BuildResponseJson(id, false, {}, errorMessage);
      handled = true;
      break;
    }

    if (method == "FileReadText")
    {
      std::string text;
      std::string errorMessage;
      const bool ok = ReadTextFile(GetElementString(GetArrayItem(args, 0)), text, errorMessage);
      responseJson = ok
        ? BuildResponseJson(id, true, JsonString(text), {})
        : BuildResponseJson(id, false, {}, errorMessage);
      handled = true;
      break;
    }

    if (method == "FileStat")
    {
      responseJson = BuildResponseJson(
        id,
        true,
        BuildFileStatJson(GetElementString(GetArrayItem(args, 0))),
        {});
      handled = true;
      break;
    }

    if (method == "FileWriteBinary")
    {
      std::vector<unsigned char> bytes;
      std::string errorMessage;
      if (!DecodeBase64(GetElementString(GetArrayItem(args, 1)), bytes))
      {
        responseJson = BuildResponseJson(id, false, {}, "Binary payload is not valid base64.");
      }
      else if (!WriteBinaryFile(GetElementString(GetArrayItem(args, 0)), bytes, errorMessage))
      {
        responseJson = BuildResponseJson(id, false, {}, errorMessage);
      }
      else
      {
        responseJson = BuildResponseJson(id, true, JsonBool(true), {});
      }
      handled = true;
      break;
    }

    if (method == "FileWriteText")
    {
      std::string errorMessage;
      const bool ok = WriteTextFile(
        GetElementString(GetArrayItem(args, 0)),
        GetElementString(GetArrayItem(args, 1)),
        errorMessage);
      responseJson = ok
        ? BuildResponseJson(id, true, JsonBool(true), {})
        : BuildResponseJson(id, false, {}, errorMessage);
      handled = true;
      break;
    }

    if (method == "GetCapabilities")
    {
      responseJson = BuildResponseJson(id, true, BuildCapabilityListJson(), {});
      handled = true;
      break;
    }

    if (method == "GetPlatformInfo")
    {
      responseJson = BuildResponseJson(id, true, BuildPlatformInfoJson(), {});
      handled = true;
      break;
    }

    if (method == "GetProjectCovers")
    {
      responseJson = BuildResponseJson(id, true, BuildProjectCoverMapJson(GetArrayItem(args, 0)), {});
      handled = true;
      break;
    }

    if (method == "AutoAssignProjectCover")
    {
      const std::string projectId = GetElementString(GetArrayItem(args, 0));
      const std::string query = GetElementString(GetArrayItem(args, 1));
      const bool reroll = IsTruthyValue(GetElementString(GetArrayItem(args, 2)));
      ReaGitProjectCoverResult result;
      std::string errorMessage;

      if (!AutoAssignProjectCover(projectId, query, reroll, result, errorMessage))
      {
        responseJson = BuildResponseJson(id, false, {}, errorMessage);
      }
      else
      {
        responseJson = BuildResponseJson(id, true, BuildProjectCoverResultJson(result), {});
      }

      handled = true;
      break;
    }

    if (method == "GetProjectPath")
    {
      if (!(EnumProjects || GetProjectPathEx || GetProjectPath))
      {
        responseJson = BuildResponseJson(id, false, {}, "Project path API is unavailable.");
      }
      else
      {
        responseJson = BuildResponseJson(id, true, JsonString(ReadCurrentProjectPath()), {});
      }
      handled = true;
      break;
    }

    if (method == "GetLoopFitContext")
    {
      responseJson = BuildResponseJson(id, true, BuildLoopFitContextJson(), {});
      handled = true;
      break;
    }

    if (method == "CaptureInsertTarget")
    {
      InsertTargetSnapshot snapshot;
      std::string errorMessage;
      const bool ok = CaptureInsertTargetSnapshot(snapshot, errorMessage);
      responseJson = ok
        ? BuildResponseJson(id, true, BuildInsertTargetJson(snapshot), {})
        : BuildResponseJson(id, false, {}, errorMessage);
      handled = true;
      break;
    }

    if (method == "CreatePresetInsertTargets")
    {
      std::vector<InsertTargetSnapshot> snapshots;
      std::string errorMessage;
      const bool ok = CreatePresetInsertTargets(GetArrayItem(args, 0), snapshots, errorMessage);
      responseJson = ok
        ? BuildResponseJson(id, true, BuildInsertTargetArrayJson(snapshots), {})
        : BuildResponseJson(id, false, {}, errorMessage);
      handled = true;
      break;
    }

    if (method == "GetProjectRoots")
    {
      if (!GetExtState)
      {
        responseJson = BuildResponseJson(id, false, {}, "Project-root storage API is unavailable.");
      }
      else
      {
        responseJson = BuildResponseJson(id, true, ReadPersistedProjectRootsJson(), {});
      }

      handled = true;
      break;
    }

    if (method == "HttpRequest")
    {
#ifdef _WIN32
      wdl_json_element* requestObject = GetArrayItem(args, 0);
      const std::string url = GetElementString(GetObjectItem(requestObject, "url"));
      const std::string httpMethod = GetElementString(GetObjectItem(requestObject, "method"));
      const std::string body = GetElementString(GetObjectItem(requestObject, "body"));
      const std::unordered_map<std::string, std::string> headers =
        ReadStringObject(GetObjectItem(requestObject, "headers"));
      NativeHttpResponse nativeResponse;
      std::string errorMessage;
      if (!HttpRequestWindows(httpMethod, url, headers, body, nativeResponse, errorMessage))
      {
        responseJson = BuildResponseJson(id, false, {}, errorMessage);
      }
      else
      {
        responseJson = BuildResponseJson(
          id,
          true,
          BuildNativeHttpResponseJson(nativeResponse),
          {});
      }
#else
      responseJson = BuildResponseJson(id, false, {}, "HttpRequest is implemented for Windows builds only.");
#endif
      handled = true;
      break;
    }

    if (method == "InsertMediaFile")
    {
      std::string errorMessage;
      const bool ok = InsertMediaFileIntoProject(
        GetElementString(GetArrayItem(args, 0)),
        errorMessage);
      responseJson = ok
        ? BuildResponseJson(id, true, JsonBool(true), {})
        : BuildResponseJson(id, false, {}, errorMessage);
      handled = true;
      break;
    }

    if (method == "PrepareInsertTarget")
    {
      InsertTargetSnapshot snapshot;
      std::string errorMessage;
      const bool parsed = ParseInsertTargetSnapshot(GetArrayItem(args, 0), snapshot, errorMessage);
      const bool ok = parsed && PrepareInsertTargetSnapshot(snapshot, errorMessage);
      responseJson = ok
        ? BuildResponseJson(id, true, JsonBool(true), {})
        : BuildResponseJson(id, false, {}, errorMessage);
      handled = true;
      break;
    }

    if (method == "RegisterProjectMediaFile")
    {
      std::string errorMessage;
      const bool ok = RegisterProjectMediaFile(
        GetElementString(GetArrayItem(args, 0)),
        errorMessage);
      responseJson = ok
        ? BuildResponseJson(id, true, JsonBool(true), {})
        : BuildResponseJson(id, false, {}, errorMessage);
      handled = true;
      break;
    }

    if (method == "OpenExternal")
    {
#ifdef _WIN32
      responseJson = BuildResponseJson(
        id,
        true,
        JsonBool(OpenExternalUrl(GetElementString(GetArrayItem(args, 0)))),
        {});
#else
      responseJson = BuildResponseJson(id, false, {}, "OpenExternal is implemented for Windows builds only.");
#endif
      handled = true;
      break;
    }

    if (method == "GetProjectTextDiff")
    {
      const std::string currentProjectPath = GetElementString(GetArrayItem(args, 0));
      const std::string comparedProjectPath = GetElementString(GetArrayItem(args, 1));

      if (currentProjectPath.empty() || comparedProjectPath.empty())
      {
        responseJson = BuildResponseJson(id, false, {}, "Both project paths are required for text diff.");
      }
      else if (!RegularFileExists(currentProjectPath) || !RegularFileExists(comparedProjectPath))
      {
        responseJson = BuildResponseJson(id, false, {}, "One of the project files for text diff does not exist.");
      }
      else
      {
        responseJson = BuildResponseJson(
          id,
          true,
          JsonString(BuildProjectTextDiffReport(currentProjectPath, comparedProjectPath)),
          {});
      }

      handled = true;
      break;
    }

    if (method == "GetSelectedTrackCount")
    {
      if (CountSelectedTracks2)
      {
        responseJson = BuildResponseJson(
          id,
          true,
          std::to_string(CountSelectedTracks2(nullptr, false)),
          {});
      }
      else if (CountSelectedTracks)
      {
        responseJson = BuildResponseJson(
          id,
          true,
          std::to_string(CountSelectedTracks(nullptr)),
          {});
      }
      else
      {
        responseJson = BuildResponseJson(id, false, {}, "Selected-track API is unavailable.");
      }

      handled = true;
      break;
    }

    if (method == "GetTransportState")
    {
      if (!GetPlayState)
      {
        responseJson = BuildResponseJson(id, false, {}, "Transport API is unavailable.");
      }
      else
      {
        responseJson = BuildResponseJson(id, true, std::to_string(GetPlayState()), {});
      }

      handled = true;
      break;
    }

    if (method == "GetWorkspaceSnapshot")
    {
      std::vector<std::string> projectRoots = ReadPersistedProjectRoots();
      wdl_json_element* requestedProjectRoots = GetArrayItem(args, 0);
      if (requestedProjectRoots && requestedProjectRoots->is_array())
      {
        projectRoots = ReadStringArray(requestedProjectRoots);
      }

      responseJson = BuildResponseJson(
        id,
        true,
        BuildWorkspaceSnapshotJson(projectRoots),
        {});
      handled = true;
      break;
    }

    if (method == "GetSoundBrowserSnapshot")
    {
      responseJson = BuildResponseJson(id, true, BuildSoundBrowserSnapshotJson(), {});
      handled = true;
      break;
    }

    if (method == "PickDirectory")
    {
#ifdef _WIN32
      const std::string pickedPath = PickDirectoryPath();
      responseJson = BuildResponseJson(
        id,
        true,
        pickedPath.empty() ? "null" : JsonString(pickedPath),
        {});
#else
      responseJson = BuildResponseJson(id, false, {}, "PickDirectory is implemented for Windows builds only.");
#endif
      handled = true;
      break;
    }

    if (
      method == "PreviewSample" ||
      method == "SaveSampleToProjectMedia" ||
      method == "InsertSampleIntoProject" ||
      method == "StartSampleDrag" ||
      method == "StopSamplePreview")
    {
      responseJson = BuildResponseJson(
        id,
        false,
        {},
        method + " is not implemented in this Splicerr build yet.");
      handled = true;
      break;
    }

    if (method == "SetWebviewZoom")
    {
#ifdef _WIN32
      responseJson = BuildResponseJson(
        id,
        true,
        JsonBool(SetActiveWebViewZoom(GetElementDouble(GetArrayItem(args, 0), 1.0))),
        {});
#else
      responseJson = BuildResponseJson(id, false, {}, "SetWebviewZoom is implemented for Windows builds only.");
#endif
      handled = true;
      break;
    }

    if (method == "Main_OnCommand")
    {
      if (!Main_OnCommand)
      {
        responseJson = BuildResponseJson(id, false, {}, "Main_OnCommand is unavailable.");
      }
      else
      {
        const int commandId = GetElementInt(GetArrayItem(args, 0), 0);
        const int flag = GetElementInt(GetArrayItem(args, 1), 0);

        if (commandId <= 0)
        {
          responseJson = BuildResponseJson(id, false, {}, "Command id must be a positive integer.");
        }
        else
        {
          Main_OnCommand(commandId, flag);
          responseJson = BuildResponseJson(id, true, "true", {});
        }
      }

      handled = true;
      break;
    }

    if (method == "OpenProject")
    {
      if (!Main_openProject)
      {
        responseJson = BuildResponseJson(id, false, {}, "Main_openProject is unavailable.");
      }
      else
      {
        const std::string projectPath = NormalizeBridgePath(GetElementString(GetArrayItem(args, 0)));

        if (projectPath.empty())
        {
          responseJson = BuildResponseJson(id, false, {}, "Project path is required.");
        }
        else if (!RegularFileExists(projectPath))
        {
          responseJson = BuildResponseJson(id, false, {}, "Project file does not exist.");
        }
        else
        {
          Main_openProject(projectPath.c_str());
          responseJson = BuildResponseJson(id, true, "true", {});
        }
      }

      handled = true;
      break;
    }

    if (method == "StartFileDrag")
    {
      const std::vector<std::string> filePaths = ReadStringArray(GetArrayItem(args, 0));
#ifdef _WIN32
      responseJson = BuildResponseJson(
        id,
        true,
        JsonBool(StartFileDragOperation(filePaths)),
        {});
#else
      (void)filePaths;
      responseJson = BuildResponseJson(id, false, {}, "StartFileDrag is implemented for Windows builds only.");
#endif
      handled = true;
      break;
    }

    if (method == "SetProjectRoots")
    {
      if (!SetExtState)
      {
        responseJson = BuildResponseJson(id, false, {}, "Project-root storage API is unavailable.");
        handled = true;
        break;
      }

      wdl_json_element* projectRoots = GetArrayItem(args, 0);

      if (!projectRoots || !projectRoots->is_array())
      {
        responseJson = BuildResponseJson(id, false, {}, "SetProjectRoots expects an array of strings.");
        handled = true;
        break;
      }

      const std::vector<std::string> normalizedProjectRoots =
        NormalizeAndResolveProjectRoots(ReadStringArray(projectRoots));
      const std::string projectRootsJson = BuildStringArrayJson(normalizedProjectRoots);
      SetExtState(kProjectRootsExtSection, kProjectRootsExtKey, projectRootsJson.c_str(), true);
      responseJson = BuildResponseJson(id, true, JsonBool(true), {});
      handled = true;
      break;
    }

    if (method == "SetProjectCover")
    {
      const std::string projectId = GetElementString(GetArrayItem(args, 0));
      const std::string coverDataUrl = GetElementString(GetArrayItem(args, 1));
      std::string persistedCoverDataUrl;
      std::string errorMessage;

      if (!PersistProjectCoverFromDataUrl(projectId, coverDataUrl, persistedCoverDataUrl, errorMessage))
      {
        responseJson = BuildResponseJson(id, false, {}, errorMessage);
      }
      else
      {
        responseJson = BuildResponseJson(id, true, JsonString(persistedCoverDataUrl), {});
      }

      handled = true;
      break;
    }

    if (method == "SetProjectRating")
    {
      const std::string projectId = GetElementString(GetArrayItem(args, 0));
      const int rating = GetElementInt(GetArrayItem(args, 1), 0);
      std::string errorMessage;

      if (!PersistProjectRating(projectId, rating, errorMessage))
      {
        responseJson = BuildResponseJson(id, false, {}, errorMessage);
      }
      else
      {
        responseJson = BuildResponseJson(id, true, JsonBool(true), {});
      }

      handled = true;
      break;
    }

    responseJson = BuildResponseJson(
      id,
      false,
      {},
      std::string("Unknown bridge method: ") + method);
    handled = true;
  }
  while (false);

  delete root;
  return handled;
}
