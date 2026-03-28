#include "reagit_backend.h"

#include "helpers.h"
#include "log.h"
#include "globals.h"
#include "WDL/jsonparse.h"
#include "WDL/wdl_base64.h"

#include <algorithm>
#include <array>
#include <bit>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <limits>
#include <optional>
#include <random>
#include <regex>
#include <set>
#include <sstream>
#include <string_view>
#include <unordered_map>
#include <unordered_set>

#ifdef _WIN32
  #include <wincrypt.h>
  #include <wininet.h>
  #ifdef INT64
    #undef INT64
  #endif
  #include <wincodec.h>
#endif

namespace {

namespace fs = std::filesystem;

constexpr const char* kProjectRatingsExtSection = "ReaGit.ProjectRatings";
constexpr const char* kProjectCoversExtSection = "ReaGit.ProjectCovers";
constexpr const char* kProjectOpenTimeExtSection = "ReaGit.ProjectOpenTime";
constexpr const char* kProjectActiveTimeExtSection = "ReaGit.ProjectActiveTime";
constexpr const char* kProjectLastSeenExtSection = "ReaGit.ProjectLastSeen";
constexpr const char* kProjectTimerSettingsExtSection = "ReaGit.ProjectTimerSettings";
constexpr const char* kProjectOpenTimerEnabledExtKey = "open_enabled";
constexpr const char* kProjectActiveTimerEnabledExtKey = "active_enabled";
constexpr const char* kProjectTimeExportDirectory = "ReaGit";
constexpr const char* kProjectTimeExportFileName = "project-time-tracking.json";
constexpr const char* kPreviewCacheExtSection = "ReaGit.PreviewCache";
constexpr const char* kPreviewAutorenderEnabledExtKey = "autorender_enabled";
constexpr const char* kPreviewCacheDirectory = "preview-cache";
constexpr const char* kPreviewCacheFileExtension = ".ogg";
constexpr const char* kPreviewOggRenderFormat = "vggo";
constexpr const char* kProjectMediaDirectory = "media";
constexpr const char* kProjectCoverFileName = "reagit-cover.png";
constexpr const char* kProjectCoverMetadataFileName = "reagit-cover.json";
constexpr const char* kProjectCoverRegistryFileName = "cover-registry.json";
constexpr const char* kDuckDuckGoSearchOrigin = "https://duckduckgo.com";
constexpr const char* kDuckDuckGoImageSearchPath = "/i.js";
constexpr int kProjectCoverSize = 128;
constexpr size_t kProjectCoverMaxDownloadBytes = 8 * 1024 * 1024;
constexpr size_t kProjectCoverMaxHtmlBytes = 1024 * 1024;
constexpr size_t kProjectCoverMaxPersistedBytes = 1024 * 1024;
constexpr int kProjectCoverVisualHashThreshold = 5;
constexpr double kTelemetryFlushSeconds = 5.0;
constexpr double kActiveInputGraceSeconds = 5.0;
constexpr double kPreviewRenderDurationSeconds = 10.0;
constexpr double kPreviewRenderMinimumProjectLengthSeconds = 2.0;
constexpr int kSaveProjectCommandId = 40026;
constexpr int kSaveProjectAsCommandId = 40022;
constexpr int kSaveAndRenderProxyCommandId = 42332;
constexpr int kRenderProjectMostRecentSettingsCommandId = 41824;

struct VersionDiffSummary {
  int addedTracks = 0;
  int removedTracks = 0;
  int fxTouched = 0;
  int markersTouched = 0;
  int tempoShift = 0;
  std::string summary;
};

struct ParsedProjectFile {
  double arrangementDurationSeconds = 0.0;
  double arrangementEndSeconds = 0.0;
  double arrangementStartSeconds = std::numeric_limits<double>::max();
  std::string path;
  std::string title;
  std::string createdAt;
  std::string keySignature = "Unknown";
  std::vector<std::string> lines;
  std::vector<std::string> markerNames;
  std::vector<std::string> pluginNames;
  std::vector<std::string> sourceFileNames;
  std::vector<std::string> trackNames;
  std::array<int, 12> pitchClassHistogram{};
  int audioSourceCount = 0;
  double bpm = 0.0;
  int frozenTrackCount = 0;
  int itemCount = 0;
  int markerCount = 0;
  int midiSourceCount = 0;
  int noteEventCount = 0;
  int pluginCount = 0;
  int takeCount = 0;
  int trackCount = 0;
};

struct ProjectScanEntry {
  fs::path currentPath;
  fs::path rootPath;
  std::vector<fs::path> backupPaths;
};

struct WorkspaceScanStats {
  size_t backupProjectFiles = 0;
  size_t currentProjectFiles = 0;
  size_t reachableRoots = 0;
  size_t scannedRoots = 0;
};

struct HttpResponse {
  int statusCode = 0;
  std::string contentType;
  std::string body;
};

struct CoverSearchCandidate {
  std::string imageToken;
  std::string imageUrl;
  std::string pageUrl;
  std::string source;
  std::string thumbnailUrl;
  std::string title;
  int height = 0;
  int width = 0;
};

struct CoverRegistryEntry {
  std::string assignedAt;
  std::string imageSha256;
  std::string projectId;
  std::string projectPath;
  std::string query;
  std::string sourceDomain;
  std::string sourceImageUrl;
  std::string sourcePageUrl;
  std::string visualHash;
};

struct ProjectCoverMetadata {
  std::string assignedAt;
  std::string imageSha256;
  std::string provider;
  std::string query;
  int rerollCount = 0;
  std::string sourceDomain;
  std::string sourceImageUrl;
  std::string sourcePageUrl;
  std::string visualHash;
};

struct DecodedImage {
  int height = 0;
  int width = 0;
  std::vector<unsigned char> bgra;
};

struct PersistedProjectTimeMetrics {
  double activeSeconds = 0.0;
  std::time_t lastSeenEpoch = 0;
  double openSeconds = 0.0;
};

struct PendingProjectTelemetry {
  double activeSeconds = 0.0;
  std::time_t lastSeenEpoch = 0;
  double openSeconds = 0.0;
};

struct PreviewSection {
  double endSeconds = 0.0;
  double startSeconds = 0.0;
};

struct PreviewRenderSettingsSnapshot {
  double addToProject = 0.0;
  double boundsFlag = 0.0;
  double endPos = 0.0;
  double settings = 0.0;
  double startPos = 0.0;
  double tailFlag = 0.0;
  double tailMs = 0.0;
  std::string directory;
  std::string format;
  std::string format2;
  std::string pattern;
};

struct PreviewRenderState {
  bool autorenderEnabled = false;
  bool currentProjectDirty = false;
  bool pendingCurrentProjectScan = false;
  bool renderInProgress = false;
  bool renderPending = false;
  std::string currentProjectId;
  std::string currentProjectPath;
  std::string lastError;
  std::string pendingProjectId;
  std::string pendingProjectPath;
  std::string renderingProjectId;
};

struct TelemetryState {
  bool activeTimerEnabled = true;
  bool initialized = false;
  double lastFlushAt = 0.0;
  double lastInputActivityAt = 0.0;
  double lastSampleAt = 0.0;
  int lastMouseX = std::numeric_limits<int>::min();
  int lastMouseY = std::numeric_limits<int>::min();
  int lastProjectStateChangeCount = std::numeric_limits<int>::min();
  bool openTimerEnabled = true;
  std::string currentProjectId;
  std::string currentProjectPath;
  std::unordered_map<std::string, std::string> knownProjectPaths;
  std::unordered_map<std::string, PendingProjectTelemetry> pendingByProject;
#ifdef _WIN32
  DWORD lastSystemInputTick = 0;
#endif
};

TelemetryState g_telemetry;
PreviewRenderState g_previewRender;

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

std::string ToLower(std::string value)
{
  std::transform(
    value.begin(),
    value.end(),
    value.begin(),
    [](unsigned char ch) { return static_cast<char>(std::tolower(ch)); });
  return value;
}

std::string ToUpper(std::string value)
{
  std::transform(
    value.begin(),
    value.end(),
    value.begin(),
    [](unsigned char ch) { return static_cast<char>(std::toupper(ch)); });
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

std::string NormalizeInputPathForPlatform(std::string path)
{
#ifdef _WIN32
  std::replace(path.begin(), path.end(), '/', '\\');
#else
  std::replace(path.begin(), path.end(), '\\', '/');
#endif
  return path;
}

std::string StripInvisiblePathBytes(const std::string& value)
{
  static const std::string invisibleSequences[] = {
    "\xEF\xBB\xBF", // UTF-8 BOM
    "\xE2\x80\x8B", // zero-width space
    "\xE2\x80\x8C", // zero-width non-joiner
    "\xE2\x80\x8D", // zero-width joiner
    "\xE2\x80\x8E", // left-to-right mark
    "\xE2\x80\x8F", // right-to-left mark
    "\xE2\x80\xAA", // left-to-right embedding
    "\xE2\x80\xAB", // right-to-left embedding
    "\xE2\x80\xAC", // pop directional formatting
    "\xE2\x80\xAD", // left-to-right override
    "\xE2\x80\xAE", // right-to-left override
    "\xE2\x81\xA0", // word joiner
    "\xE2\x81\xA6", // left-to-right isolate
    "\xE2\x81\xA7", // right-to-left isolate
    "\xE2\x81\xA8", // first strong isolate
    "\xE2\x81\xA9", // pop directional isolate
  };

  std::string sanitized;
  sanitized.reserve(value.size());

  for (size_t index = 0; index < value.size();)
  {
    const unsigned char ch = static_cast<unsigned char>(value[index]);
    if (ch < 0x20 || ch == 0x7F)
    {
      index += 1;
      continue;
    }

    bool skippedSequence = false;
    for (const std::string& sequence : invisibleSequences)
    {
      if (value.compare(index, sequence.size(), sequence) == 0)
      {
        index += sequence.size();
        skippedSequence = true;
        break;
      }
    }

    if (skippedSequence)
    {
      continue;
    }

    sanitized.push_back(static_cast<char>(ch));
    index += 1;
  }

  return sanitized;
}

fs::path MakeFsPath(const std::string& utf8Path)
{
  return fs::u8path(NormalizeInputPathForPlatform(utf8Path));
}

std::string PathToUtf8(const fs::path& path)
{
#if defined(__cpp_char8_t)
  const std::u8string utf8Path = path.u8string();
  return std::string(utf8Path.begin(), utf8Path.end());
#else
  return path.u8string();
#endif
}

uint64_t HashString(std::string_view value)
{
  uint64_t hash = 1469598103934665603ull;

  for (unsigned char ch : value)
  {
    hash ^= ch;
    hash *= 1099511628211ull;
  }

  return hash;
}

std::string Hex64(uint64_t value)
{
  char buffer[17];
  snprintf(buffer, sizeof(buffer), "%016llx", static_cast<unsigned long long>(value));
  return buffer;
}

bool StartsWith(const std::string& value, const std::string& prefix)
{
  return value.size() >= prefix.size() && value.compare(0, prefix.size(), prefix) == 0;
}

bool EndsWith(const std::string& value, const std::string& suffix)
{
  return value.size() >= suffix.size() &&
    value.compare(value.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string NormalizePathForId(const std::string& rawPath)
{
  if (rawPath.empty())
  {
    return {};
  }

  std::string normalized = rawPath;
  std::replace(normalized.begin(), normalized.end(), '/', '\\');
  normalized = ToLower(normalized);
  return normalized;
}

std::string NormalizeProjectRootInput(std::string path)
{
  path = Trim(StripInvisiblePathBytes(path));

  if (path.size() >= 2 && path.front() == '"' && path.back() == '"')
  {
    path = Trim(StripInvisiblePathBytes(path.substr(1, path.size() - 2)));
  }

#ifdef _WIN32
  std::replace(path.begin(), path.end(), '"', '\\');
#endif

  path = NormalizeInputPathForPlatform(path);

#ifdef _WIN32
  while (path.size() > 3 && !path.empty() && (path.back() == '\\' || path.back() == '/'))
  {
    path.pop_back();
  }
#else
  while (path.size() > 1 && !path.empty() && path.back() == '/')
  {
    path.pop_back();
  }
#endif

  return path;
}

#ifdef _WIN32
fs::path ExpandWindowsPath(const fs::path& inputPath)
{
  const std::wstring rawPath = inputPath.native();
  if (rawPath.empty())
  {
    return inputPath;
  }

  DWORD bufferSize = GetFullPathNameW(rawPath.c_str(), 0, nullptr, nullptr);
  if (bufferSize == 0)
  {
    return inputPath;
  }

  std::wstring expandedPath(bufferSize, L'\0');
  const DWORD written = GetFullPathNameW(
    rawPath.c_str(),
    bufferSize,
    expandedPath.data(),
    nullptr);
  if (written == 0 || written >= bufferSize)
  {
    return inputPath;
  }

  expandedPath.resize(written);
  return fs::path(expandedPath);
}
#endif

bool DirectoryExists(const fs::path& path)
{
  std::error_code error;
  return fs::exists(path, error) && fs::is_directory(path, error);
}

std::string BuildLooseDirectoryKey(std::string value)
{
  value = ToLower(Trim(value));

  auto isIgnorable = [](unsigned char ch) {
    return !std::isalnum(ch);
  };

  size_t start = 0;
  size_t end = value.size();

  while (start < end && isIgnorable(static_cast<unsigned char>(value[start])))
  {
    start += 1;
  }

  while (end > start && isIgnorable(static_cast<unsigned char>(value[end - 1])))
  {
    end -= 1;
  }

  return value.substr(start, end - start);
}

fs::path ResolveProjectRootPath(const fs::path& inputPath)
{
#ifdef _WIN32
  const fs::path expandedInputPath = ExpandWindowsPath(inputPath);
#else
  const fs::path expandedInputPath = inputPath;
#endif

  if (DirectoryExists(expandedInputPath))
  {
    return expandedInputPath;
  }

  const fs::path parentPath = expandedInputPath.parent_path();
  if (parentPath.empty() || !DirectoryExists(parentPath))
  {
    return expandedInputPath;
  }

  const std::string wantedLeaf = PathToUtf8(expandedInputPath.filename());
  const std::string wantedLooseKey = BuildLooseDirectoryKey(wantedLeaf);
  if (wantedLooseKey.empty())
  {
    return expandedInputPath;
  }

  std::vector<fs::path> looseMatches;
  std::error_code error;
  fs::directory_iterator iterator(
    parentPath,
    fs::directory_options::skip_permission_denied,
    error);

  for (const auto& entry : iterator)
  {
    error.clear();
    if (!entry.is_directory(error))
    {
      continue;
    }

    const std::string candidateLeaf = PathToUtf8(entry.path().filename());
    if (BuildLooseDirectoryKey(candidateLeaf) == wantedLooseKey)
    {
      looseMatches.push_back(entry.path());
    }
  }

  if (looseMatches.size() == 1)
  {
#ifdef _WIN32
    return ExpandWindowsPath(looseMatches.front());
#else
    return looseMatches.front();
#endif
  }

  return expandedInputPath;
}

std::string MakeProjectId(const std::string& projectPath)
{
  return std::string("project-") + Hex64(HashString(NormalizePathForId(projectPath)));
}

std::string MakeVersionId(const std::string& versionPath)
{
  return std::string("version-") + Hex64(HashString(NormalizePathForId(versionPath)));
}

double ReadPreciseNow()
{
  if (time_precise)
  {
    return time_precise();
  }

#ifdef _WIN32
  return static_cast<double>(GetTickCount64()) / 1000.0;
#else
  return static_cast<double>(time(nullptr));
#endif
}

std::string FormatIsoTime(std::time_t timestamp)
{
  std::tm timeValue = {};

#ifdef _WIN32
  gmtime_s(&timeValue, &timestamp);
#else
  gmtime_r(&timestamp, &timeValue);
#endif

  char buffer[32];
  strftime(buffer, sizeof(buffer), "%Y-%m-%dT%H:%M:%SZ", &timeValue);
  return buffer;
}

std::string FormatIsoNow()
{
  return FormatIsoTime(time(nullptr));
}

const char* GetProjectTimerExtSection(ReaGitProjectTimerKind kind)
{
  return kind == ReaGitProjectTimerKind::Active
    ? kProjectActiveTimeExtSection
    : kProjectOpenTimeExtSection;
}

const char* GetProjectTimerEnabledExtKey(ReaGitProjectTimerKind kind)
{
  return kind == ReaGitProjectTimerKind::Active
    ? kProjectActiveTimerEnabledExtKey
    : kProjectOpenTimerEnabledExtKey;
}

bool ParseExtStateBool(const char* rawValue, bool fallback)
{
  if (!rawValue || !rawValue[0])
  {
    return fallback;
  }

  const std::string loweredValue = ToLower(Trim(rawValue));
  if (loweredValue == "1" || loweredValue == "true" || loweredValue == "on" || loweredValue == "yes")
  {
    return true;
  }

  if (loweredValue == "0" || loweredValue == "false" || loweredValue == "off" || loweredValue == "no")
  {
    return false;
  }

  return fallback;
}

bool ReadPersistedTimerEnabledState(ReaGitProjectTimerKind kind, bool fallback = true)
{
  if (!GetExtState)
  {
    return fallback;
  }

  return ParseExtStateBool(
    GetExtState(kProjectTimerSettingsExtSection, GetProjectTimerEnabledExtKey(kind)),
    fallback);
}

bool WritePersistedTimerEnabledState(ReaGitProjectTimerKind kind, bool enabled, std::string& errorMessage)
{
  if (!SetExtState)
  {
    errorMessage = "Project-time settings storage API is unavailable.";
    return false;
  }

  SetExtState(
    kProjectTimerSettingsExtSection,
    GetProjectTimerEnabledExtKey(kind),
    enabled ? "1" : "0",
    true);
  return true;
}

bool ReadPersistedPreviewToggleEnabledState(ReaGitPreviewCacheToggleKind kind, bool fallback = false)
{
  if (!GetExtState)
  {
    return fallback;
  }

  switch (kind)
  {
    case ReaGitPreviewCacheToggleKind::Autorender:
      return ParseExtStateBool(
        GetExtState(kPreviewCacheExtSection, kPreviewAutorenderEnabledExtKey),
        fallback);
  }

  return fallback;
}

bool WritePersistedPreviewToggleEnabledState(
  ReaGitPreviewCacheToggleKind kind,
  bool enabled,
  std::string& errorMessage)
{
  if (!SetExtState)
  {
    errorMessage = "Preview-cache settings storage API is unavailable.";
    return false;
  }

  switch (kind)
  {
    case ReaGitPreviewCacheToggleKind::Autorender:
      SetExtState(
        kPreviewCacheExtSection,
        kPreviewAutorenderEnabledExtKey,
        enabled ? "1" : "0",
        true);
      return true;
  }

  errorMessage = "Unknown preview-cache toggle.";
  return false;
}

fs::path GetReaGitResourceDirectoryFs()
{
  const char* resourcePath = GetResourcePath ? GetResourcePath() : nullptr;

  if (!resourcePath || !resourcePath[0])
  {
    return {};
  }

  return MakeFsPath(resourcePath) / kProjectTimeExportDirectory;
}

fs::path GetProjectTimeExportFilePathFs()
{
  const fs::path resourceDirectory = GetReaGitResourceDirectoryFs();
  return resourceDirectory.empty() ? fs::path() : (resourceDirectory / kProjectTimeExportFileName);
}

fs::path GetPreviewCacheDirectoryFs()
{
  const fs::path resourceDirectory = GetReaGitResourceDirectoryFs();
  return resourceDirectory.empty() ? fs::path() : (resourceDirectory / kPreviewCacheDirectory);
}

fs::path GetPreviewCacheFilePathFs(const std::string& projectId)
{
  if (projectId.empty())
  {
    return {};
  }

  const fs::path cacheDirectory = GetPreviewCacheDirectoryFs();
  if (cacheDirectory.empty())
  {
    return {};
  }

  return cacheDirectory / (projectId + kPreviewCacheFileExtension);
}

fs::path GetProjectMediaDirectoryFs(const std::string& projectPath)
{
  if (projectPath.empty())
  {
    return {};
  }

  const fs::path path = MakeFsPath(projectPath);
  const fs::path parentPath = path.parent_path();
  return parentPath.empty() ? fs::path() : (parentPath / kProjectMediaDirectory);
}

fs::path GetProjectCoverFilePathFs(const std::string& projectPath)
{
  const fs::path mediaDirectory = GetProjectMediaDirectoryFs(projectPath);
  return mediaDirectory.empty() ? fs::path() : (mediaDirectory / kProjectCoverFileName);
}

fs::path GetProjectCoverMetadataPathFs(const std::string& projectPath)
{
  const fs::path mediaDirectory = GetProjectMediaDirectoryFs(projectPath);
  return mediaDirectory.empty() ? fs::path() : (mediaDirectory / kProjectCoverMetadataFileName);
}

fs::path GetProjectCoverRegistryFilePathFs()
{
  const fs::path resourceDirectory = GetReaGitResourceDirectoryFs();
  return resourceDirectory.empty() ? fs::path() : (resourceDirectory / kProjectCoverRegistryFileName);
}

void ResetTelemetryActivityState()
{
  g_telemetry.currentProjectId.clear();
  g_telemetry.currentProjectPath.clear();
  g_telemetry.lastInputActivityAt = 0.0;
  g_telemetry.lastMouseX = std::numeric_limits<int>::min();
  g_telemetry.lastMouseY = std::numeric_limits<int>::min();
  g_telemetry.lastProjectStateChangeCount = std::numeric_limits<int>::min();
#ifdef _WIN32
  g_telemetry.lastSystemInputTick = 0;
#endif
}

bool IsReaperForegroundWindow()
{
#ifdef _WIN32
  if (!g_hwndParent)
  {
    return false;
  }

  HWND foregroundWindow = GetForegroundWindow();
  if (!foregroundWindow)
  {
    return false;
  }

  const HWND reaperRoot = GetAncestor(g_hwndParent, GA_ROOT);
  const HWND foregroundRoot = GetAncestor(foregroundWindow, GA_ROOT);
  return reaperRoot != nullptr && reaperRoot == foregroundRoot;
#else
  return true;
#endif
}

bool IsProjectPlaybackActive()
{
  if (GetPlayStateEx)
  {
    const int playState = GetPlayStateEx(nullptr);
    return (playState & 1) != 0 || (playState & 4) != 0;
  }

  if (GetPlayState)
  {
    const int playState = GetPlayState();
    return (playState & 1) != 0 || (playState & 4) != 0;
  }

  return false;
}

void NoteRecentInputActivity(double now)
{
  g_telemetry.lastInputActivityAt = now;
}

bool DetectRecentProjectInput(double now)
{
  bool activityDetected = false;

  if (GetProjectStateChangeCount)
  {
    const int projectStateChangeCount = GetProjectStateChangeCount(nullptr);
    if (g_telemetry.lastProjectStateChangeCount == std::numeric_limits<int>::min())
    {
      g_telemetry.lastProjectStateChangeCount = projectStateChangeCount;
    }
    else if (projectStateChangeCount != g_telemetry.lastProjectStateChangeCount)
    {
      g_telemetry.lastProjectStateChangeCount = projectStateChangeCount;
      activityDetected = true;
    }
  }

  if (GetMousePosition && IsReaperForegroundWindow())
  {
    int mouseX = 0;
    int mouseY = 0;
    GetMousePosition(&mouseX, &mouseY);

    if (g_telemetry.lastMouseX == std::numeric_limits<int>::min())
    {
      g_telemetry.lastMouseX = mouseX;
      g_telemetry.lastMouseY = mouseY;
    }
    else if (mouseX != g_telemetry.lastMouseX || mouseY != g_telemetry.lastMouseY)
    {
      g_telemetry.lastMouseX = mouseX;
      g_telemetry.lastMouseY = mouseY;
      activityDetected = true;
    }
  }

#ifdef _WIN32
  if (IsReaperForegroundWindow())
  {
    LASTINPUTINFO lastInputInfo = { sizeof(lastInputInfo) };
    if (GetLastInputInfo(&lastInputInfo))
    {
      if (g_telemetry.lastSystemInputTick == 0)
      {
        g_telemetry.lastSystemInputTick = lastInputInfo.dwTime;
      }
      else if (lastInputInfo.dwTime != g_telemetry.lastSystemInputTick)
      {
        g_telemetry.lastSystemInputTick = lastInputInfo.dwTime;
        activityDetected = true;
      }
    }
  }
#endif

  if (activityDetected)
  {
    NoteRecentInputActivity(now);
  }

  return activityDetected;
}

bool IsActiveWorkWindowOpen(double now)
{
  return (now - g_telemetry.lastInputActivityAt) <= kActiveInputGraceSeconds;
}

PersistedProjectTimeMetrics ReadPersistedProjectTimeMetrics(const std::string& projectId)
{
  PersistedProjectTimeMetrics metrics;

  if (!GetExtState)
  {
    return metrics;
  }

  const char* persistedOpenSeconds = GetExtState(kProjectOpenTimeExtSection, projectId.c_str());
  if (persistedOpenSeconds && persistedOpenSeconds[0])
  {
    metrics.openSeconds = std::strtod(persistedOpenSeconds, nullptr);
  }

  const char* persistedActiveSeconds = GetExtState(kProjectActiveTimeExtSection, projectId.c_str());
  if (persistedActiveSeconds && persistedActiveSeconds[0])
  {
    metrics.activeSeconds = std::strtod(persistedActiveSeconds, nullptr);
  }

  const char* persistedLastSeen = GetExtState(kProjectLastSeenExtSection, projectId.c_str());
  if (persistedLastSeen && persistedLastSeen[0])
  {
    metrics.lastSeenEpoch = static_cast<std::time_t>(std::strtoll(persistedLastSeen, nullptr, 10));
  }

  return metrics;
}

PersistedProjectTimeMetrics BuildEffectiveProjectTimeMetrics(
  const std::string& projectId,
  const std::unordered_map<std::string, PendingProjectTelemetry>* pendingByProject = nullptr)
{
  PersistedProjectTimeMetrics metrics = ReadPersistedProjectTimeMetrics(projectId);

  if (pendingByProject)
  {
    const auto pendingIterator = pendingByProject->find(projectId);
    if (pendingIterator != pendingByProject->end())
    {
      metrics.openSeconds += pendingIterator->second.openSeconds;
      metrics.activeSeconds += pendingIterator->second.activeSeconds;
      if (pendingIterator->second.lastSeenEpoch > 0)
      {
        metrics.lastSeenEpoch = std::max(metrics.lastSeenEpoch, pendingIterator->second.lastSeenEpoch);
      }
    }
  }
  else
  {
    const auto pendingIterator = g_telemetry.pendingByProject.find(projectId);
    if (pendingIterator != g_telemetry.pendingByProject.end())
    {
      metrics.openSeconds += pendingIterator->second.openSeconds;
      metrics.activeSeconds += pendingIterator->second.activeSeconds;
      if (pendingIterator->second.lastSeenEpoch > 0)
      {
        metrics.lastSeenEpoch = std::max(metrics.lastSeenEpoch, pendingIterator->second.lastSeenEpoch);
      }
    }
  }

  return metrics;
}

void WriteProjectTimeExportFile()
{
  const fs::path exportPath = GetProjectTimeExportFilePathFs();
  if (exportPath.empty())
  {
    return;
  }

  std::error_code error;
  fs::create_directories(exportPath.parent_path(), error);
  if (error)
  {
    return;
  }

  std::vector<std::pair<std::string, std::string>> projects;
  projects.reserve(g_telemetry.knownProjectPaths.size());
  for (const auto& [projectId, projectPath] : g_telemetry.knownProjectPaths)
  {
    if (!projectId.empty() && !projectPath.empty())
    {
      projects.emplace_back(projectId, projectPath);
    }
  }

  std::sort(
    projects.begin(),
    projects.end(),
    [](const auto& left, const auto& right) {
      return left.second < right.second;
    });

  std::string projectsJson = "[";
  for (size_t index = 0; index < projects.size(); ++index)
  {
    if (index > 0)
    {
      projectsJson += ",";
    }

    const PersistedProjectTimeMetrics metrics = BuildEffectiveProjectTimeMetrics(projects[index].first);
    char openBuffer[32];
    char activeBuffer[32];
    snprintf(openBuffer, sizeof(openBuffer), "%.3f", metrics.openSeconds);
    snprintf(activeBuffer, sizeof(activeBuffer), "%.3f", metrics.activeSeconds);

    projectsJson +=
      std::string("{\"projectId\":") + JsonString(projects[index].first) +
      ",\"path\":" + JsonString(projects[index].second) +
      ",\"openSeconds\":" + openBuffer +
      ",\"activeSeconds\":" + activeBuffer +
      ",\"lastSeenAt\":" + JsonString(metrics.lastSeenEpoch > 0 ? FormatIsoTime(metrics.lastSeenEpoch) : std::string()) +
      "}";
  }
  projectsJson += "]";

  std::ofstream stream(exportPath, std::ios::binary | std::ios::trunc);
  if (!stream)
  {
    return;
  }

  stream <<
    std::string("{\"exportedAt\":") + JsonString(FormatIsoNow()) +
    ",\"openTimerEnabled\":" + (g_telemetry.openTimerEnabled ? "true" : "false") +
    ",\"activeTimerEnabled\":" + (g_telemetry.activeTimerEnabled ? "true" : "false") +
    ",\"projects\":" + projectsJson +
    "}";
}

std::string FileTimeToIso(const fs::file_time_type& fileTime)
{
  const auto systemTime = std::chrono::time_point_cast<std::chrono::system_clock::duration>(
    fileTime - fs::file_time_type::clock::now() + std::chrono::system_clock::now());

  return FormatIsoTime(std::chrono::system_clock::to_time_t(systemTime));
}

bool ReadFileText(const fs::path& path, std::string& contents)
{
  std::ifstream stream(path, std::ios::binary);

  if (!stream)
  {
    return false;
  }

  contents.assign(
    std::istreambuf_iterator<char>(stream),
    std::istreambuf_iterator<char>());
  return true;
}

bool ReadFileBinary(const fs::path& path, std::vector<unsigned char>& bytes)
{
  std::ifstream stream(path, std::ios::binary);

  if (!stream)
  {
    return false;
  }

  bytes.assign(
    std::istreambuf_iterator<char>(stream),
    std::istreambuf_iterator<char>());
  return true;
}

bool WriteFileBinary(const fs::path& path, const std::vector<unsigned char>& bytes)
{
  std::error_code error;
  fs::create_directories(path.parent_path(), error);
  if (error)
  {
    return false;
  }

  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  if (!stream)
  {
    return false;
  }

  if (!bytes.empty())
  {
    stream.write(reinterpret_cast<const char*>(bytes.data()), static_cast<std::streamsize>(bytes.size()));
  }

  return static_cast<bool>(stream);
}

bool WriteFileText(const fs::path& path, const std::string& contents)
{
  std::error_code error;
  fs::create_directories(path.parent_path(), error);
  if (error)
  {
    return false;
  }

  std::ofstream stream(path, std::ios::binary | std::ios::trunc);
  if (!stream)
  {
    return false;
  }

  stream.write(contents.data(), static_cast<std::streamsize>(contents.size()));
  return static_cast<bool>(stream);
}

std::string GetJsonObjectString(wdl_json_element* element, const char* name)
{
  if (!element || !element->is_object() || !name || !name[0])
  {
    return {};
  }

  wdl_json_element* item = element->get_item_by_name(name);
  if (!item)
  {
    return {};
  }

  const char* value = item->get_string_value(true);
  return value ? value : std::string();
}

int GetJsonObjectInt(wdl_json_element* element, const char* name, int fallback = 0)
{
  const std::string value = GetJsonObjectString(element, name);
  if (value.empty())
  {
    return fallback;
  }

  char* end = nullptr;
  const long parsed = std::strtol(value.c_str(), &end, 10);
  return end == value.c_str() ? fallback : static_cast<int>(parsed);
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
  const int decodedLength = wdl_base64decode(encoded.c_str(), bytes.data(), static_cast<int>(bytes.size()));
  if (decodedLength < 0)
  {
    bytes.clear();
    return false;
  }

  bytes.resize(static_cast<size_t>(decodedLength));
  return true;
}

std::string BuildDataUrl(const char* mimeType, const std::vector<unsigned char>& bytes)
{
  if (!mimeType || !mimeType[0] || bytes.empty())
  {
    return {};
  }

  return std::string("data:") + mimeType + ";base64," + Base64Encode(bytes);
}

bool ParseDataUrl(
  const std::string& dataUrl,
  std::string& mimeType,
  std::vector<unsigned char>& bytes)
{
  mimeType.clear();
  bytes.clear();

  if (!StartsWith(dataUrl, "data:"))
  {
    return false;
  }

  const size_t base64Marker = dataUrl.find(";base64,");
  if (base64Marker == std::string::npos || base64Marker <= 5)
  {
    return false;
  }

  mimeType = dataUrl.substr(5, base64Marker - 5);
  return DecodeBase64(dataUrl.substr(base64Marker + 8), bytes);
}

bool ReadProjectCoverFileDataUrl(const std::string& projectPath, std::string& coverDataUrl)
{
  coverDataUrl.clear();

  const fs::path coverPath = GetProjectCoverFilePathFs(projectPath);
  if (coverPath.empty())
  {
    return false;
  }

  std::error_code fileError;
  const uintmax_t fileSize = fs::file_size(coverPath, fileError);
  if (fileError || fileSize == 0 || fileSize > kProjectCoverMaxPersistedBytes)
  {
    return false;
  }

  std::vector<unsigned char> bytes;
  if (!ReadFileBinary(coverPath, bytes) || bytes.empty())
  {
    return false;
  }

  coverDataUrl = BuildDataUrl("image/png", bytes);
  return !coverDataUrl.empty();
}

std::string ReadLegacyProjectCoverDataUrl(const std::string& projectId)
{
  if (projectId.empty() || !GetExtState)
  {
    return {};
  }

  const char* coverDataUrl = GetExtState(kProjectCoversExtSection, projectId.c_str());
  if (!coverDataUrl || !coverDataUrl[0])
  {
    return {};
  }

  const std::string value = Trim(coverDataUrl);
  return StartsWith(value, "data:image/") ? value : std::string();
}

void ClearLegacyProjectCoverDataUrl(const std::string& projectId)
{
  if (projectId.empty())
  {
    return;
  }

  if (DeleteExtState)
  {
    DeleteExtState(kProjectCoversExtSection, projectId.c_str(), true);
    return;
  }

  if (SetExtState)
  {
    SetExtState(kProjectCoversExtSection, projectId.c_str(), "", true);
  }
}

std::string GetKnownProjectPath(const std::string& projectId)
{
  const auto iterator = g_telemetry.knownProjectPaths.find(projectId);
  return iterator == g_telemetry.knownProjectPaths.end() ? std::string() : iterator->second;
}

std::string ExtractUrlDomain(const std::string& url)
{
  if (url.empty())
  {
    return {};
  }

  const size_t schemeSeparator = url.find("://");
  size_t hostStart = schemeSeparator == std::string::npos ? 0 : schemeSeparator + 3;
  size_t hostEnd = url.find_first_of("/?#", hostStart);
  std::string host = url.substr(hostStart, hostEnd == std::string::npos ? std::string::npos : hostEnd - hostStart);
  const size_t atPos = host.rfind('@');
  if (atPos != std::string::npos)
  {
    host = host.substr(atPos + 1);
  }

  const size_t colonPos = host.find(':');
  if (colonPos != std::string::npos)
  {
    host = host.substr(0, colonPos);
  }

  return ToLower(host);
}

bool IsDigitsOnly(const std::string& value)
{
  return !value.empty() &&
    std::all_of(
      value.begin(),
      value.end(),
      [](unsigned char ch) {
        return std::isdigit(ch) != 0;
      });
}

bool IsPrivateOrLoopbackIpv4Host(const std::string& host)
{
  std::array<int, 4> octets = { 0, 0, 0, 0 };
  size_t start = 0;

  for (size_t index = 0; index < octets.size(); ++index)
  {
    const size_t end = host.find('.', start);
    const std::string token = host.substr(start, end == std::string::npos ? std::string::npos : end - start);
    if (!IsDigitsOnly(token))
    {
      return false;
    }

    const int octet = std::atoi(token.c_str());
    if (octet < 0 || octet > 255)
    {
      return false;
    }

    octets[index] = octet;
    if (index + 1 < octets.size())
    {
      if (end == std::string::npos)
      {
        return false;
      }
      start = end + 1;
    }
    else if (end != std::string::npos)
    {
      return false;
    }
  }

  return
    octets[0] == 10 ||
    octets[0] == 127 ||
    (octets[0] == 169 && octets[1] == 254) ||
    (octets[0] == 172 && octets[1] >= 16 && octets[1] <= 31) ||
    (octets[0] == 192 && octets[1] == 168);
}

bool IsPrivateOrLoopbackIpv6Host(std::string host)
{
  if (!host.empty() && host.front() == '[' && host.back() == ']')
  {
    host = host.substr(1, host.size() - 2);
  }

  host = ToLower(host);
  if (host.empty())
  {
    return false;
  }

  return
    host == "::1" ||
    host == "0:0:0:0:0:0:0:1" ||
    StartsWith(host, "fc") ||
    StartsWith(host, "fd") ||
    StartsWith(host, "fe80:");
}

bool IsSafePublicHttpUrl(const std::string& url)
{
  const std::string normalizedUrl = ToLower(Trim(url));
  if (!(StartsWith(normalizedUrl, "http://") || StartsWith(normalizedUrl, "https://")))
  {
    return false;
  }

  const std::string host = ExtractUrlDomain(normalizedUrl);
  if (host.empty())
  {
    return false;
  }

  if (host == "localhost" || EndsWith(host, ".localhost") || EndsWith(host, ".local"))
  {
    return false;
  }

  if (IsPrivateOrLoopbackIpv4Host(host) || IsPrivateOrLoopbackIpv6Host(host))
  {
    return false;
  }

  return true;
}

uint64_t HexToUint64(const std::string& value)
{
  if (value.empty())
  {
    return 0;
  }

  char* end = nullptr;
  const unsigned long long parsed = std::strtoull(value.c_str(), &end, 16);
  return end == value.c_str() ? 0 : static_cast<uint64_t>(parsed);
}

int ComputeVisualHashDistance(const std::string& left, const std::string& right)
{
  return static_cast<int>(std::popcount(HexToUint64(left) ^ HexToUint64(right)));
}

std::string Sha256Hex(const void* data, size_t length)
{
#ifdef _WIN32
  if (!data || length == 0)
  {
    return {};
  }

  HCRYPTPROV provider = 0;
  HCRYPTHASH hash = 0;

  if (!CryptAcquireContext(&provider, nullptr, nullptr, PROV_RSA_AES, CRYPT_VERIFYCONTEXT))
  {
    return {};
  }

  if (!CryptCreateHash(provider, CALG_SHA_256, 0, 0, &hash))
  {
    CryptReleaseContext(provider, 0);
    return {};
  }

  if (!CryptHashData(
        hash,
        reinterpret_cast<const BYTE*>(data),
        static_cast<DWORD>(length),
        0))
  {
    CryptDestroyHash(hash);
    CryptReleaseContext(provider, 0);
    return {};
  }

  DWORD digestLength = 0;
  DWORD digestLengthSize = sizeof(digestLength);
  if (!CryptGetHashParam(hash, HP_HASHSIZE, reinterpret_cast<BYTE*>(&digestLength), &digestLengthSize, 0) ||
      digestLength == 0)
  {
    CryptDestroyHash(hash);
    CryptReleaseContext(provider, 0);
    return {};
  }

  std::vector<unsigned char> digest(digestLength);
  if (!CryptGetHashParam(hash, HP_HASHVAL, digest.data(), &digestLength, 0))
  {
    CryptDestroyHash(hash);
    CryptReleaseContext(provider, 0);
    return {};
  }

  CryptDestroyHash(hash);
  CryptReleaseContext(provider, 0);

  std::string hex;
  hex.reserve(digest.size() * 2);
  for (unsigned char byte : digest)
  {
    char buffer[3];
    snprintf(buffer, sizeof(buffer), "%02x", byte);
    hex += buffer;
  }
  return hex;
#else
  (void)data;
  (void)length;
  return {};
#endif
}

std::string Sha256Hex(const std::vector<unsigned char>& bytes)
{
  return Sha256Hex(bytes.data(), bytes.size());
}

ProjectCoverMetadata ReadProjectCoverMetadata(const std::string& projectPath)
{
  ProjectCoverMetadata metadata;
  const fs::path metadataPath = GetProjectCoverMetadataPathFs(projectPath);
  if (metadataPath.empty())
  {
    return metadata;
  }

  std::string contents;
  if (!ReadFileText(metadataPath, contents) || contents.empty())
  {
    return metadata;
  }

  wdl_json_parser parser;
  wdl_json_element* root = parser.parse(contents.c_str(), static_cast<int>(contents.size()));
  if (!root)
  {
    return metadata;
  }

  metadata.assignedAt = GetJsonObjectString(root, "assignedAt");
  metadata.imageSha256 = GetJsonObjectString(root, "imageSha256");
  metadata.provider = GetJsonObjectString(root, "provider");
  metadata.query = GetJsonObjectString(root, "query");
  metadata.rerollCount = GetJsonObjectInt(root, "rerollCount", 0);
  metadata.sourceDomain = GetJsonObjectString(root, "sourceDomain");
  metadata.sourceImageUrl = GetJsonObjectString(root, "sourceImageUrl");
  metadata.sourcePageUrl = GetJsonObjectString(root, "sourcePageUrl");
  metadata.visualHash = GetJsonObjectString(root, "visualHash");
  delete root;
  return metadata;
}

bool WriteProjectCoverMetadata(const std::string& projectPath, const ProjectCoverMetadata& metadata)
{
  const fs::path metadataPath = GetProjectCoverMetadataPathFs(projectPath);
  if (metadataPath.empty())
  {
    return false;
  }

  return WriteFileText(
    metadataPath,
    std::string("{\"assignedAt\":") + JsonString(metadata.assignedAt) +
      ",\"imageSha256\":" + JsonString(metadata.imageSha256) +
      ",\"provider\":" + JsonString(metadata.provider) +
      ",\"query\":" + JsonString(metadata.query) +
      ",\"rerollCount\":" + std::to_string(metadata.rerollCount) +
      ",\"sourceDomain\":" + JsonString(metadata.sourceDomain) +
      ",\"sourceImageUrl\":" + JsonString(metadata.sourceImageUrl) +
      ",\"sourcePageUrl\":" + JsonString(metadata.sourcePageUrl) +
      ",\"visualHash\":" + JsonString(metadata.visualHash) +
      "}");
}

std::vector<CoverRegistryEntry> ReadProjectCoverRegistry()
{
  std::vector<CoverRegistryEntry> entries;
  const fs::path registryPath = GetProjectCoverRegistryFilePathFs();
  if (registryPath.empty())
  {
    return entries;
  }

  std::string contents;
  if (!ReadFileText(registryPath, contents) || contents.empty())
  {
    return entries;
  }

  wdl_json_parser parser;
  wdl_json_element* root = parser.parse(contents.c_str(), static_cast<int>(contents.size()));
  if (!root)
  {
    return entries;
  }

  wdl_json_element* items = root->get_item_by_name("items");
  if (items && items->is_array())
  {
    for (int index = 0;; ++index)
    {
      wdl_json_element* item = items->enum_item(index);
      if (!item)
      {
        break;
      }

      CoverRegistryEntry entry;
      entry.assignedAt = GetJsonObjectString(item, "assignedAt");
      entry.imageSha256 = GetJsonObjectString(item, "imageSha256");
      entry.projectId = GetJsonObjectString(item, "projectId");
      entry.projectPath = GetJsonObjectString(item, "projectPath");
      entry.query = GetJsonObjectString(item, "query");
      entry.sourceDomain = GetJsonObjectString(item, "sourceDomain");
      entry.sourceImageUrl = GetJsonObjectString(item, "sourceImageUrl");
      entry.sourcePageUrl = GetJsonObjectString(item, "sourcePageUrl");
      entry.visualHash = GetJsonObjectString(item, "visualHash");
      if (!entry.projectId.empty())
      {
        entries.push_back(entry);
      }
    }
  }

  delete root;
  return entries;
}

bool WriteProjectCoverRegistry(std::vector<CoverRegistryEntry> entries)
{
  const fs::path registryPath = GetProjectCoverRegistryFilePathFs();
  if (registryPath.empty())
  {
    return false;
  }

  entries.erase(
    std::remove_if(
      entries.begin(),
      entries.end(),
      [](const CoverRegistryEntry& entry) {
        return entry.projectId.empty() || entry.projectPath.empty() ||
          (entry.imageSha256.empty() && entry.visualHash.empty());
      }),
    entries.end());

  std::sort(
    entries.begin(),
    entries.end(),
    [](const CoverRegistryEntry& left, const CoverRegistryEntry& right) {
      if (left.projectPath != right.projectPath)
      {
        return left.projectPath < right.projectPath;
      }
      return left.assignedAt < right.assignedAt;
    });

  std::string itemsJson = "[";
  for (size_t index = 0; index < entries.size(); ++index)
  {
    if (index > 0)
    {
      itemsJson += ",";
    }

    const CoverRegistryEntry& entry = entries[index];
    itemsJson +=
      std::string("{\"assignedAt\":") + JsonString(entry.assignedAt) +
      ",\"imageSha256\":" + JsonString(entry.imageSha256) +
      ",\"projectId\":" + JsonString(entry.projectId) +
      ",\"projectPath\":" + JsonString(entry.projectPath) +
      ",\"query\":" + JsonString(entry.query) +
      ",\"sourceDomain\":" + JsonString(entry.sourceDomain) +
      ",\"sourceImageUrl\":" + JsonString(entry.sourceImageUrl) +
      ",\"sourcePageUrl\":" + JsonString(entry.sourcePageUrl) +
      ",\"visualHash\":" + JsonString(entry.visualHash) +
      "}";
  }
  itemsJson += "]";

  return WriteFileText(
    registryPath,
    std::string("{\"updatedAt\":") + JsonString(FormatIsoNow()) +
      ",\"items\":" + itemsJson +
      "}");
}

void RemoveCoverRegistryEntriesForProject(std::vector<CoverRegistryEntry>& entries, const std::string& projectId)
{
  entries.erase(
    std::remove_if(
      entries.begin(),
      entries.end(),
      [&](const CoverRegistryEntry& entry) {
        return entry.projectId == projectId;
      }),
    entries.end());
}

std::string NormalizeProjectCoverQuery(const std::string& rawQuery)
{
  static const std::unordered_set<std::string> stopTokens = {
    "128", "140", "2024", "2025", "2026", "alt", "backup", "bounce", "edit", "final",
    "fix", "instrumental", "key", "main", "master", "mix", "mixed", "print", "project",
    "rpp", "session", "song", "stem", "stems", "temp", "track", "v1", "v2", "v3", "v4",
    "ver", "version", "vox", "wav", "wip",
  };

  std::vector<std::string> tokens;
  std::string current;

  auto flushCurrent = [&]() {
    if (!current.empty())
    {
      tokens.push_back(current);
      current.clear();
    }
  };

  for (unsigned char ch : rawQuery)
  {
    if (std::isalnum(ch) || ch == '#' || ch == '+')
    {
      current.push_back(static_cast<char>(std::tolower(ch)));
    }
    else
    {
      flushCurrent();
    }
  }
  flushCurrent();

  std::vector<std::string> keptTokens;
  keptTokens.reserve(tokens.size());
  for (const std::string& token : tokens)
  {
    if (token.size() <= 1)
    {
      continue;
    }

    if (stopTokens.count(token) > 0)
    {
      continue;
    }

    if (token.size() <= 3 &&
        (token == "c" || token == "cm" || token == "dm" || token == "em" ||
         token == "fm" || token == "gm" || token == "am" || token == "bm"))
    {
      continue;
    }

    const bool allDigits = std::all_of(
      token.begin(),
      token.end(),
      [](unsigned char ch) { return std::isdigit(ch); });
    if (allDigits)
    {
      continue;
    }

    keptTokens.push_back(token);
  }

  if (keptTokens.empty())
  {
    return Trim(rawQuery);
  }

  std::string normalizedQuery;
  for (size_t index = 0; index < keptTokens.size(); ++index)
  {
    if (index > 0)
    {
      normalizedQuery += " ";
    }
    normalizedQuery += keptTokens[index];
  }

  return normalizedQuery;
}

void ShuffleCoverCandidates(std::vector<CoverSearchCandidate>& candidates, uint64_t seed)
{
  std::mt19937_64 random(seed);
  std::shuffle(candidates.begin(), candidates.end(), random);
}

#ifdef _WIN32
template <typename T>
struct ComReleaseDeleter {
  void operator()(T* value) const
  {
    if (value)
    {
      value->Release();
    }
  }
};

template <typename T>
using UniqueComPtr = std::unique_ptr<T, ComReleaseDeleter<T>>;

struct ScopedComApartment {
  HRESULT result = E_FAIL;

  ScopedComApartment()
  {
    result = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  }

  ~ScopedComApartment()
  {
    if (result == S_OK || result == S_FALSE)
    {
      CoUninitialize();
    }
  }

  bool ready() const
  {
    return result == S_OK || result == S_FALSE || result == RPC_E_CHANGED_MODE;
  }
};

std::wstring Utf8ToWide(const std::string& value)
{
  if (value.empty())
  {
    return {};
  }

  const int length = MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), nullptr, 0);
  if (length <= 0)
  {
    return {};
  }

  std::wstring wide(static_cast<size_t>(length), L'\0');
  MultiByteToWideChar(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), wide.data(), length);
  return wide;
}

std::string WideToUtf8(const std::wstring& value)
{
  if (value.empty())
  {
    return {};
  }

  const int length = WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
  if (length <= 0)
  {
    return {};
  }

  std::string utf8(static_cast<size_t>(length), '\0');
  WideCharToMultiByte(CP_UTF8, 0, value.c_str(), static_cast<int>(value.size()), utf8.data(), length, nullptr, nullptr);
  return utf8;
}

std::string UrlEncode(const std::string& value)
{
  std::ostringstream encoded;
  encoded.fill('0');
  encoded << std::hex << std::uppercase;

  for (unsigned char ch : value)
  {
    if (std::isalnum(ch) || ch == '-' || ch == '_' || ch == '.' || ch == '~')
    {
      encoded << static_cast<char>(ch);
      continue;
    }

    encoded << '%' << std::setw(2) << static_cast<int>(ch);
  }

  return encoded.str();
}

bool QueryHeaderString(HINTERNET request, DWORD query, std::string& value)
{
  value.clear();
  DWORD bufferSize = 0;
  HttpQueryInfoW(request, query, nullptr, &bufferSize, nullptr);
  if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || bufferSize == 0)
  {
    return false;
  }

  std::wstring buffer(bufferSize / sizeof(wchar_t), L'\0');
  if (!HttpQueryInfoW(
        request,
        query,
        buffer.data(),
        &bufferSize,
        nullptr))
  {
    return false;
  }

  if (!buffer.empty() && buffer.back() == L'\0')
  {
    buffer.pop_back();
  }

  value = WideToUtf8(buffer);
  return !value.empty();
}

bool QueryRequestFinalUrl(HINTERNET request, std::string& value)
{
  value.clear();
  DWORD bufferSize = 0;
  InternetQueryOptionW(request, INTERNET_OPTION_URL, nullptr, &bufferSize);
  if (GetLastError() != ERROR_INSUFFICIENT_BUFFER || bufferSize == 0)
  {
    return false;
  }

  std::wstring buffer((bufferSize / sizeof(wchar_t)) + 1, L'\0');
  if (!InternetQueryOptionW(request, INTERNET_OPTION_URL, buffer.data(), &bufferSize))
  {
    return false;
  }

  if (!buffer.empty() && buffer.back() == L'\0')
  {
    buffer.pop_back();
  }

  value = WideToUtf8(buffer);
  return !value.empty();
}

bool HttpGetUrl(
  const std::string& url,
  const std::wstring& extraHeaders,
  size_t maxBytes,
  HttpResponse& response,
  std::string& errorMessage)
{
  response = HttpResponse{};
  errorMessage.clear();

  if (!IsSafePublicHttpUrl(url))
  {
    errorMessage = "HTTP request URL is not allowed for ReaGit cover downloads.";
    return false;
  }

  const std::wstring wideUrl = Utf8ToWide(url);
  if (wideUrl.empty())
  {
    errorMessage = "URL could not be converted for HTTP request.";
    return false;
  }

  HINTERNET session = InternetOpenW(
    L"ReaGit/1.0",
    INTERNET_OPEN_TYPE_PRECONFIG,
    nullptr,
    nullptr,
    0);
  if (!session)
  {
    errorMessage = "HTTP session could not be created.";
    return false;
  }

  constexpr DWORD kConnectTimeoutMs = 5000;
  constexpr DWORD kSendTimeoutMs = 10000;
  constexpr DWORD kReceiveTimeoutMs = 10000;
  InternetSetOptionW(session, INTERNET_OPTION_CONNECT_TIMEOUT, const_cast<DWORD*>(&kConnectTimeoutMs), sizeof(kConnectTimeoutMs));
  InternetSetOptionW(session, INTERNET_OPTION_SEND_TIMEOUT, const_cast<DWORD*>(&kSendTimeoutMs), sizeof(kSendTimeoutMs));
  InternetSetOptionW(session, INTERNET_OPTION_RECEIVE_TIMEOUT, const_cast<DWORD*>(&kReceiveTimeoutMs), sizeof(kReceiveTimeoutMs));

  const DWORD requestFlags =
    INTERNET_FLAG_RELOAD |
    INTERNET_FLAG_NO_CACHE_WRITE |
    INTERNET_FLAG_NO_UI |
    INTERNET_FLAG_KEEP_CONNECTION |
    INTERNET_FLAG_NO_AUTH;

  HINTERNET request = InternetOpenUrlW(
    session,
    wideUrl.c_str(),
    extraHeaders.empty() ? nullptr : extraHeaders.c_str(),
    extraHeaders.empty() ? 0 : static_cast<DWORD>(-1),
    requestFlags,
    0);
  if (!request)
  {
    InternetCloseHandle(session);
    errorMessage = "HTTP request could not be created.";
    return false;
  }

  std::string finalUrl;
  if (QueryRequestFinalUrl(request, finalUrl) && !IsSafePublicHttpUrl(finalUrl))
  {
    InternetCloseHandle(request);
    InternetCloseHandle(session);
    errorMessage = "HTTP request resolved to a disallowed URL.";
    return false;
  }

  DWORD statusCode = 0;
  DWORD statusCodeSize = sizeof(statusCode);
  HttpQueryInfoW(
    request,
    HTTP_QUERY_STATUS_CODE | HTTP_QUERY_FLAG_NUMBER,
    &statusCode,
    &statusCodeSize,
    nullptr);
  response.statusCode = static_cast<int>(statusCode);
  QueryHeaderString(request, HTTP_QUERY_CONTENT_TYPE, response.contentType);

  for (;;)
  {
    char buffer[16 * 1024];
    DWORD downloadedSize = 0;
    if (!InternetReadFile(request, buffer, static_cast<DWORD>(sizeof(buffer)), &downloadedSize))
    {
      errorMessage = "HTTP response body could not be downloaded.";
      break;
    }

    if (downloadedSize == 0)
    {
      break;
    }

    if (response.body.size() + downloadedSize > maxBytes)
    {
      errorMessage = "HTTP response exceeded ReaGit cover download limit.";
      break;
    }

    response.body.append(buffer, buffer + downloadedSize);
  }

  InternetCloseHandle(request);
  InternetCloseHandle(session);

  if (!errorMessage.empty())
  {
    return false;
  }

  if (response.statusCode < 200 || response.statusCode >= 300)
  {
    errorMessage = "HTTP request returned status " + std::to_string(response.statusCode) + ".";
    return false;
  }

  return true;
}

std::string ExtractDuckDuckGoVqd(const std::string& html)
{
  const std::array<std::string, 2> markers = {
    "vqd=\"",
    "vqd='",
  };

  for (const std::string& marker : markers)
  {
    const size_t markerPosition = html.find(marker);
    if (markerPosition == std::string::npos)
    {
      continue;
    }

    const size_t start = markerPosition + marker.size();
    const size_t end = html.find(marker.back(), start);
    if (end != std::string::npos && end > start)
    {
      return html.substr(start, end - start);
    }
  }

  return {};
}

bool ParseDuckDuckGoImageResults(
  const std::string& json,
  std::vector<CoverSearchCandidate>& candidates)
{
  candidates.clear();

  wdl_json_parser parser;
  wdl_json_element* root = parser.parse(json.c_str(), static_cast<int>(json.size()));
  if (!root)
  {
    return false;
  }

  wdl_json_element* results = root->get_item_by_name("results");
  if (!results || !results->is_array())
  {
    delete root;
    return false;
  }

  for (int index = 0;; ++index)
  {
    wdl_json_element* item = results->enum_item(index);
    if (!item)
    {
      break;
    }

    CoverSearchCandidate candidate;
    candidate.height = GetJsonObjectInt(item, "height", 0);
    candidate.imageToken = GetJsonObjectString(item, "image_token");
    candidate.imageUrl = GetJsonObjectString(item, "image");
    candidate.pageUrl = GetJsonObjectString(item, "url");
    candidate.source = GetJsonObjectString(item, "source");
    candidate.thumbnailUrl = GetJsonObjectString(item, "thumbnail");
    candidate.title = GetJsonObjectString(item, "title");
    candidate.width = GetJsonObjectInt(item, "width", 0);

    if (!candidate.imageUrl.empty() && candidate.width >= 96 && candidate.height >= 96)
    {
      candidates.push_back(candidate);
    }
  }

  delete root;
  return !candidates.empty();
}

bool SearchDuckDuckGoImages(
  const std::string& query,
  std::vector<CoverSearchCandidate>& candidates,
  std::string& errorMessage)
{
  candidates.clear();
  errorMessage.clear();

  const std::string encodedQuery = UrlEncode(query);
  const std::string searchPageUrl =
    std::string(kDuckDuckGoSearchOrigin) + "/?q=" + encodedQuery + "&iax=images&ia=images";

  HttpResponse searchPageResponse;
  if (!HttpGetUrl(
        searchPageUrl,
        L"Accept: text/html,*/*\r\nAccept-Encoding: identity\r\n",
        kProjectCoverMaxHtmlBytes,
        searchPageResponse,
        errorMessage))
  {
    return false;
  }

  const std::string vqd = ExtractDuckDuckGoVqd(searchPageResponse.body);
  if (vqd.empty())
  {
    errorMessage = "DuckDuckGo did not return an image-search token.";
    return false;
  }

  const std::string imageSearchUrl =
    std::string(kDuckDuckGoSearchOrigin) + kDuckDuckGoImageSearchPath +
    "?l=us-en&o=json&q=" + encodedQuery +
    "&vqd=" + UrlEncode(vqd) +
    "&p=1";

  HttpResponse imageSearchResponse;
  const std::wstring imageSearchHeaders =
    Utf8ToWide(std::string("Referer: ") + searchPageUrl + "\r\n") +
    L"Accept: application/json,text/plain,*/*\r\n"
    L"Accept-Encoding: identity\r\n";

  if (!HttpGetUrl(
        imageSearchUrl,
        imageSearchHeaders,
        kProjectCoverMaxHtmlBytes,
        imageSearchResponse,
        errorMessage))
  {
    return false;
  }

  if (!ParseDuckDuckGoImageResults(imageSearchResponse.body, candidates))
  {
    errorMessage = "DuckDuckGo image search returned no usable results.";
    return false;
  }

  return true;
}

bool DecodeImageBytesWindows(
  const std::vector<unsigned char>& bytes,
  DecodedImage& image,
  std::string& errorMessage)
{
  image = DecodedImage{};
  errorMessage.clear();

  if (bytes.empty())
  {
    errorMessage = "Image download returned an empty file.";
    return false;
  }

  ScopedComApartment apartment;
  if (!apartment.ready())
  {
    errorMessage = "COM initialization failed for image decoding.";
    return false;
  }

  IWICImagingFactory* factoryRaw = nullptr;
  if (FAILED(CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factoryRaw))))
  {
    errorMessage = "WIC imaging factory is unavailable.";
    return false;
  }
  UniqueComPtr<IWICImagingFactory> factory(factoryRaw);

  IWICStream* streamRaw = nullptr;
  if (FAILED(factory->CreateStream(&streamRaw)))
  {
    errorMessage = "WIC stream could not be created.";
    return false;
  }
  UniqueComPtr<IWICStream> stream(streamRaw);

  if (FAILED(stream->InitializeFromMemory(
        const_cast<BYTE*>(bytes.data()),
        static_cast<DWORD>(bytes.size()))))
  {
    errorMessage = "WIC stream could not read downloaded image bytes.";
    return false;
  }

  IWICBitmapDecoder* decoderRaw = nullptr;
  if (FAILED(factory->CreateDecoderFromStream(
        stream.get(),
        nullptr,
        WICDecodeMetadataCacheOnLoad,
        &decoderRaw)))
  {
    errorMessage = "Image format is unsupported for cover decoding.";
    return false;
  }
  UniqueComPtr<IWICBitmapDecoder> decoder(decoderRaw);

  IWICBitmapFrameDecode* frameRaw = nullptr;
  if (FAILED(decoder->GetFrame(0, &frameRaw)))
  {
    errorMessage = "Image frame could not be decoded.";
    return false;
  }
  UniqueComPtr<IWICBitmapFrameDecode> frame(frameRaw);

  IWICFormatConverter* converterRaw = nullptr;
  if (FAILED(factory->CreateFormatConverter(&converterRaw)))
  {
    errorMessage = "Image format converter could not be created.";
    return false;
  }
  UniqueComPtr<IWICFormatConverter> converter(converterRaw);

  if (FAILED(converter->Initialize(
        frame.get(),
        GUID_WICPixelFormat32bppBGRA,
        WICBitmapDitherTypeNone,
        nullptr,
        0.0,
        WICBitmapPaletteTypeCustom)))
  {
    errorMessage = "Image format conversion failed.";
    return false;
  }

  UINT width = 0;
  UINT height = 0;
  if (FAILED(frame->GetSize(&width, &height)) || width == 0 || height == 0)
  {
    errorMessage = "Image size is invalid.";
    return false;
  }

  image.width = static_cast<int>(width);
  image.height = static_cast<int>(height);
  image.bgra.resize(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u);

  if (FAILED(converter->CopyPixels(
        nullptr,
        width * 4,
        static_cast<UINT>(image.bgra.size()),
        image.bgra.data())))
  {
    errorMessage = "Image pixels could not be copied.";
    return false;
  }

  return true;
}

DecodedImage CropResizeToSquare(const DecodedImage& source, int targetSize)
{
  DecodedImage output;
  output.width = targetSize;
  output.height = targetSize;
  output.bgra.resize(static_cast<size_t>(targetSize) * static_cast<size_t>(targetSize) * 4u, 0);

  if (source.width <= 0 || source.height <= 0 || source.bgra.empty())
  {
    return output;
  }

  const int cropSize = std::min(source.width, source.height);
  const double offsetX = (static_cast<double>(source.width - cropSize)) / 2.0;
  const double offsetY = (static_cast<double>(source.height - cropSize)) / 2.0;

  auto readChannel = [&](int x, int y, int channel) -> unsigned char {
    x = std::clamp(x, 0, source.width - 1);
    y = std::clamp(y, 0, source.height - 1);
    const size_t index =
      (static_cast<size_t>(y) * static_cast<size_t>(source.width) + static_cast<size_t>(x)) * 4u +
      static_cast<size_t>(channel);
    return source.bgra[index];
  };

  for (int y = 0; y < targetSize; ++y)
  {
    const double sourceY = offsetY + ((static_cast<double>(y) + 0.5) * cropSize / targetSize) - 0.5;
    const int y0 = static_cast<int>(std::floor(sourceY));
    const int y1 = y0 + 1;
    const double fy = sourceY - y0;

    for (int x = 0; x < targetSize; ++x)
    {
      const double sourceX = offsetX + ((static_cast<double>(x) + 0.5) * cropSize / targetSize) - 0.5;
      const int x0 = static_cast<int>(std::floor(sourceX));
      const int x1 = x0 + 1;
      const double fx = sourceX - x0;

      for (int channel = 0; channel < 4; ++channel)
      {
        const double c00 = readChannel(x0, y0, channel);
        const double c10 = readChannel(x1, y0, channel);
        const double c01 = readChannel(x0, y1, channel);
        const double c11 = readChannel(x1, y1, channel);
        const double top = c00 + ((c10 - c00) * fx);
        const double bottom = c01 + ((c11 - c01) * fx);
        const double value = top + ((bottom - top) * fy);
        output.bgra[
          (static_cast<size_t>(y) * static_cast<size_t>(targetSize) + static_cast<size_t>(x)) * 4u +
          static_cast<size_t>(channel)] = static_cast<unsigned char>(std::clamp(std::lround(value), 0l, 255l));
      }
    }
  }

  return output;
}

std::string ComputeVisualHashHex(const DecodedImage& image)
{
  if (image.width <= 0 || image.height <= 0 || image.bgra.empty())
  {
    return {};
  }

  auto grayscaleAt = [&](int x, int y) -> double {
    x = std::clamp(x, 0, image.width - 1);
    y = std::clamp(y, 0, image.height - 1);
    const size_t index =
      (static_cast<size_t>(y) * static_cast<size_t>(image.width) + static_cast<size_t>(x)) * 4u;
    const double blue = image.bgra[index + 0];
    const double green = image.bgra[index + 1];
    const double red = image.bgra[index + 2];
    return (red * 0.299) + (green * 0.587) + (blue * 0.114);
  };

  uint64_t hash = 0;
  int bitIndex = 63;
  for (int y = 0; y < 8; ++y)
  {
    for (int x = 0; x < 8; ++x)
    {
      const int leftX = static_cast<int>(std::lround((static_cast<double>(x) / 8.0) * (image.width - 1)));
      const int rightX = static_cast<int>(std::lround((static_cast<double>(x + 1) / 8.0) * (image.width - 1)));
      const int sampleY = static_cast<int>(std::lround((static_cast<double>(y) / 7.0) * (image.height - 1)));
      if (grayscaleAt(leftX, sampleY) > grayscaleAt(rightX, sampleY))
      {
        hash |= (uint64_t{1} << bitIndex);
      }
      bitIndex -= 1;
    }
  }

  return Hex64(hash);
}

bool EncodePngFileWindows(const DecodedImage& image, const fs::path& path, std::string& errorMessage)
{
  errorMessage.clear();
  if (image.width <= 0 || image.height <= 0 || image.bgra.empty())
  {
    errorMessage = "Prepared cover image is empty.";
    return false;
  }

  ScopedComApartment apartment;
  if (!apartment.ready())
  {
    errorMessage = "COM initialization failed for PNG encoding.";
    return false;
  }

  std::error_code directoryError;
  fs::create_directories(path.parent_path(), directoryError);
  if (directoryError)
  {
    errorMessage = "Project media directory could not be created.";
    return false;
  }

  IWICImagingFactory* factoryRaw = nullptr;
  if (FAILED(CoCreateInstance(
        CLSID_WICImagingFactory,
        nullptr,
        CLSCTX_INPROC_SERVER,
        IID_PPV_ARGS(&factoryRaw))))
  {
    errorMessage = "WIC imaging factory is unavailable for PNG encoding.";
    return false;
  }
  UniqueComPtr<IWICImagingFactory> factory(factoryRaw);

  IWICStream* streamRaw = nullptr;
  if (FAILED(factory->CreateStream(&streamRaw)))
  {
    errorMessage = "PNG output stream could not be created.";
    return false;
  }
  UniqueComPtr<IWICStream> stream(streamRaw);

  const std::wstring widePath = path.native();
  if (FAILED(stream->InitializeFromFilename(widePath.c_str(), GENERIC_WRITE)))
  {
    errorMessage = "PNG output file could not be opened.";
    return false;
  }

  IWICBitmapEncoder* encoderRaw = nullptr;
  if (FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoderRaw)))
  {
    errorMessage = "PNG encoder could not be created.";
    return false;
  }
  UniqueComPtr<IWICBitmapEncoder> encoder(encoderRaw);

  if (FAILED(encoder->Initialize(stream.get(), WICBitmapEncoderNoCache)))
  {
    errorMessage = "PNG encoder initialization failed.";
    return false;
  }

  IWICBitmapFrameEncode* frameRaw = nullptr;
  IPropertyBag2* propertyBagRaw = nullptr;
  if (FAILED(encoder->CreateNewFrame(&frameRaw, &propertyBagRaw)))
  {
    errorMessage = "PNG frame could not be created.";
    return false;
  }
  UniqueComPtr<IWICBitmapFrameEncode> frame(frameRaw);
  UniqueComPtr<IPropertyBag2> propertyBag(propertyBagRaw);

  if (FAILED(frame->Initialize(propertyBag.get())) ||
      FAILED(frame->SetSize(static_cast<UINT>(image.width), static_cast<UINT>(image.height))))
  {
    errorMessage = "PNG frame initialization failed.";
    return false;
  }

  WICPixelFormatGUID pixelFormat = GUID_WICPixelFormat32bppBGRA;
  if (FAILED(frame->SetPixelFormat(&pixelFormat)))
  {
    errorMessage = "PNG pixel format could not be set.";
    return false;
  }

  if (FAILED(frame->WritePixels(
        static_cast<UINT>(image.height),
        static_cast<UINT>(image.width * 4),
        static_cast<UINT>(image.bgra.size()),
        const_cast<BYTE*>(image.bgra.data()))) ||
      FAILED(frame->Commit()) ||
      FAILED(encoder->Commit()))
  {
    errorMessage = "PNG cover file could not be written.";
    return false;
  }

  return true;
}
#endif

bool PersistPreparedProjectCover(
  const std::string& projectId,
  const std::string& projectPath,
  const DecodedImage& coverImage,
  const ProjectCoverMetadata& metadata,
  std::vector<CoverRegistryEntry>& registryEntries,
  std::string& coverDataUrl,
  std::string& errorMessage)
{
  coverDataUrl.clear();
  errorMessage.clear();

  if (projectId.empty() || projectPath.empty())
  {
    errorMessage = "Project path is unavailable for cover persistence.";
    return false;
  }

  const fs::path coverPath = GetProjectCoverFilePathFs(projectPath);
  if (coverPath.empty())
  {
    errorMessage = "Project media directory could not be resolved.";
    return false;
  }

#ifdef _WIN32
  if (!EncodePngFileWindows(coverImage, coverPath, errorMessage))
  {
    return false;
  }
#else
  (void)coverImage;
  errorMessage = "Automatic project cover processing is currently implemented for Windows builds only.";
  return false;
#endif

  if (!WriteProjectCoverMetadata(projectPath, metadata))
  {
    errorMessage = "Project cover metadata could not be written.";
    return false;
  }

  RemoveCoverRegistryEntriesForProject(registryEntries, projectId);
  registryEntries.push_back(CoverRegistryEntry{
    metadata.assignedAt,
    metadata.imageSha256,
    projectId,
    projectPath,
    metadata.query,
    metadata.sourceDomain,
    metadata.sourceImageUrl,
    metadata.sourcePageUrl,
    metadata.visualHash,
  });

  if (!WriteProjectCoverRegistry(registryEntries))
  {
    errorMessage = "Project cover registry could not be updated.";
    return false;
  }

  if (!ReadProjectCoverFileDataUrl(projectPath, coverDataUrl) || coverDataUrl.empty())
  {
    errorMessage = "Persisted project cover could not be read back for the UI.";
    return false;
  }

  ClearLegacyProjectCoverDataUrl(projectId);
  return true;
}

bool RemovePersistedProjectCover(const std::string& projectId, const std::string& projectPath, std::string& errorMessage)
{
  errorMessage.clear();

  std::error_code error;
  const fs::path coverPath = GetProjectCoverFilePathFs(projectPath);
  const fs::path metadataPath = GetProjectCoverMetadataPathFs(projectPath);

  if (!coverPath.empty())
  {
    const bool coverExists = fs::exists(coverPath, error);
    if (error)
    {
      errorMessage = "Project cover file status could not be read.";
      return false;
    }

    if (coverExists && !fs::remove(coverPath, error))
    {
      errorMessage = error ? "Project cover file could not be removed." : "Project cover file still exists after removal.";
      return false;
    }
  }

  if (!metadataPath.empty())
  {
    const bool metadataExists = fs::exists(metadataPath, error);
    if (error)
    {
      errorMessage = "Project cover metadata status could not be read.";
      return false;
    }

    if (metadataExists && !fs::remove(metadataPath, error))
    {
      errorMessage = error ? "Project cover metadata could not be removed." : "Project cover metadata still exists after removal.";
      return false;
    }
  }

  std::vector<CoverRegistryEntry> registryEntries = ReadProjectCoverRegistry();
  RemoveCoverRegistryEntriesForProject(registryEntries, projectId);
  if (!WriteProjectCoverRegistry(registryEntries))
  {
    errorMessage = "Project cover registry could not be updated after cover removal.";
    return false;
  }
  ClearLegacyProjectCoverDataUrl(projectId);
  return true;
}

bool IsRegistryDuplicateCover(
  const std::vector<CoverRegistryEntry>& registryEntries,
  const std::string& projectId,
  const std::string& imageSha256,
  const std::string& visualHash)
{
  for (const CoverRegistryEntry& entry : registryEntries)
  {
    if (entry.projectId.empty() || entry.projectId == projectId)
    {
      continue;
    }

    if (!imageSha256.empty() && imageSha256 == entry.imageSha256)
    {
      return true;
    }

    if (!visualHash.empty() && !entry.visualHash.empty() &&
        ComputeVisualHashDistance(visualHash, entry.visualHash) <= kProjectCoverVisualHashThreshold)
    {
      return true;
    }
  }

  return false;
}

bool BuildPreparedCoverFromBytes(
  const std::vector<unsigned char>& sourceBytes,
  DecodedImage& coverImage,
  ProjectCoverMetadata& metadata,
  std::string& errorMessage)
{
  errorMessage.clear();

#ifdef _WIN32
  DecodedImage decodedImage;
  if (!DecodeImageBytesWindows(sourceBytes, decodedImage, errorMessage))
  {
    return false;
  }

  coverImage = CropResizeToSquare(decodedImage, kProjectCoverSize);
  metadata.visualHash = ComputeVisualHashHex(coverImage);
  metadata.imageSha256 = Sha256Hex(coverImage.bgra);
  if (coverImage.bgra.empty() || metadata.imageSha256.empty() || metadata.visualHash.empty())
  {
    errorMessage = "Prepared cover hashes could not be generated.";
    return false;
  }

  return true;
#else
  (void)sourceBytes;
  (void)coverImage;
  (void)metadata;
  errorMessage = "Automatic project cover processing is currently implemented for Windows builds only.";
  return false;
#endif
}

bool TryAssignAutoCoverCandidate(
  const std::string& projectId,
  const std::string& projectPath,
  const std::string& query,
  int rerollCount,
  const CoverSearchCandidate& candidate,
  std::vector<CoverRegistryEntry>& registryEntries,
  ReaGitProjectCoverResult& result,
  std::string& errorMessage)
{
  const std::array<std::string, 2> downloadUrls = {
    candidate.imageUrl,
    candidate.thumbnailUrl,
  };

  for (const std::string& downloadUrl : downloadUrls)
  {
    if (downloadUrl.empty())
    {
      continue;
    }

#ifdef _WIN32
    HttpResponse imageResponse;
    if (!HttpGetUrl(
          downloadUrl,
          L"Accept: image/*,*/*;q=0.8\r\nAccept-Encoding: identity\r\n",
          kProjectCoverMaxDownloadBytes,
          imageResponse,
          errorMessage))
    {
      continue;
    }

    const std::string loweredContentType = ToLower(imageResponse.contentType);
    if (!loweredContentType.empty() && loweredContentType.find("image/") == std::string::npos)
    {
      continue;
    }

    std::vector<unsigned char> imageBytes(imageResponse.body.begin(), imageResponse.body.end());
    DecodedImage coverImage;
    ProjectCoverMetadata metadata;
    metadata.assignedAt = FormatIsoNow();
    metadata.provider = "duckduckgo-random";
    metadata.query = query;
    metadata.rerollCount = rerollCount;
    metadata.sourceDomain = ExtractUrlDomain(candidate.pageUrl.empty() ? downloadUrl : candidate.pageUrl);
    metadata.sourceImageUrl = downloadUrl;
    metadata.sourcePageUrl = candidate.pageUrl;

    if (!BuildPreparedCoverFromBytes(imageBytes, coverImage, metadata, errorMessage))
    {
      continue;
    }

    if (IsRegistryDuplicateCover(registryEntries, projectId, metadata.imageSha256, metadata.visualHash))
    {
      continue;
    }

    std::string coverDataUrl;
    if (!PersistPreparedProjectCover(
          projectId,
          projectPath,
          coverImage,
          metadata,
          registryEntries,
          coverDataUrl,
          errorMessage))
    {
      return false;
    }

    result.coverDataUrl = coverDataUrl;
    result.query = query;
    result.sourceDomain = metadata.sourceDomain;
    result.sourcePageUrl = metadata.sourcePageUrl;
    return true;
#else
    (void)projectId;
    (void)projectPath;
    (void)query;
    (void)rerollCount;
    (void)candidate;
    (void)registryEntries;
    (void)result;
    errorMessage = "Automatic project cover processing is currently implemented for Windows builds only.";
    return false;
#endif
  }

  errorMessage = "No usable image candidate could be downloaded for this project.";
  return false;
}

std::vector<std::string> SplitLines(const std::string& contents)
{
  std::vector<std::string> lines;
  std::istringstream stream(contents);
  std::string line;

  while (std::getline(stream, line))
  {
    if (!line.empty() && line.back() == '\r')
    {
      line.pop_back();
    }

    lines.push_back(line);
  }

  return lines;
}

std::string ExtractQuotedValue(const std::string& line)
{
  const size_t firstQuote = line.find('"');

  if (firstQuote == std::string::npos)
  {
    return {};
  }

  const size_t secondQuote = line.find('"', firstQuote + 1);

  if (secondQuote == std::string::npos)
  {
    return {};
  }

  return line.substr(firstQuote + 1, secondQuote - firstQuote - 1);
}

bool IsPluginChunkName(const std::string& chunkName)
{
  return
    chunkName == "VST" ||
    chunkName == "VST3" ||
    chunkName == "JS" ||
    chunkName == "CLAP" ||
    chunkName == "AU" ||
    chunkName == "DX";
}

std::string ExtractPluginNameFromChunkLine(const std::string& line)
{
  const std::string quotedValue = ExtractQuotedValue(line);
  if (!quotedValue.empty())
  {
    return quotedValue;
  }

  std::istringstream stream(line[0] == '<' ? line.substr(1) : line);
  std::string command;
  std::string pluginName;
  stream >> command >> pluginName;

  if (pluginName.empty() || pluginName == "\"\"")
  {
    return {};
  }

  return pluginName;
}

std::optional<double> ParseLeadingDoubleValue(const std::string& line)
{
  std::istringstream stream(line);
  std::string command;
  double value = 0.0;
  stream >> command >> value;
  if (!stream.fail())
  {
    return value;
  }

  return std::nullopt;
}

std::string FirstWord(const std::string& line)
{
  const std::string trimmed = Trim(line);
  const size_t separator = trimmed.find_first_of(" \t");
  return separator == std::string::npos ? trimmed : trimmed.substr(0, separator);
}

bool ParseHexByte(const std::string& token, int& value)
{
  if (token.empty())
  {
    return false;
  }

  char* end = nullptr;
  value = static_cast<int>(std::strtol(token.c_str(), &end, 16));
  return end != token.c_str();
}

std::vector<std::string> TokenizeWords(const std::string& text)
{
  std::vector<std::string> tokens;
  std::string current;

  auto flushCurrent = [&]() {
    if (!current.empty())
    {
      tokens.push_back(current);
      current.clear();
    }
  };

  for (unsigned char ch : text)
  {
    if (std::isalnum(ch) || ch == '#' || ch == '+')
    {
      current.push_back(static_cast<char>(std::tolower(ch)));
    }
    else
    {
      flushCurrent();
    }
  }

  flushCurrent();
  return tokens;
}

bool IsUsefulTagToken(const std::string& token)
{
  static const std::unordered_set<std::string> stopWords = {
    "and", "audio", "backup", "bak", "bounce", "client", "current", "edit", "export",
    "file", "final", "fx", "main", "master", "mix", "new", "notes", "project",
    "projects", "render", "rpp", "song", "take", "track", "tracks", "untitled",
    "version", "v1", "v2", "v3", "v4", "v5", "v6", "v7", "v8", "v9",
  };

  if (token.size() < 2)
  {
    return false;
  }

  if (stopWords.count(token) > 0)
  {
    return false;
  }

  if (std::all_of(token.begin(), token.end(), [](unsigned char ch) { return std::isdigit(ch); }))
  {
    return token == "808";
  }

  return true;
}

std::string FormatTag(std::string token)
{
  if (token == "fx")
  {
    return "FX";
  }

  if (!token.empty())
  {
    token[0] = static_cast<char>(std::toupper(token[0]));
  }

  return token;
}

std::vector<std::string> CollectTopTags(
  const std::vector<std::string>& inputs,
  size_t limit)
{
  std::unordered_map<std::string, int> counts;

  for (const std::string& input : inputs)
  {
    for (const std::string& token : TokenizeWords(input))
    {
      if (!IsUsefulTagToken(token))
      {
        continue;
      }

      counts[token] += 1;
    }
  }

  std::vector<std::pair<std::string, int>> ordered(counts.begin(), counts.end());
  std::sort(
    ordered.begin(),
    ordered.end(),
    [](const auto& left, const auto& right) {
      if (left.second != right.second)
      {
        return left.second > right.second;
      }

      return left.first < right.first;
    });

  std::vector<std::string> tags;
  tags.reserve(std::min(limit, ordered.size()));

  for (const auto& [token, _count] : ordered)
  {
    tags.push_back(FormatTag(token));

    if (tags.size() >= limit)
    {
      break;
    }
  }

  return tags;
}

std::string NormalizeMatchText(const std::string& value)
{
  std::string normalized;
  normalized.reserve(value.size());
  bool lastWasSpace = true;

  for (unsigned char ch : value)
  {
    if (std::isalnum(ch) || ch == '#' || ch == '+')
    {
      normalized.push_back(static_cast<char>(std::tolower(ch)));
      lastWasSpace = false;
      continue;
    }

    if (!lastWasSpace)
    {
      normalized.push_back(' ');
      lastWasSpace = true;
    }
  }

  if (!normalized.empty() && normalized.back() == ' ')
  {
    normalized.pop_back();
  }

  return normalized;
}

bool ContainsAnyNeedle(const std::string& value, std::initializer_list<const char*> needles)
{
  if (value.empty())
  {
    return false;
  }

  const std::string normalizedValue = NormalizeMatchText(value);
  if (normalizedValue.empty())
  {
    return false;
  }

  const std::string paddedValue = " " + normalizedValue + " ";

  for (const char* needle : needles)
  {
    if (!needle || !needle[0])
    {
      continue;
    }

    const std::string normalizedNeedle = NormalizeMatchText(needle);
    if (normalizedNeedle.empty())
    {
      continue;
    }

    if (paddedValue.find(" " + normalizedNeedle + " ") != std::string::npos)
    {
      return true;
    }
  }

  return false;
}

int CountMatchingInputs(
  const std::vector<std::string>& inputs,
  std::initializer_list<const char*> needles)
{
  int count = 0;

  for (const std::string& input : inputs)
  {
    if (ContainsAnyNeedle(input, needles))
    {
      count += 1;
    }
  }

  return count;
}

std::string DetectProjectType(const ParsedProjectFile& parsed)
{
  std::vector<std::string> contextInputs;
  contextInputs.reserve(
    2 + parsed.trackNames.size() + parsed.markerNames.size() + parsed.sourceFileNames.size());
  contextInputs.push_back(parsed.title);
  contextInputs.push_back(parsed.path);
  contextInputs.insert(contextInputs.end(), parsed.trackNames.begin(), parsed.trackNames.end());
  contextInputs.insert(contextInputs.end(), parsed.markerNames.begin(), parsed.markerNames.end());
  contextInputs.insert(contextInputs.end(), parsed.sourceFileNames.begin(), parsed.sourceFileNames.end());

  const int arrangementMarkerHits = CountMatchingInputs(parsed.markerNames, {
    "intro", "verse", "chorus", "hook", "drop", "bridge", "outro",
    "pre chorus", "prechorus", "breakdown", "build up", "buildup", "solo",
  });
  const int chapterMarkerHits = CountMatchingInputs(parsed.markerNames, {
    "chapter", "segment", "topic", "cold open", "teaser", "credits",
    "ad break", "mid roll", "midroll", "sponsor", "outtake",
  });
  const int musicTrackHits = CountMatchingInputs(parsed.trackNames, {
    "drums", "kick", "snare", "clap", "hat", "hi hat", "hihat", "perc",
    "bass", "808", "sub", "lead", "arp", "pad", "piano", "keys",
    "guitar", "gtr", "synth", "strings", "brass", "choir", "vocal", "vox",
  });
  const int routingTrackHits = CountMatchingInputs(parsed.trackNames, {
    "mix bus", "mixbus", "drum bus", "vocal bus", "vox bus", "music bus",
    "fx bus", "verb bus", "delay bus", "parallel", "group", "aux", "submix",
    "stem", "print", "vca", "reverb", "delay", "fake master", "submaster",
  });
  const int speechTrackHits = CountMatchingInputs(parsed.trackNames, {
    "host", "guest", "dialog", "dialogue", "voiceover", "voice over",
    "narration", "narrator", "speaker", "remote", "call", "zoom", "skype",
  });
  const int recordingTrackHits = CountMatchingInputs(parsed.trackNames, {
    "take", "comp", "record", "mic", "input", "raw", "double", "overdub",
    "scratch vocal", "cue", "click", "headphone", "monitor", "guide",
  });
  const int liveCaptureTrackHits = CountMatchingInputs(parsed.trackNames, {
    "kick in", "kick out", "snare top", "snare bottom", "bottom snare",
    "overhead", "oh", "room", "tom", "floor tom", "rack tom", "hihat",
    "hi hat", "bass di", "bass mic", "gtr amp", "guitar amp", "amp mic",
    "lead vocal", "backing vocal", "bg vocal", "choir mic", "podium",
  });
  const int podcastKeywordHits = CountMatchingInputs(contextInputs, {
    "podcast", "episode", "host", "guest", "dialog", "dialogue",
    "interview", "ad break", "mid roll", "midroll", "sponsor",
    "voiceover", "voice over", "cold open", "narration", "chapter",
  });
  const int speechSourceHits = CountMatchingInputs(parsed.sourceFileNames, {
    "host", "guest", "voice", "dialog", "interview", "episode",
    "narration", "mic", "remote", "call",
  });
  const int podcastPluginHits = CountMatchingInputs(parsed.pluginNames, {
    "rx", "dialog", "dialogue", "de breath", "debreath", "de reverb",
    "dereverb", "de click", "declick", "de noise", "denoise", "ns1",
    "clarity", "mouth declick", "spectral denoise",
  });
  const int masteringKeywordHits = CountMatchingInputs(contextInputs, {
    "master", "premaster", "pre master", "master print", "final master",
    "reference", "reference track", "2 track", "2track", "ddp",
    "isrc", "album sequence", "sequence", "radio master",
  });
  const int referenceTrackHits = CountMatchingInputs(parsed.trackNames, {
    "reference", "reference track", "ref", "refs", "compare",
  });
  const int masteringPluginHits = CountMatchingInputs(parsed.pluginNames, {
    "ozone", "pro l", "pro l2", "limitless", "elevate", "masterdesk",
    "inflator", "smartlimit", "limiter", "maximizer", "standardclip",
    "tonal balance", "multiband",
  });
  const int mixKeywordHits = CountMatchingInputs(contextInputs, {
    "mix", "premix", "pre mix", "revision", "print", "stem", "mixdown",
    "submix", "parallel", "bus", "aux",
  });
  const int mixPluginHits = CountMatchingInputs(parsed.pluginNames, {
    "pro q", "pro c", "pro ds", "compressor", "equalizer", "eq", "reverb",
    "delay", "de esser", "deesser", "soothe", "trackspacer", "saturat",
    "1176", "la 2a", "ssl", "pultec",
  });
  const int instrumentPluginHits = CountMatchingInputs(parsed.pluginNames, {
    "kontakt", "serum", "vital", "omnisphere", "massive", "diva", "spire",
    "sylenth", "reasamplomatic", "battery", "superior drummer",
    "addictive drums", "ezdrummer", "sampler",
  });
  const int soundDesignKeywordHits = CountMatchingInputs(contextInputs, {
    "sfx", "whoosh", "woosh", "riser", "downer", "impact", "hit", "boom",
    "sweep", "transition", "drone", "braam", "foley", "design",
    "ambience", "texture", "stinger",
  });
  const int soundDesignPluginHits = CountMatchingInputs(parsed.pluginNames, {
    "shaperbox", "portal", "movement", "manipulator", "pitchmap",
    "granular", "crusher", "spectral", "convolution", "morph",
  });
  const int captureSourceHits = CountMatchingInputs(parsed.sourceFileNames, {
    "take", "record", "audio", "input", "channel", "ch", "mic", "vox",
  });
  const int sketchKeywordHits = CountMatchingInputs(contextInputs, {
    "idea", "sketch", "demo", "draft", "wip", "concept", "scratch",
  });

  const double totalSourceCount = std::max(1, parsed.audioSourceCount + parsed.midiSourceCount);
  const double audioRatio = static_cast<double>(parsed.audioSourceCount) / totalSourceCount;
  const double midiRatio = static_cast<double>(parsed.midiSourceCount) / totalSourceCount;
  const double takeDensity = parsed.trackCount > 0
    ? static_cast<double>(parsed.takeCount) / parsed.trackCount
    : 0.0;
  const double itemDensity = parsed.trackCount > 0
    ? static_cast<double>(parsed.itemCount) / parsed.trackCount
    : 0.0;
  const double pluginDensity = parsed.trackCount > 0
    ? static_cast<double>(parsed.pluginCount) / parsed.trackCount
    : 0.0;

  const bool audioHeavy = audioRatio >= 0.7 || parsed.audioSourceCount >= std::max(parsed.midiSourceCount + 3, 4);
  const bool midiHeavy = midiRatio >= 0.45 || parsed.noteEventCount >= 24 || instrumentPluginHits >= 2;
  const bool masteringSized = parsed.trackCount > 0 && parsed.trackCount <= 3;
  const bool compactSession = parsed.trackCount > 0 && parsed.trackCount <= 8;
  const bool largeSession = parsed.trackCount >= 14;
  const bool manyTakes = takeDensity >= 1.5 || parsed.takeCount >= std::max(8, parsed.trackCount * 2);
  const bool captureHeavy = audioHeavy && (manyTakes || liveCaptureTrackHits >= 2 || captureSourceHits >= 2);
  const bool mixTopology = (routingTrackHits + mixKeywordHits + referenceTrackHits) >= 3;
  const bool spokenWordTopology = (podcastKeywordHits + chapterMarkerHits + speechTrackHits + podcastPluginHits) >= 3;
  const bool arrangementHeavy = arrangementMarkerHits >= 2 || (musicTrackHits + instrumentPluginHits) >= 3;
  const bool musicalProject =
    arrangementHeavy ||
    midiHeavy ||
    (musicTrackHits >= 3 && (parsed.bpm > 0.0 || parsed.trackCount >= 6));

  int podcastScore = 0;
  podcastScore += podcastKeywordHits * 5;
  podcastScore += chapterMarkerHits * 4;
  podcastScore += speechTrackHits * 4;
  podcastScore += podcastPluginHits * 3;
  podcastScore += speechSourceHits * 2;
  if (audioHeavy) podcastScore += 2;
  if (compactSession) podcastScore += 1;
  if (mixTopology) podcastScore += 1;
  if (musicalProject) podcastScore -= 4;
  if (instrumentPluginHits >= 2) podcastScore -= 3;
  if (arrangementMarkerHits >= 2 && chapterMarkerHits == 0) podcastScore -= 3;
  if (liveCaptureTrackHits >= 3) podcastScore -= 2;

  int masteringScore = 0;
  masteringScore += masteringKeywordHits * 5;
  masteringScore += masteringPluginHits * 4;
  masteringScore += referenceTrackHits * 4;
  if (masteringSized) masteringScore += 4;
  if (audioHeavy) masteringScore += 2;
  if (parsed.trackCount <= 2) masteringScore += 2;
  if (parsed.itemCount <= std::max(3, parsed.trackCount * 2)) masteringScore += 1;
  if (musicalProject) masteringScore -= 5;
  if (routingTrackHits >= 2) masteringScore -= 2;
  if (largeSession) masteringScore -= 5;
  if (manyTakes) masteringScore -= 3;

  int mixScore = 0;
  mixScore += mixKeywordHits * 4;
  mixScore += routingTrackHits * 4;
  mixScore += mixPluginHits * 2;
  mixScore += referenceTrackHits * 3;
  if (audioHeavy) mixScore += 2;
  if (largeSession) mixScore += 3;
  if (parsed.trackCount >= 8) mixScore += 1;
  if (pluginDensity >= 1.0) mixScore += 1;
  if (masteringKeywordHits > 0 && masteringSized) mixScore -= 4;
  if (spokenWordTopology && !arrangementHeavy) mixScore -= 2;
  if (captureHeavy && routingTrackHits == 0) mixScore -= 2;

  int recordingScore = 0;
  recordingScore += recordingTrackHits * 4;
  recordingScore += liveCaptureTrackHits * 4;
  recordingScore += captureSourceHits * 3;
  if (manyTakes) recordingScore += 5;
  if (audioHeavy) recordingScore += 3;
  if (itemDensity >= 1.5) recordingScore += 2;
  if (parsed.trackCount >= 8) recordingScore += 1;
  if (routingTrackHits >= 3) recordingScore -= 3;
  if (masteringKeywordHits > 0) recordingScore -= 4;
  if (midiHeavy && instrumentPluginHits >= 2) recordingScore -= 3;
  if (spokenWordTopology && chapterMarkerHits >= 1) recordingScore -= 2;

  int trackScore = 0;
  trackScore += arrangementMarkerHits * 4;
  trackScore += musicTrackHits * 2;
  trackScore += instrumentPluginHits * 3;
  trackScore += mixPluginHits;
  if (midiHeavy) trackScore += 3;
  if (parsed.bpm > 0.0) trackScore += 1;
  if (parsed.trackCount >= 6) trackScore += 1;
  if (routingTrackHits >= 1) trackScore += 1;
  if (spokenWordTopology) trackScore -= 4;
  if (masteringSized && masteringKeywordHits > 0) trackScore -= 4;
  if (captureHeavy && instrumentPluginHits == 0 && arrangementMarkerHits == 0) trackScore -= 3;

  int soundDesignScore = 0;
  soundDesignScore += soundDesignKeywordHits * 4;
  soundDesignScore += soundDesignPluginHits * 3;
  if (audioHeavy) soundDesignScore += 2;
  if (parsed.markerCount <= 1) soundDesignScore += 1;
  if (arrangementMarkerHits == 0) soundDesignScore += 2;
  if (instrumentPluginHits == 0) soundDesignScore += 1;
  if (arrangementHeavy) soundDesignScore -= 4;
  if (spokenWordTopology) soundDesignScore -= 2;
  if (routingTrackHits >= 3) soundDesignScore -= 2;

  int sketchScore = 0;
  sketchScore += sketchKeywordHits * 5;
  if (compactSession) sketchScore += 2;
  if (pluginDensity <= 1.0) sketchScore += 1;
  if (parsed.markerCount <= 1) sketchScore += 1;
  if (parsed.trackCount <= 4 && parsed.itemCount <= 4 && parsed.pluginCount <= 6) sketchScore += 1;
  if (arrangementHeavy) sketchScore -= 2;
  if (mixTopology) sketchScore -= 2;
  if (masteringKeywordHits > 0) sketchScore -= 3;

  std::vector<std::pair<std::string, int>> rankedTypes = {
    {"Podcast", podcastScore},
    {"Mastering", masteringScore},
    {"Mix", mixScore},
    {"Recording", recordingScore},
    {"Track", trackScore},
    {"Sound Design", soundDesignScore},
    {"Sketch", sketchScore},
  };

  std::sort(
    rankedTypes.begin(),
    rankedTypes.end(),
    [](const auto& left, const auto& right) {
      if (left.second != right.second)
      {
        return left.second > right.second;
      }

      return left.first < right.first;
    });

  const std::string& bestType = rankedTypes.front().first;
  const int bestScore = rankedTypes.front().second;
  const int runnerUpScore = rankedTypes.size() > 1 ? rankedTypes[1].second : std::numeric_limits<int>::min();
  const int scoreLead = bestScore - runnerUpScore;

  if (bestScore <= 0 || scoreLead <= 1)
  {
    if (spokenWordTopology)
    {
      return "Podcast";
    }

    if (masteringKeywordHits > 0 && (masteringSized || masteringPluginHits >= 1 || referenceTrackHits >= 1))
    {
      return "Mastering";
    }

    if (mixTopology && audioHeavy)
    {
      return "Mix";
    }

    if (captureHeavy)
    {
      return "Recording";
    }

    if (musicalProject)
    {
      return "Track";
    }

    if ((soundDesignKeywordHits + soundDesignPluginHits) >= 2)
    {
      return "Sound Design";
    }

    return "Sketch";
  }

  if (bestType == "Podcast" &&
      (podcastKeywordHits + chapterMarkerHits + speechTrackHits + podcastPluginHits) < 2)
  {
    return audioHeavy ? "Recording" : "Track";
  }

  if (bestType == "Mastering" &&
      !(masteringKeywordHits > 0 || masteringPluginHits >= 2 || (referenceTrackHits >= 1 && masteringSized)))
  {
    return mixTopology ? "Mix" : "Track";
  }

  if (bestType == "Mix" && routingTrackHits < 2 && mixKeywordHits == 0 && referenceTrackHits == 0)
  {
    return captureHeavy ? "Recording" : "Track";
  }

  if (bestType == "Recording" && scoreLead <= 2 && musicalProject)
  {
    return "Track";
  }

  if (bestType == "Sketch")
  {
    if (musicalProject)
    {
      return "Track";
    }

    if (captureHeavy)
    {
      return "Recording";
    }
  }

  return bestType;
}

std::string InferKeyFromName(const std::string& text)
{
  std::vector<std::string> tokens;
  std::string currentToken;

  auto flushToken = [&]() {
    if (!currentToken.empty())
    {
      tokens.push_back(currentToken);
      currentToken.clear();
    }
  };

  for (unsigned char ch : text)
  {
    if (std::isalnum(ch) || ch == '#')
    {
      currentToken.push_back(static_cast<char>(std::tolower(ch)));
    }
    else
    {
      flushToken();
    }
  }

  flushToken();

  const std::vector<std::string> roots = {
    "c#", "db", "d#", "eb", "f#", "gb", "g#", "ab", "a#", "bb", "c", "d", "e", "f", "g", "a", "b",
  };

  auto parseModeSuffix = [](const std::string& suffix) -> const char* {
    if (suffix == "m" || suffix == "min" || suffix == "minor")
    {
      return " minor";
    }

    if (suffix == "maj" || suffix == "major")
    {
      return " major";
    }

    return nullptr;
  };

  for (size_t index = 0; index < tokens.size(); ++index)
  {
    const std::string& token = tokens[index];

    for (const std::string& root : roots)
    {
      if (token.rfind(root, 0) != 0)
      {
        continue;
      }

      const std::string suffix = token.substr(root.size());
      const char* normalizedMode = parseModeSuffix(suffix);

      if (!normalizedMode && suffix.empty() && index + 1 < tokens.size())
      {
        normalizedMode = parseModeSuffix(tokens[index + 1]);
      }

      if (!normalizedMode)
      {
        continue;
      }

      std::string formattedRoot = root;
      formattedRoot[0] = static_cast<char>(std::toupper(formattedRoot[0]));
      return formattedRoot + normalizedMode;
    }
  }

  return {};
}

std::string InferKeyFromHistogram(
  const std::array<int, 12>& histogram,
  int noteCount,
  const std::string& fallbackText)
{
  if (noteCount <= 0)
  {
    const std::string fallbackKey = InferKeyFromName(fallbackText);
    return fallbackKey.empty() ? "Unknown" : fallbackKey;
  }

  static const std::array<double, 12> kMajorProfile = {
    6.35, 2.23, 3.48, 2.33, 4.38, 4.09, 2.52, 5.19, 2.39, 3.66, 2.29, 2.88,
  };
  static const std::array<double, 12> kMinorProfile = {
    6.33, 2.68, 3.52, 5.38, 2.60, 3.53, 2.54, 4.75, 3.98, 2.69, 3.34, 3.17,
  };
  static const std::array<const char*, 12> kNoteNames = {
    "C", "C#", "D", "Eb", "E", "F", "F#", "G", "Ab", "A", "Bb", "B",
  };

  double bestScore = -1.0;
  int bestTonic = 0;
  bool bestIsMinor = false;

  for (int tonic = 0; tonic < 12; ++tonic)
  {
    double majorScore = 0.0;
    double minorScore = 0.0;

    for (int index = 0; index < 12; ++index)
    {
      majorScore += histogram[(tonic + index) % 12] * kMajorProfile[index];
      minorScore += histogram[(tonic + index) % 12] * kMinorProfile[index];
    }

    if (majorScore > bestScore)
    {
      bestScore = majorScore;
      bestTonic = tonic;
      bestIsMinor = false;
    }

    if (minorScore > bestScore)
    {
      bestScore = minorScore;
      bestTonic = tonic;
      bestIsMinor = true;
    }
  }

  std::string key = kNoteNames[bestTonic];
  key += bestIsMinor ? " minor" : " major";
  return key;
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

  return {};
}

ReaProject* ReadCurrentProject(std::string* projectPathOut = nullptr)
{
  char buffer[4096] = {};

  if (!EnumProjects)
  {
    if (projectPathOut)
    {
      projectPathOut->clear();
    }
    return nullptr;
  }

  ReaProject* project = EnumProjects(-1, buffer, static_cast<int>(sizeof(buffer)));
  if (projectPathOut)
  {
    *projectPathOut = buffer;
  }
  return project;
}

bool ReadProjectInfoString(ReaProject* project, const char* descriptor, std::string& value)
{
  if (!GetSetProjectInfo_String || !descriptor || !descriptor[0])
  {
    return false;
  }

  std::vector<char> buffer(32768, '\0');
  if (!GetSetProjectInfo_String(project, descriptor, buffer.data(), false))
  {
    return false;
  }

  value = buffer.data();
  return true;
}

bool WriteProjectInfoString(ReaProject* project, const char* descriptor, const std::string& value)
{
  if (!GetSetProjectInfo_String || !descriptor || !descriptor[0])
  {
    return false;
  }

  std::vector<char> buffer(value.begin(), value.end());
  buffer.push_back('\0');
  return GetSetProjectInfo_String(project, descriptor, buffer.data(), true);
}

double ReadProjectInfoDouble(ReaProject* project, const char* descriptor, double fallback = 0.0)
{
  if (!GetSetProjectInfo || !descriptor || !descriptor[0])
  {
    return fallback;
  }

  return GetSetProjectInfo(project, descriptor, 0.0, false);
}

void WriteProjectInfoDouble(ReaProject* project, const char* descriptor, double value)
{
  if (!GetSetProjectInfo || !descriptor || !descriptor[0])
  {
    return;
  }

  GetSetProjectInfo(project, descriptor, value, true);
}

double ReadPersistedSeconds(const std::string& projectId)
{
  return ReadPersistedProjectTimeMetrics(projectId).openSeconds;
}

std::string ReadPersistedLastSeen(const std::string& projectId)
{
  const PersistedProjectTimeMetrics metrics = BuildEffectiveProjectTimeMetrics(projectId);
  return metrics.lastSeenEpoch > 0 ? FormatIsoTime(metrics.lastSeenEpoch) : std::string();
}

int ReadPersistedRating(const std::string& projectId)
{
  if (!GetExtState)
  {
    return 0;
  }

  const char* rawValue = GetExtState(kProjectRatingsExtSection, projectId.c_str());
  if (!rawValue || !rawValue[0])
  {
    return 0;
  }

  const int rating = static_cast<int>(std::strtol(rawValue, nullptr, 10));
  return std::clamp(rating, 0, 5);
}

void FlushTelemetry(bool force)
{
  if (!SetExtState || !GetExtState)
  {
    g_telemetry.pendingByProject.clear();
    return;
  }

  const double now = ReadPreciseNow();
  if (!force && (now - g_telemetry.lastFlushAt) < kTelemetryFlushSeconds)
  {
    return;
  }

  for (auto iterator = g_telemetry.pendingByProject.begin(); iterator != g_telemetry.pendingByProject.end();)
  {
    PendingProjectTelemetry& pending = iterator->second;
    const bool shouldKeepPending =
      !force &&
      pending.openSeconds < 0.5 &&
      pending.activeSeconds < 0.5 &&
      pending.lastSeenEpoch <= 0;

    if (shouldKeepPending)
    {
      ++iterator;
      continue;
    }

    const PersistedProjectTimeMetrics persistedMetrics = ReadPersistedProjectTimeMetrics(iterator->first);
    const double nextOpenSeconds = persistedMetrics.openSeconds + pending.openSeconds;
    const double nextActiveSeconds = persistedMetrics.activeSeconds + pending.activeSeconds;

    if (pending.openSeconds > 0.0 || force)
    {
      char buffer[64];
      snprintf(buffer, sizeof(buffer), "%.3f", nextOpenSeconds);
      SetExtState(kProjectOpenTimeExtSection, iterator->first.c_str(), buffer, true);
    }

    if (pending.activeSeconds > 0.0 || force)
    {
      char buffer[64];
      snprintf(buffer, sizeof(buffer), "%.3f", nextActiveSeconds);
      SetExtState(kProjectActiveTimeExtSection, iterator->first.c_str(), buffer, true);
    }

    const std::time_t nextLastSeenEpoch = std::max(persistedMetrics.lastSeenEpoch, pending.lastSeenEpoch);
    if (nextLastSeenEpoch > 0)
    {
      const std::string epoch = std::to_string(static_cast<long long>(nextLastSeenEpoch));
      SetExtState(kProjectLastSeenExtSection, iterator->first.c_str(), epoch.c_str(), true);
    }

    iterator = g_telemetry.pendingByProject.erase(iterator);
  }

  g_telemetry.lastFlushAt = now;
  WriteProjectTimeExportFile();
}

bool PathEqualsNormalized(const std::string& left, const std::string& right)
{
  return NormalizePathForId(left) == NormalizePathForId(right);
}

double ComputeProjectItemExtent(ReaProject* project)
{
  if (!CountMediaItems || !GetMediaItem || !GetMediaItemInfo_Value)
  {
    return 0.0;
  }

  const int itemCount = CountMediaItems(project);
  double extent = 0.0;

  for (int index = 0; index < itemCount; ++index)
  {
    MediaItem* item = GetMediaItem(project, index);
    if (!item)
    {
      continue;
    }

    const double position = GetMediaItemInfo_Value(item, "D_POSITION");
    const double length = GetMediaItemInfo_Value(item, "D_LENGTH");
    if (length <= 0.0)
    {
      continue;
    }

    extent = std::max(extent, position + length);
  }

  return extent;
}

double ReadEffectiveProjectLength(ReaProject* project)
{
  double projectLength = 0.0;

  if (GetProjectLength)
  {
    projectLength = GetProjectLength(project);
  }

  return std::max(projectLength, ComputeProjectItemExtent(project));
}

PreviewSection ClampPreviewSection(double desiredStartSeconds, double projectLengthSeconds)
{
  const double effectiveProjectLength = std::max(projectLengthSeconds, 0.0);
  const double durationSeconds = effectiveProjectLength > 0.0
    ? std::min(kPreviewRenderDurationSeconds, effectiveProjectLength)
    : kPreviewRenderDurationSeconds;
  const double maxStartSeconds = std::max(0.0, effectiveProjectLength - durationSeconds);
  const double startSeconds = std::clamp(desiredStartSeconds, 0.0, maxStartSeconds);
  const double endSeconds = effectiveProjectLength > 0.0
    ? std::min(effectiveProjectLength, startSeconds + durationSeconds)
    : (startSeconds + durationSeconds);

  return PreviewSection{ endSeconds, startSeconds };
}

int ScorePreviewMarkerName(const std::string& markerName)
{
  const std::string loweredName = ToLower(markerName);
  if (loweredName.empty())
  {
    return 0;
  }

  struct KeywordScore {
    const char* keyword;
    int score;
  };

  static const KeywordScore keywordScores[] = {
    { "chorus", 600 },
    { "hook", 560 },
    { "drop", 540 },
    { "main", 500 },
    { "theme", 480 },
    { "climax", 440 },
    { "payoff", 420 },
    { "riff", 390 },
    { "lead", 360 },
    { "verse", 260 },
    { "bridge", 220 },
    { "build", 210 },
  };

  int bestScore = 0;
  for (const KeywordScore& entry : keywordScores)
  {
    if (loweredName.find(entry.keyword) != std::string::npos)
    {
      bestScore = std::max(bestScore, entry.score);
    }
  }

  return bestScore;
}

std::optional<PreviewSection> FindMarkerPreviewSection(ReaProject* project, double projectLengthSeconds)
{
  if (!EnumProjectMarkers3)
  {
    return std::nullopt;
  }

  int bestScore = 0;
  double bestStartSeconds = 0.0;

  for (int index = 0;; ++index)
  {
    bool isRegion = false;
    double markerPosition = 0.0;
    double regionEnd = 0.0;
    const char* markerName = nullptr;
    int markerNumber = 0;
    int markerColor = 0;

    const int result = EnumProjectMarkers3(
      project,
      index,
      &isRegion,
      &markerPosition,
      &regionEnd,
      &markerName,
      &markerNumber,
      &markerColor);
    if (result <= 0)
    {
      break;
    }

    const int markerScore = ScorePreviewMarkerName(markerName ? markerName : "");
    if (markerScore <= 0)
    {
      continue;
    }

    double candidateStartSeconds = markerPosition;
    if (isRegion && regionEnd > markerPosition)
    {
      const double regionLength = regionEnd - markerPosition;
      if (regionLength > kPreviewRenderDurationSeconds)
      {
        candidateStartSeconds = markerPosition + std::min(1.0, regionLength * 0.1);
      }
    }

    if (markerScore > bestScore)
    {
      bestScore = markerScore;
      bestStartSeconds = candidateStartSeconds;
    }
  }

  if (bestScore <= 0)
  {
    return std::nullopt;
  }

  return ClampPreviewSection(bestStartSeconds, projectLengthSeconds);
}

std::optional<PreviewSection> FindDensePreviewSection(ReaProject* project, double projectLengthSeconds)
{
  if (!CountMediaItems || !GetMediaItem || !GetMediaItemInfo_Value)
  {
    return std::nullopt;
  }

  const int itemCount = CountMediaItems(project);
  if (itemCount <= 0)
  {
    return std::nullopt;
  }

  struct MediaSpan {
    double startSeconds = 0.0;
    double endSeconds = 0.0;
  };

  std::vector<MediaSpan> spans;
  std::vector<double> candidateStarts;
  spans.reserve(static_cast<size_t>(itemCount));
  candidateStarts.reserve(static_cast<size_t>(itemCount) * 2 + 2);
  candidateStarts.push_back(0.0);

  for (int index = 0; index < itemCount; ++index)
  {
    MediaItem* item = GetMediaItem(project, index);
    if (!item)
    {
      continue;
    }

    const double position = GetMediaItemInfo_Value(item, "D_POSITION");
    const double length = GetMediaItemInfo_Value(item, "D_LENGTH");
    if (length <= 0.0)
    {
      continue;
    }

    spans.push_back(MediaSpan{ position, position + length });
    candidateStarts.push_back(position);
    candidateStarts.push_back(std::max(0.0, position + length - kPreviewRenderDurationSeconds));
  }

  if (spans.empty())
  {
    return std::nullopt;
  }

  double maxSpanEndSeconds = 0.0;
  for (const MediaSpan& span : spans)
  {
    maxSpanEndSeconds = std::max(maxSpanEndSeconds, span.endSeconds);
  }

  const double effectiveProjectLength = std::max(projectLengthSeconds, maxSpanEndSeconds);
  const double durationSeconds = effectiveProjectLength > 0.0
    ? std::min(kPreviewRenderDurationSeconds, effectiveProjectLength)
    : kPreviewRenderDurationSeconds;
  const double maxStartSeconds = std::max(0.0, effectiveProjectLength - durationSeconds);
  double bestScore = -1.0;
  double bestStartSeconds = 0.0;

  for (double candidateStartSeconds : candidateStarts)
  {
    const double clampedStartSeconds = std::clamp(candidateStartSeconds, 0.0, maxStartSeconds);
    const double candidateEndSeconds = clampedStartSeconds + durationSeconds;
    double score = 0.0;

    for (const MediaSpan& span : spans)
    {
      const double overlapStart = std::max(span.startSeconds, clampedStartSeconds);
      const double overlapEnd = std::min(span.endSeconds, candidateEndSeconds);
      if (overlapEnd > overlapStart)
      {
        score += overlapEnd - overlapStart;
      }
    }

    if (score > bestScore)
    {
      bestScore = score;
      bestStartSeconds = clampedStartSeconds;
    }
  }

  if (bestScore <= 0.0)
  {
    return std::nullopt;
  }

  return ClampPreviewSection(bestStartSeconds, effectiveProjectLength);
}

PreviewSection ChoosePreviewSection(ReaProject* project)
{
  const double projectLengthSeconds = ReadEffectiveProjectLength(project);
  if (projectLengthSeconds < kPreviewRenderMinimumProjectLengthSeconds)
  {
    return PreviewSection{};
  }

  if (const std::optional<PreviewSection> markerSection = FindMarkerPreviewSection(project, projectLengthSeconds))
  {
    return *markerSection;
  }

  if (const std::optional<PreviewSection> denseSection = FindDensePreviewSection(project, projectLengthSeconds))
  {
    return *denseSection;
  }

  return ClampPreviewSection(
    std::max(0.0, (projectLengthSeconds - kPreviewRenderDurationSeconds) * 0.5),
    projectLengthSeconds);
}

bool CapturePreviewRenderSettings(ReaProject* project, PreviewRenderSettingsSnapshot& snapshot)
{
  snapshot.addToProject = ReadProjectInfoDouble(project, "RENDER_ADDTOPROJ");
  snapshot.boundsFlag = ReadProjectInfoDouble(project, "RENDER_BOUNDSFLAG");
  snapshot.endPos = ReadProjectInfoDouble(project, "RENDER_ENDPOS");
  snapshot.settings = ReadProjectInfoDouble(project, "RENDER_SETTINGS");
  snapshot.startPos = ReadProjectInfoDouble(project, "RENDER_STARTPOS");
  snapshot.tailFlag = ReadProjectInfoDouble(project, "RENDER_TAILFLAG");
  snapshot.tailMs = ReadProjectInfoDouble(project, "RENDER_TAILMS");
  ReadProjectInfoString(project, "RENDER_FILE", snapshot.directory);
  ReadProjectInfoString(project, "RENDER_FORMAT", snapshot.format);
  ReadProjectInfoString(project, "RENDER_FORMAT2", snapshot.format2);
  ReadProjectInfoString(project, "RENDER_PATTERN", snapshot.pattern);
  return true;
}

void RestorePreviewRenderSettings(ReaProject* project, const PreviewRenderSettingsSnapshot& snapshot)
{
  WriteProjectInfoDouble(project, "RENDER_ADDTOPROJ", snapshot.addToProject);
  WriteProjectInfoDouble(project, "RENDER_BOUNDSFLAG", snapshot.boundsFlag);
  WriteProjectInfoDouble(project, "RENDER_ENDPOS", snapshot.endPos);
  WriteProjectInfoDouble(project, "RENDER_SETTINGS", snapshot.settings);
  WriteProjectInfoDouble(project, "RENDER_STARTPOS", snapshot.startPos);
  WriteProjectInfoDouble(project, "RENDER_TAILFLAG", snapshot.tailFlag);
  WriteProjectInfoDouble(project, "RENDER_TAILMS", snapshot.tailMs);
  WriteProjectInfoString(project, "RENDER_FILE", snapshot.directory);
  WriteProjectInfoString(project, "RENDER_FORMAT", snapshot.format);
  WriteProjectInfoString(project, "RENDER_FORMAT2", snapshot.format2);
  WriteProjectInfoString(project, "RENDER_PATTERN", snapshot.pattern);
}

std::string GetFirstRenderTarget(const std::string& renderTargets)
{
  const size_t delimiter = renderTargets.find(';');
  return Trim(delimiter == std::string::npos ? renderTargets : renderTargets.substr(0, delimiter));
}

bool IsPreviewCacheCurrent(const std::string& projectId, const std::string& projectPath)
{
  if (projectId.empty() || projectPath.empty())
  {
    return false;
  }

  const fs::path previewPath = GetPreviewCacheFilePathFs(projectId);
  if (previewPath.empty())
  {
    return false;
  }

  const fs::path projectFilePath = MakeFsPath(projectPath);
  std::error_code error;
  const bool previewExists = fs::exists(previewPath, error) && fs::is_regular_file(previewPath, error);
  if (!previewExists)
  {
    return false;
  }

  error.clear();
  const bool projectExists = fs::exists(projectFilePath, error) && fs::is_regular_file(projectFilePath, error);
  if (!projectExists)
  {
    return false;
  }

  error.clear();
  const fs::file_time_type previewWriteTime = fs::last_write_time(previewPath, error);
  if (error)
  {
    return false;
  }

  error.clear();
  const fs::file_time_type projectWriteTime = fs::last_write_time(projectFilePath, error);
  if (error)
  {
    return false;
  }

  return previewWriteTime >= projectWriteTime;
}

std::string GetPreviewCacheSourcePath(const std::string& projectId, const std::string& projectPath)
{
  if (!IsPreviewCacheCurrent(projectId, projectPath))
  {
    return {};
  }

  return PathToUtf8(GetPreviewCacheFilePathFs(projectId));
}

void QueueCurrentProjectPreviewRender()
{
  if (!g_previewRender.autorenderEnabled ||
      g_previewRender.currentProjectId.empty() ||
      g_previewRender.currentProjectPath.empty())
  {
    return;
  }

  if (IsPreviewCacheCurrent(g_previewRender.currentProjectId, g_previewRender.currentProjectPath))
  {
    g_previewRender.pendingCurrentProjectScan = false;
    g_previewRender.renderPending = false;
    g_previewRender.pendingProjectId.clear();
    g_previewRender.pendingProjectPath.clear();
    return;
  }

  g_previewRender.pendingCurrentProjectScan = false;
  g_previewRender.renderPending = true;
  g_previewRender.pendingProjectId = g_previewRender.currentProjectId;
  g_previewRender.pendingProjectPath = g_previewRender.currentProjectPath;
}

bool RenderPreviewCacheNow(const std::string& projectId, const std::string& projectPath, std::string& errorMessage)
{
  std::string currentProjectPath;
  ReaProject* project = ReadCurrentProject(&currentProjectPath);
  if (!project || !PathEqualsNormalized(currentProjectPath, projectPath))
  {
    errorMessage = "Current project changed before preview render started.";
    return false;
  }

  const PreviewSection previewSection = ChoosePreviewSection(project);
  if (previewSection.endSeconds <= previewSection.startSeconds)
  {
    errorMessage = "Project is too short to build a preview cache.";
    return false;
  }

  const fs::path previewPath = GetPreviewCacheFilePathFs(projectId);
  if (previewPath.empty())
  {
    errorMessage = "Preview cache directory is unavailable because REAPER resource path is missing.";
    return false;
  }

  std::error_code fsError;
  fs::create_directories(previewPath.parent_path(), fsError);
  if (fsError)
  {
    errorMessage = "Could not create preview cache directory.";
    return false;
  }

  const bool wasDirtyBeforeRender = IsProjectDirty ? IsProjectDirty(project) != 0 : false;
  PreviewRenderSettingsSnapshot renderSettingsSnapshot;
  CapturePreviewRenderSettings(project, renderSettingsSnapshot);

  bool restoreNeeded = true;
  auto restoreRenderSettings = [&]() {
    if (!restoreNeeded)
    {
      return;
    }

    RestorePreviewRenderSettings(project, renderSettingsSnapshot);
    restoreNeeded = false;

    if (!wasDirtyBeforeRender && Main_SaveProjectEx && IsProjectDirty && IsProjectDirty(project) != 0)
    {
      Main_SaveProjectEx(project, nullptr, 0);
    }
  };

  std::string renderTargetPath;

  WriteProjectInfoString(project, "RENDER_FILE", PathToUtf8(previewPath.parent_path()));
  WriteProjectInfoString(project, "RENDER_FORMAT", kPreviewOggRenderFormat);
  WriteProjectInfoString(project, "RENDER_FORMAT2", "");
  WriteProjectInfoString(project, "RENDER_PATTERN", projectId);
  WriteProjectInfoDouble(project, "RENDER_SETTINGS", 0.0);
  WriteProjectInfoDouble(project, "RENDER_BOUNDSFLAG", 0.0);
  WriteProjectInfoDouble(project, "RENDER_STARTPOS", previewSection.startSeconds);
  WriteProjectInfoDouble(project, "RENDER_ENDPOS", previewSection.endSeconds);
  WriteProjectInfoDouble(project, "RENDER_ADDTOPROJ", 0.0);
  WriteProjectInfoDouble(project, "RENDER_TAILFLAG", 0.0);
  WriteProjectInfoDouble(project, "RENDER_TAILMS", 0.0);

  std::string renderTargets;
  if (ReadProjectInfoString(project, "RENDER_TARGETS", renderTargets))
  {
    renderTargetPath = GetFirstRenderTarget(renderTargets);
  }
  if (renderTargetPath.empty())
  {
    renderTargetPath = PathToUtf8(previewPath);
  }

  if (Main_OnCommandEx)
  {
    Main_OnCommandEx(kRenderProjectMostRecentSettingsCommandId, 0, project);
  }
  else if (Main_OnCommand)
  {
    Main_OnCommand(kRenderProjectMostRecentSettingsCommandId, 0);
  }
  else
  {
    restoreRenderSettings();
    errorMessage = "REAPER render command API is unavailable.";
    return false;
  }

  restoreRenderSettings();

  const fs::path resolvedRenderTarget = MakeFsPath(renderTargetPath);
  fsError.clear();
  if (!fs::exists(resolvedRenderTarget, fsError) || !fs::is_regular_file(resolvedRenderTarget, fsError))
  {
    errorMessage = "REAPER did not produce the expected preview cache file.";
    return false;
  }

  return true;
}

void ProcessPendingPreviewRender()
{
  if (!g_previewRender.autorenderEnabled ||
      g_previewRender.renderInProgress ||
      !g_previewRender.renderPending ||
      g_previewRender.pendingProjectId.empty() ||
      g_previewRender.pendingProjectPath.empty() ||
      !PathEqualsNormalized(g_previewRender.pendingProjectPath, g_previewRender.currentProjectPath))
  {
    return;
  }

  if (g_previewRender.currentProjectDirty)
  {
    return;
  }

  g_previewRender.renderInProgress = true;
  g_previewRender.renderingProjectId = g_previewRender.pendingProjectId;

  std::string errorMessage;
  const bool rendered = RenderPreviewCacheNow(
    g_previewRender.pendingProjectId,
    g_previewRender.pendingProjectPath,
    errorMessage);

  g_previewRender.renderInProgress = false;
  g_previewRender.renderingProjectId.clear();

  if (rendered)
  {
    g_previewRender.lastError.clear();
  }
  else
  {
    g_previewRender.lastError = errorMessage;
    LogF("Preview autorender failed: %s", errorMessage.c_str());
  }

  g_previewRender.renderPending = false;
  g_previewRender.pendingProjectId.clear();
  g_previewRender.pendingProjectPath.clear();
}

ParsedProjectFile ParseRppFile(const fs::path& path)
{
  ParsedProjectFile parsed;
  parsed.path = PathToUtf8(path);
  parsed.title = PathToUtf8(path.stem());

  try
  {
    parsed.createdAt = FileTimeToIso(fs::last_write_time(path));
  }
  catch (...)
  {
    parsed.createdAt = FormatIsoNow();
  }

  std::string contents;
  if (!ReadFileText(path, contents))
  {
    return parsed;
  }

  parsed.lines = SplitLines(contents);
  std::vector<std::string> chunkStack;
  struct ItemBounds {
    double lengthSeconds = -1.0;
    double positionSeconds = -1.0;
  };
  std::vector<ItemBounds> itemStack;

  for (const std::string& rawLine : parsed.lines)
  {
    const std::string line = Trim(rawLine);
    if (line.empty())
    {
      continue;
    }

    if (line == ">")
    {
      if (!chunkStack.empty() && chunkStack.back() == "ITEM" && !itemStack.empty())
      {
        const ItemBounds& itemBounds = itemStack.back();
        if (itemBounds.positionSeconds >= 0.0 && itemBounds.lengthSeconds > 0.0)
        {
          parsed.arrangementStartSeconds = std::min(parsed.arrangementStartSeconds, itemBounds.positionSeconds);
          parsed.arrangementEndSeconds = std::max(
            parsed.arrangementEndSeconds,
            itemBounds.positionSeconds + itemBounds.lengthSeconds);
        }
        itemStack.pop_back();
      }

      if (!chunkStack.empty())
      {
        chunkStack.pop_back();
      }
      continue;
    }

    if (line[0] == '<')
    {
      std::string chunkName = ToUpper(FirstWord(line.substr(1)));

      if (chunkName == "SOURCE" && line.find("MIDI") != std::string::npos)
      {
        chunkName = "SOURCE_MIDI";
      }

      chunkStack.push_back(chunkName);

      if (chunkName == "TRACK")
      {
        parsed.trackCount += 1;
      }

      if (chunkName == "ITEM")
      {
        parsed.itemCount += 1;
        itemStack.push_back(ItemBounds{});
      }

      if (chunkName == "TAKE")
      {
        parsed.takeCount += 1;
      }

      if (chunkName == "SOURCE")
      {
        parsed.audioSourceCount += 1;
      }

      if (chunkName == "SOURCE_MIDI")
      {
        parsed.midiSourceCount += 1;
      }

      if (IsPluginChunkName(chunkName))
      {
        parsed.pluginCount += 1;
        const std::string pluginName = ExtractPluginNameFromChunkLine(line);
        if (!pluginName.empty())
        {
          parsed.pluginNames.push_back(pluginName);
        }
      }

      continue;
    }

    const std::string command = ToUpper(FirstWord(line));
    const std::string currentChunk = chunkStack.empty() ? std::string() : chunkStack.back();

    if (command == "TEMPO" && parsed.bpm <= 0.0)
    {
      std::istringstream stream(line);
      std::string ignored;
      double bpm = 0.0;
      stream >> ignored >> bpm;
      if (bpm > 0.0)
      {
        parsed.bpm = bpm;
      }
      continue;
    }

    if (currentChunk == "TRACK" && command == "NAME")
    {
      const std::string trackName = ExtractQuotedValue(line);
      if (!trackName.empty())
      {
        parsed.trackNames.push_back(trackName);
      }
      continue;
    }

    if (currentChunk == "TRACK" && command == "FREEZE")
    {
      parsed.frozenTrackCount += 1;
      continue;
    }

    if (currentChunk == "ITEM" && command == "POSITION" && !itemStack.empty())
    {
      if (const std::optional<double> positionSeconds = ParseLeadingDoubleValue(line))
      {
        itemStack.back().positionSeconds = *positionSeconds;
      }
      continue;
    }

    if (currentChunk == "ITEM" && command == "LENGTH" && !itemStack.empty())
    {
      if (const std::optional<double> lengthSeconds = ParseLeadingDoubleValue(line))
      {
        itemStack.back().lengthSeconds = *lengthSeconds;
      }
      continue;
    }

    if ((currentChunk == "FXCHAIN" || currentChunk == "TRACK") && IsPluginChunkName(command))
    {
      const std::string pluginName = ExtractPluginNameFromChunkLine(line);
      parsed.pluginCount += 1;
      if (!pluginName.empty())
      {
        parsed.pluginNames.push_back(pluginName);
      }
      continue;
    }

    if (command == "MARKER" || command == "REGION")
    {
      parsed.markerCount += 1;
      const std::string markerName = ExtractQuotedValue(line);
      if (!markerName.empty())
      {
        parsed.markerNames.push_back(markerName);
      }
      continue;
    }

    if ((currentChunk == "SOURCE" || currentChunk == "SOURCE_MIDI") && command == "FILE")
    {
      const std::string sourceFileName = ExtractQuotedValue(line);
      if (!sourceFileName.empty())
      {
        parsed.sourceFileNames.push_back(sourceFileName);
      }
      continue;
    }

    if (!currentChunk.empty() && currentChunk == "SOURCE_MIDI" && std::toupper(static_cast<unsigned char>(command[0])) == 'E')
    {
      std::istringstream stream(line);
      std::string eventToken;
      std::string deltaToken;
      std::string statusToken;
      std::string noteToken;
      std::string velocityToken;

      stream >> eventToken >> deltaToken >> statusToken >> noteToken >> velocityToken;

      int status = 0;
      int note = 0;
      int velocity = 0;
      if (!ParseHexByte(statusToken, status) || !ParseHexByte(noteToken, note) || !ParseHexByte(velocityToken, velocity))
      {
        continue;
      }

      if (((status >> 4) & 0x0F) == 0x09 && velocity > 0)
      {
        parsed.pitchClassHistogram[std::clamp(note, 0, 127) % 12] += 1;
        parsed.noteEventCount += 1;
      }
    }
  }

  if (parsed.arrangementStartSeconds != std::numeric_limits<double>::max() &&
      parsed.arrangementEndSeconds > parsed.arrangementStartSeconds)
  {
    parsed.arrangementDurationSeconds = parsed.arrangementEndSeconds - parsed.arrangementStartSeconds;
  }
  else
  {
    parsed.arrangementStartSeconds = 0.0;
    parsed.arrangementEndSeconds = 0.0;
    parsed.arrangementDurationSeconds = 0.0;
  }

  const std::string keyFallback = parsed.title + " " + parsed.path;
  parsed.keySignature = InferKeyFromHistogram(parsed.pitchClassHistogram, parsed.noteEventCount, keyFallback);

  return parsed;
}

VersionDiffSummary BuildVersionDiff(const ParsedProjectFile& currentFile, const ParsedProjectFile& comparedFile)
{
  VersionDiffSummary diff;

  auto countUniqueDelta = [](const std::vector<std::string>& left, const std::vector<std::string>& right) {
    std::unordered_map<std::string, int> rightCounts;
    for (const std::string& entry : right)
    {
      rightCounts[ToLower(entry)] += 1;
    }

    int count = 0;
    for (const std::string& entry : left)
    {
      const std::string normalizedEntry = ToLower(entry);
      auto iterator = rightCounts.find(normalizedEntry);
      if (iterator != rightCounts.end() && iterator->second > 0)
      {
        iterator->second -= 1;
        continue;
      }

      count += 1;
    }

    return count;
  };

  diff.addedTracks = countUniqueDelta(currentFile.trackNames, comparedFile.trackNames);
  diff.removedTracks = countUniqueDelta(comparedFile.trackNames, currentFile.trackNames);
  diff.fxTouched = countUniqueDelta(currentFile.pluginNames, comparedFile.pluginNames) +
    countUniqueDelta(comparedFile.pluginNames, currentFile.pluginNames);
  diff.markersTouched = countUniqueDelta(currentFile.markerNames, comparedFile.markerNames) +
    countUniqueDelta(comparedFile.markerNames, currentFile.markerNames);
  diff.tempoShift = static_cast<int>(std::lround(currentFile.bpm - comparedFile.bpm));

  std::ostringstream summary;
  summary << diff.addedTracks << " track(s) added, "
          << diff.removedTracks << " removed, "
          << diff.fxTouched << " FX change(s), "
          << diff.markersTouched << " marker change(s)";
  if (diff.tempoShift != 0)
  {
    summary << ", tempo " << (diff.tempoShift > 0 ? "+" : "") << diff.tempoShift << " BPM";
  }

  diff.summary = summary.str();
  return diff;
}

std::vector<int> BuildWaveform(uint64_t seed)
{
  std::vector<int> waveform;
  waveform.reserve(12);
  uint64_t value = seed;

  for (int index = 0; index < 12; ++index)
  {
    value ^= value << 13;
    value ^= value >> 7;
    value ^= value << 17;
    waveform.push_back(24 + static_cast<int>(value % 60));
  }

  return waveform;
}

std::string BuildWaveformJson(uint64_t seed)
{
  const std::vector<int> waveform = BuildWaveform(seed);
  std::string json = "[";

  for (size_t index = 0; index < waveform.size(); ++index)
  {
    if (index > 0)
    {
      json += ",";
    }

    json += std::to_string(waveform[index]);
  }

  json += "]";
  return json;
}

std::string BuildPaletteJson(uint64_t seed)
{
  const int accentR = 48 + static_cast<int>((seed >> 8) % 120);
  const int accentG = 96 + static_cast<int>((seed >> 16) % 100);
  const int accentB = 160 + static_cast<int>((seed >> 24) % 80);
  const int glowR = std::min(255, accentR + 42);
  const int glowG = std::min(255, accentG + 36);
  const int glowB = std::min(255, accentB + 28);

  char accentBuffer[16];
  char glowBuffer[16];
  snprintf(accentBuffer, sizeof(accentBuffer), "#%02x%02x%02x", accentR, accentG, accentB);
  snprintf(glowBuffer, sizeof(glowBuffer), "#%02x%02x%02x", glowR, glowG, glowB);

  return
    std::string("{\"accent\":") + JsonString(accentBuffer) +
    ",\"glow\":" + JsonString(glowBuffer) +
    ",\"surface\":\"rgba(31, 34, 42, 0.96)\"}";
}

std::string ComputeProjectPreviewStatus(
  const std::string& projectId,
  const std::string& projectPath,
  bool previewReady)
{
  if (previewReady)
  {
    return "Ready";
  }

  const bool isCurrentProject =
    !projectId.empty() &&
    projectId == g_previewRender.currentProjectId &&
    PathEqualsNormalized(projectPath, g_previewRender.currentProjectPath);
  const bool previewQueued =
    isCurrentProject &&
    g_previewRender.autorenderEnabled &&
    (g_previewRender.pendingCurrentProjectScan ||
     g_previewRender.renderPending ||
     g_previewRender.renderInProgress ||
     g_previewRender.currentProjectDirty);

  return previewQueued ? "Queued" : "Missing";
}

std::string BuildPreviewJson(
  const ParsedProjectFile& parsed,
  uint64_t seed,
  const std::string& previewSourcePath)
{
  const int bpm = parsed.bpm > 0.0 ? static_cast<int>(std::lround(parsed.bpm)) : 120;
  const char* texture = nullptr;
  switch (seed % 4)
  {
    case 0: texture = "Glass"; break;
    case 1: texture = "Punch"; break;
    case 2: texture = "Dust"; break;
    default: texture = "Glide"; break;
  }

  const char* energy = "low";
  if (parsed.trackCount >= 24 || parsed.pluginCount >= 32)
  {
    energy = "high";
  }
  else if (parsed.trackCount >= 8 || parsed.pluginCount >= 12)
  {
    energy = "medium";
  }

  return
    std::string("{\"bpm\":") + std::to_string(bpm) +
    ",\"durationSeconds\":" + std::to_string(static_cast<int>(kPreviewRenderDurationSeconds)) +
    ",\"energy\":" + JsonString(energy) +
    ",\"keySignature\":" + JsonString(parsed.keySignature.empty() ? "Unknown" : parsed.keySignature) +
    ",\"seed\":" + std::to_string(static_cast<int>((seed % 23) + 1)) +
    ",\"source\":" + JsonString(previewSourcePath) +
    ",\"texture\":" + JsonString(texture) +
    "}";
}

std::vector<std::string> BuildRelativeSegments(const fs::path& rootPath, const fs::path& projectPath)
{
  std::vector<std::string> segments;

  try
  {
    fs::path relativePath = fs::relative(projectPath.parent_path(), rootPath);

    for (const auto& part : relativePath)
    {
      const std::string token = PathToUtf8(part);
      if (!token.empty() && token != ".")
      {
        segments.push_back(token);
      }
    }
  }
  catch (...)
  {
    const std::string parentLeaf = PathToUtf8(projectPath.parent_path().filename());
    if (!parentLeaf.empty())
    {
      segments.push_back(parentLeaf);
    }
  }

  return segments;
}

std::string BuildProjectStage(const std::string& projectPath)
{
  const std::string lowered = ToLower(projectPath);

  if (lowered.find("release") != std::string::npos || lowered.find("master") != std::string::npos)
  {
    return "Released";
  }

  if (lowered.find("bounce") != std::string::npos || lowered.find("render") != std::string::npos || lowered.find("print") != std::string::npos)
  {
    return "Needs bounce";
  }

  if (lowered.find("review") != std::string::npos || lowered.find("client") != std::string::npos || lowered.find("feedback") != std::string::npos)
  {
    return "Client review";
  }

  return "Tracking";
}

std::vector<std::string> TokenizeTrackLabel(const std::string& value)
{
  std::vector<std::string> tokens;
  std::string current;

  auto flushCurrent = [&]() {
    if (!current.empty())
    {
      tokens.push_back(current);
      current.clear();
    }
  };

  for (unsigned char ch : value)
  {
    if (std::isalnum(ch))
    {
      current.push_back(static_cast<char>(std::tolower(ch)));
    }
    else
    {
      flushCurrent();
    }
  }

  flushCurrent();
  return tokens;
}

std::string NormalizeTrackFamilyToken(std::string token)
{
  if (token == "gtr" || token == "gtrs" || token == "guit" || token == "guitars")
  {
    return "guitar";
  }

  if (token == "vox" || token == "voxs" || token == "voc" || token == "vocals" || token == "vocalz" || token == "vcls")
  {
    return "vocal";
  }

  if (token == "drums")
  {
    return "drum";
  }

  if (token == "synths")
  {
    return "synth";
  }

  if (token == "keys")
  {
    return "key";
  }

  return token;
}

bool IsVocalTrackName(const std::string& trackName)
{
  static const std::unordered_set<std::string> vocalTokens = {
    "adlib", "adlibs", "backvox", "backvocal", "bv", "bvox", "choir", "doublevox",
    "dub", "dubs", "hookvox", "leadvox", "vcl", "voc", "vocal", "vocals", "vox",
  };

  const std::vector<std::string> tokens = TokenizeTrackLabel(trackName);
  for (const std::string& token : tokens)
  {
    if (vocalTokens.contains(NormalizeTrackFamilyToken(token)))
    {
      return true;
    }
  }

  return false;
}

std::string DetectArrangementRoleTag(const ParsedProjectFile& parsed)
{
  for (const std::string& trackName : parsed.trackNames)
  {
    if (IsVocalTrackName(trackName))
    {
      return "Vocal";
    }
  }

  return "Instrumental";
}

std::string DetectDominantTrackFamilyTag(const ParsedProjectFile& parsed)
{
  static const std::unordered_set<std::string> stopTokens = {
    "1", "2", "3", "4", "5", "6", "7", "8", "9", "10",
    "a", "aux", "audio", "b", "bassbus", "bgv", "bus", "c", "ch", "chan", "channel",
    "comp", "cue", "d", "dbl", "double", "dry", "fx", "group", "inst", "instrumental",
    "l", "lane", "lead", "left", "midi", "mix", "mono", "print", "r", "rec", "record",
    "return", "right", "send", "side", "stem", "stems", "sub", "take", "takes", "track", "tracks",
    "vocal",
  };

  std::unordered_map<std::string, int> tokenCounts;
  for (const std::string& trackName : parsed.trackNames)
  {
    std::unordered_set<std::string> uniqueTrackTokens;
    for (const std::string& rawToken : TokenizeTrackLabel(trackName))
    {
      const std::string token = NormalizeTrackFamilyToken(rawToken);
      if (token.size() < 3 || stopTokens.contains(token))
      {
        continue;
      }

      uniqueTrackTokens.insert(token);
    }

    for (const std::string& token : uniqueTrackTokens)
    {
      tokenCounts[token] += 1;
    }
  }

  std::string bestToken;
  int bestCount = 0;
  for (const auto& [token, count] : tokenCounts)
  {
    if (count < 2)
    {
      continue;
    }

    if (count > bestCount ||
        (count == bestCount && token.size() > bestToken.size()) ||
        (count == bestCount && token.size() == bestToken.size() && token < bestToken))
    {
      bestToken = token;
      bestCount = count;
    }
  }

  if (bestToken.empty())
  {
    return {};
  }

  bestToken[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(bestToken[0])));
  return bestToken;
}

std::string FormatArrangementDurationTag(double durationSeconds)
{
  const int totalSeconds = std::max(0, static_cast<int>(std::lround(durationSeconds)));
  const int hours = totalSeconds / 3600;
  const int minutes = (totalSeconds % 3600) / 60;
  const int seconds = totalSeconds % 60;
  char buffer[32];

  if (hours > 0)
  {
    snprintf(buffer, sizeof(buffer), "%dh %02dm", hours, minutes);
  }
  else if (minutes > 0)
  {
    snprintf(buffer, sizeof(buffer), "%dm %02ds", minutes, seconds);
  }
  else
  {
    snprintf(buffer, sizeof(buffer), "%ds", seconds);
  }

  return buffer;
}

std::vector<std::string> BuildSimplifiedProjectTags(const ParsedProjectFile& parsed)
{
  std::vector<std::string> tags;
  tags.reserve(5);

  if (parsed.bpm > 0.0)
  {
    tags.push_back(std::to_string(static_cast<int>(std::lround(parsed.bpm))) + " BPM");
  }

  if (!parsed.keySignature.empty())
  {
    tags.push_back(parsed.keySignature);
  }

  tags.push_back(FormatArrangementDurationTag(parsed.arrangementDurationSeconds));
  tags.push_back(DetectArrangementRoleTag(parsed));

  const std::string dominantFamilyTag = DetectDominantTrackFamilyTag(parsed);
  if (!dominantFamilyTag.empty())
  {
    tags.push_back(dominantFamilyTag);
  }

  return tags;
}

std::string BuildVersionJson(
  const ParsedProjectFile& currentFile,
  const ParsedProjectFile& versionFile,
  const std::string& previewSourcePath,
  const std::string& projectStage,
  bool isCurrent)
{
  const VersionDiffSummary diff = BuildVersionDiff(currentFile, versionFile);
  const uint64_t seed = HashString(versionFile.path);
  const std::string fileName = PathToUtf8(fs::path(versionFile.path).filename());
  const std::string status = isCurrent
    ? (projectStage == "Released" ? "Release" : "Checkpoint")
    : "Checkpoint";
  const std::string note = isCurrent
    ? "Current .rpp project file found on disk."
    : "Backup snapshot discovered next to the current .rpp file.";

  return
    std::string("{\"createdAt\":") + JsonString(versionFile.createdAt) +
    ",\"diff\":{\"addedTracks\":" + std::to_string(diff.addedTracks) +
    ",\"removedTracks\":" + std::to_string(diff.removedTracks) +
    ",\"fxTouched\":" + std::to_string(diff.fxTouched) +
    ",\"markersTouched\":" + std::to_string(diff.markersTouched) +
    ",\"summary\":" + JsonString(diff.summary) +
    ",\"tempoShift\":" + std::to_string(diff.tempoShift) + "}" +
    ",\"id\":" + JsonString(MakeVersionId(versionFile.path)) +
    ",\"label\":" + JsonString(fileName) +
    ",\"note\":" + JsonString(note) +
    ",\"path\":" + JsonString(versionFile.path) +
    ",\"preview\":" + BuildPreviewJson(versionFile, seed, previewSourcePath) +
    ",\"status\":" + JsonString(status) +
    "}";
}

std::string BuildMetricsJson(
  const ParsedProjectFile& currentFile,
  const std::string& projectId)
{
  const PersistedProjectTimeMetrics metrics = BuildEffectiveProjectTimeMetrics(projectId);
  const double openHours = metrics.openSeconds / 3600.0;
  const double activeHours = metrics.activeSeconds / 3600.0;
  char openBuffer[32];
  char activeBuffer[32];
  snprintf(openBuffer, sizeof(openBuffer), "%.2f", openHours);
  snprintf(activeBuffer, sizeof(activeBuffer), "%.2f", activeHours);

  return
    std::string("{\"frozenTracks\":") + std::to_string(currentFile.frozenTrackCount) +
    ",\"plugins\":" + std::to_string(currentFile.pluginCount) +
    ",\"openHours\":" + openBuffer +
    ",\"activeHours\":" + activeBuffer +
    ",\"spentHours\":" + openBuffer +
    ",\"stems\":0" +
    ",\"tracks\":" + std::to_string(currentFile.trackCount) +
    "}";
}

std::string BuildProjectSummary(
  const ParsedProjectFile& currentFile,
  size_t backupCount)
{
  std::ostringstream summary;
  summary << "Scanned from disk: " << currentFile.trackCount << " track(s), "
          << currentFile.pluginCount << " plugin(s)";
  if (backupCount > 0)
  {
    summary << ", " << backupCount << " backup snapshot(s)";
  }
  return summary.str();
}

std::string BuildWorkspaceCapabilitiesJson()
{
  const std::string exportPath = GetProjectTimeExportPath();
  const fs::path previewCacheDirectory = GetPreviewCacheDirectoryFs();
  const std::string previewDetail = g_previewRender.autorenderEnabled
    ? std::string("Preview autorender is enabled. ReaGit builds cached OGG previews in ") +
      (previewCacheDirectory.empty() ? "the REAPER resource path when available." : PathToUtf8(previewCacheDirectory)) +
      " after save/project-change events and restores the user's render settings immediately afterwards."
    : "Preview autorender is available but disabled. Enable the dedicated ReaGit preview toggle action to build cached OGG previews on save or project change.";

  return
    std::string("[") +
    "{\"detail\":\"Recursive disk scanner reads .rpp and .rpp-bak files from the saved project roots.\",\"id\":\"root-scanner\",\"label\":\"Root scanner\",\"status\":\"ready\"}," +
    "{\"detail\":\"Ratings are persisted locally in REAPER ExtState per project.\",\"id\":\"project-rating\",\"label\":\"Star rating\",\"status\":\"ready\"}," +
    "{\"detail\":\"Project covers live next to the .rpp file inside media/reagit-cover.png, with per-project metadata and a global dedupe registry.\",\"id\":\"project-cover-pipeline\",\"label\":\"Project covers\",\"status\":\"ready\"}," +
    "{\"detail\":" + JsonString(
      std::string("Open time and active work time accrue inside the DLL and mirror into ") +
      (exportPath.empty() ? "a REAPER-side JSON export file when a resource path is available." : exportPath) + ".") +
      ",\"id\":\"spent-time\",\"label\":\"Spent time tracking\",\"status\":\"ready\"}," +
    "{\"detail\":\"Key detection is inferred from MIDI note events in text-based SOURCE MIDI chunks.\",\"id\":\"midi-key-detection\",\"label\":\"Key detection\",\"status\":\"ready\"}," +
    "{\"detail\":" + JsonString(previewDetail) + ",\"id\":\"preview-cache\",\"label\":\"Preview cache\",\"status\":\"ready\"}" +
    "]";
}

std::string BuildScanStatsJson(const WorkspaceScanStats& scanStats)
{
  const size_t totalProjectFiles = scanStats.currentProjectFiles + scanStats.backupProjectFiles;

  return
    std::string("{\"backupProjectFiles\":") + std::to_string(scanStats.backupProjectFiles) +
    ",\"currentProjectFiles\":" + std::to_string(scanStats.currentProjectFiles) +
    ",\"reachableRoots\":" + std::to_string(scanStats.reachableRoots) +
    ",\"scannedRoots\":" + std::to_string(scanStats.scannedRoots) +
    ",\"totalProjectFiles\":" + std::to_string(totalProjectFiles) +
    "}";
}

#ifdef _WIN32
bool EnumerateProjectFilesFromRootWindows(
  const fs::path& rootPath,
  std::unordered_map<std::string, ProjectScanEntry>& projects,
  std::unordered_map<std::string, std::vector<fs::path>>& backupsByCurrentPath,
  std::unordered_set<std::string>& uniqueCurrentPaths,
  std::unordered_set<std::string>& uniqueBackupPaths)
{
  const fs::path effectiveRootPath = ResolveProjectRootPath(rootPath);

  if (!DirectoryExists(effectiveRootPath))
  {
    LogF(
      "[ReaGitScan] root unreachable requested='%s' resolved='%s'",
      PathToUtf8(rootPath).c_str(),
      PathToUtf8(effectiveRootPath).c_str());
    return false;
  }

  const std::wstring rootNative = effectiveRootPath.native();
  std::vector<fs::path> pendingDirectories;
  pendingDirectories.push_back(effectiveRootPath);
  std::unordered_set<std::string> visitedDirectories;
  visitedDirectories.insert(NormalizePathForId(PathToUtf8(effectiveRootPath)));

  while (!pendingDirectories.empty())
  {
    const fs::path currentDirectory = pendingDirectories.back();
    pendingDirectories.pop_back();

    std::wstring searchPattern = currentDirectory.native();
    if (!searchPattern.empty())
    {
      const wchar_t lastChar = searchPattern.back();
      if (lastChar != L'\\' && lastChar != L'/')
      {
        searchPattern += L'\\';
      }
    }
    searchPattern += L'*';

    WIN32_FIND_DATAW findData = {};
    HANDLE handle = FindFirstFileW(searchPattern.c_str(), &findData);

    if (handle == INVALID_HANDLE_VALUE)
    {
      continue;
    }

    do
    {
      const std::wstring fileName = findData.cFileName;
      if (fileName == L"." || fileName == L"..")
      {
        continue;
      }

      const fs::path entryPath = currentDirectory / fs::path(fileName);

      if ((findData.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) != 0)
      {
        if ((findData.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0)
        {
          continue;
        }

        const std::string directoryKey = NormalizePathForId(PathToUtf8(entryPath));
        if (!visitedDirectories.insert(directoryKey).second)
        {
          continue;
        }

        pendingDirectories.push_back(entryPath);
        continue;
      }

      const std::string entryPathUtf8 = PathToUtf8(entryPath);
      const std::string extension = ToLower(PathToUtf8(entryPath.extension()));

      if (extension == ".rpp")
      {
        const std::string currentKey = NormalizePathForId(entryPathUtf8);
        uniqueCurrentPaths.insert(currentKey);
        projects.emplace(
          currentKey,
          ProjectScanEntry{
            entryPath,
            effectiveRootPath,
            {},
          });
        continue;
      }

      if (StartsWith(extension, ".rpp-bak"))
      {
        uniqueBackupPaths.insert(NormalizePathForId(entryPathUtf8));
        const fs::path candidateCurrentPath =
          entryPath.parent_path() / (PathToUtf8(entryPath.stem()) + std::string(".rpp"));
        backupsByCurrentPath[NormalizePathForId(PathToUtf8(candidateCurrentPath))].push_back(entryPath);
      }
    }
    while (FindNextFileW(handle, &findData) != 0);

    FindClose(handle);
  }

  return true;
}
#endif

std::unordered_map<std::string, ProjectScanEntry> ScanProjectRoots(
  const std::vector<std::string>& projectRoots,
  WorkspaceScanStats* outScanStats)
{
  std::unordered_map<std::string, ProjectScanEntry> projects;
  std::unordered_map<std::string, std::vector<fs::path>> backupsByCurrentPath;
  std::unordered_set<std::string> uniqueCurrentPaths;
  std::unordered_set<std::string> uniqueBackupPaths;

  if (outScanStats)
  {
    *outScanStats = WorkspaceScanStats{};
    outScanStats->scannedRoots = projectRoots.size();
  }

  for (const std::string& rootUtf8 : projectRoots)
  {
    const fs::path rootPath = MakeFsPath(rootUtf8);
    std::error_code error;

    if (rootUtf8.empty())
    {
      continue;
    }

#ifdef _WIN32
    const bool rootIsReachable = EnumerateProjectFilesFromRootWindows(
      rootPath,
      projects,
      backupsByCurrentPath,
      uniqueCurrentPaths,
      uniqueBackupPaths);
#else
    const bool rootIsReachable = fs::exists(rootPath, error) && fs::is_directory(rootPath, error);
    if (rootIsReachable)
    {
      fs::recursive_directory_iterator iterator(
        rootPath,
        fs::directory_options::skip_permission_denied,
        error);

      for (const auto& entry : iterator)
      {
        if (entry.is_directory(error) || !entry.is_regular_file(error))
        {
          continue;
        }

        const fs::path path = entry.path();
        const std::string extension = ToLower(PathToUtf8(path.extension()));

        if (extension == ".rpp")
        {
          const std::string currentPath = PathToUtf8(path);
          const std::string currentKey = NormalizePathForId(currentPath);
          uniqueCurrentPaths.insert(currentKey);
          projects.emplace(
            currentKey,
            ProjectScanEntry{
              path,
              rootPath,
              {},
            });
          continue;
        }

        if (StartsWith(extension, ".rpp-bak"))
        {
          uniqueBackupPaths.insert(NormalizePathForId(PathToUtf8(path)));
          const fs::path candidateCurrentPath =
            path.parent_path() / (PathToUtf8(path.stem()) + std::string(".rpp"));
          backupsByCurrentPath[NormalizePathForId(PathToUtf8(candidateCurrentPath))].push_back(path);
        }
      }
    }
#endif

    if (!rootIsReachable)
    {
      continue;
    }

    if (outScanStats)
    {
      outScanStats->reachableRoots += 1;
    }
  }

  if (outScanStats)
  {
    outScanStats->currentProjectFiles = uniqueCurrentPaths.size();
    outScanStats->backupProjectFiles = uniqueBackupPaths.size();
  }

  for (auto& [currentKey, project] : projects)
  {
    auto backupsIterator = backupsByCurrentPath.find(currentKey);

    if (backupsIterator == backupsByCurrentPath.end())
    {
      continue;
    }

    project.backupPaths = backupsIterator->second;
    std::sort(
      project.backupPaths.begin(),
      project.backupPaths.end(),
      [](const fs::path& left, const fs::path& right) {
        std::error_code leftError;
        std::error_code rightError;
        const auto leftWrite = fs::last_write_time(left, leftError);
        const auto rightWrite = fs::last_write_time(right, rightError);
        if (leftError || rightError)
        {
          return PathToUtf8(left.filename()) < PathToUtf8(right.filename());
        }
        return leftWrite > rightWrite;
      });
  }

  return projects;
}

std::vector<std::string> ExtractSignificantLines(const std::vector<std::string>& lines)
{
  std::vector<std::string> significant;
  significant.reserve(lines.size());

  for (const std::string& rawLine : lines)
  {
    const std::string line = Trim(rawLine);

    if (line.empty() || line == ">")
    {
      continue;
    }

    if (line[0] == '<')
    {
      const std::string chunk = ToUpper(FirstWord(line.substr(1)));
      if (chunk == "TRACK" || chunk == "ITEM" || chunk == "SOURCE" || chunk == "SOURCE_MIDI" || chunk == "FXCHAIN")
      {
        significant.push_back(line);
      }
      continue;
    }

    const std::string command = ToUpper(FirstWord(line));
    if (command == "E")
    {
      continue;
    }

    if (command == "NAME" || command == "TEMPO" || command == "MARKER" || command == "REGION" ||
        command == "VST" || command == "VST3" || command == "JS" || command == "CLAP" ||
        command == "AU" || command == "DX" || command == "FREEZE" || command == "RENDER_PATTERN" ||
        command == "RENDER_STEMS" || command == "VOLPAN" || command == "MUTE" || command == "SOLO")
    {
      significant.push_back(line);
    }
  }

  return significant;
}

std::vector<std::string> OrderedSetDifference(
  const std::vector<std::string>& source,
  const std::vector<std::string>& subtract)
{
  std::unordered_map<std::string, int> subtractCounts;
  for (const std::string& line : subtract)
  {
    subtractCounts[line] += 1;
  }

  std::vector<std::string> difference;
  difference.reserve(source.size());

  for (const std::string& line : source)
  {
    auto iterator = subtractCounts.find(line);
    if (iterator != subtractCounts.end() && iterator->second > 0)
    {
      iterator->second -= 1;
      continue;
    }

    difference.push_back(line);
  }

  return difference;
}

void AppendListSection(
  std::ostringstream& report,
  const char* heading,
  const std::vector<std::string>& values)
{
  report << heading << '\n';
  if (values.empty())
  {
    report << "  (none)\n\n";
    return;
  }

  const size_t lineLimit = std::min<size_t>(values.size(), 20);
  for (size_t index = 0; index < lineLimit; ++index)
  {
    report << "  - " << values[index] << '\n';
  }

  if (values.size() > lineLimit)
  {
    report << "  ... +" << (values.size() - lineLimit) << " more\n";
  }

  report << '\n';
}

std::string BuildProjectJson(
  const ProjectScanEntry& entry,
  std::unordered_map<std::string, ParsedProjectFile>& parsedCache)
{
  const std::string currentPath = PathToUtf8(entry.currentPath);
  ParsedProjectFile& currentFile = parsedCache[currentPath];
  const std::string projectId = MakeProjectId(currentPath);
  g_telemetry.knownProjectPaths[projectId] = currentPath;
  const std::string projectStage = BuildProjectStage(currentPath);
  const std::vector<std::string> relativeSegments = BuildRelativeSegments(entry.rootPath, entry.currentPath);
  const std::string rootLeaf = PathToUtf8(entry.rootPath.filename());
  const std::string client = !relativeSegments.empty() ? relativeSegments.front() : rootLeaf;
  const std::string artist =
    relativeSegments.size() > 1 ? relativeSegments[1] :
    (!relativeSegments.empty() ? relativeSegments.front() : PathToUtf8(entry.currentPath.parent_path().filename()));

  const std::vector<std::string> tags = BuildSimplifiedProjectTags(currentFile);
  const std::vector<std::string> smartTags;
  const std::string projectType = "Project";
  const std::string previewSourcePath = GetPreviewCacheSourcePath(projectId, currentPath);
  const std::string previewStatus = ComputeProjectPreviewStatus(
    projectId,
    currentPath,
    !previewSourcePath.empty());

  std::string versionsJson = "[";
  versionsJson += BuildVersionJson(currentFile, currentFile, previewSourcePath, projectStage, true);

  for (const fs::path& backupPath : entry.backupPaths)
  {
    const std::string backupUtf8 = PathToUtf8(backupPath);
    ParsedProjectFile& backupFile = parsedCache[backupUtf8];
    versionsJson += ",";
    versionsJson += BuildVersionJson(currentFile, backupFile, "", projectStage, false);
  }

  versionsJson += "]";

  const std::string lastSeen = ReadPersistedLastSeen(projectId);
  const std::string lastOpenedAt = !lastSeen.empty() ? lastSeen : currentFile.createdAt;
  const uint64_t seed = HashString(currentPath);

  return
    std::string("{\"artist\":") + JsonString(artist.empty() ? "Unknown" : artist) +
    ",\"client\":" + JsonString(client.empty() ? "Projects" : client) +
    ",\"id\":" + JsonString(projectId) +
    ",\"keySignature\":" + JsonString(currentFile.keySignature.empty() ? "Unknown" : currentFile.keySignature) +
    ",\"lastOpenedAt\":" + JsonString(lastOpenedAt) +
    ",\"metrics\":" + BuildMetricsJson(currentFile, projectId) +
    ",\"nextAction\":\"\"" +
    ",\"notes\":" + BuildStringArrayJson(std::vector<std::string>{
      "Project metadata now comes from real .rpp scanning inside the native DLL.",
      entry.backupPaths.empty()
        ? "No .rpp-bak snapshots were found next to this project file."
        : "Backup snapshots were found and can be compared in the text diff view.",
    }) +
    ",\"palette\":" + BuildPaletteJson(seed) +
    ",\"path\":" + JsonString(currentPath) +
    ",\"previewStatus\":" + JsonString(previewStatus) +
    ",\"projectType\":" + JsonString(projectType) +
    ",\"rating\":" + std::to_string(ReadPersistedRating(projectId)) +
    ",\"smartTags\":" + BuildStringArrayJson(smartTags) +
    ",\"stage\":" + JsonString(projectStage) +
    ",\"summary\":" + JsonString(BuildProjectSummary(currentFile, entry.backupPaths.size())) +
    ",\"tags\":" + BuildStringArrayJson(tags) +
    ",\"title\":" + JsonString(currentFile.title) +
    ",\"versions\":" + versionsJson +
    ",\"waveform\":" + BuildWaveformJson(seed) +
    ",\"bpm\":" + std::to_string(currentFile.bpm > 0.0 ? static_cast<int>(std::lround(currentFile.bpm)) : 120) +
    "}";
}

} // namespace

void InitializeReaGitBackend()
{
  g_telemetry = TelemetryState{};
  g_telemetry.openTimerEnabled = ReadPersistedTimerEnabledState(ReaGitProjectTimerKind::Open, true);
  g_telemetry.activeTimerEnabled = ReadPersistedTimerEnabledState(ReaGitProjectTimerKind::Active, true);
  g_previewRender = PreviewRenderState{};
  g_previewRender.autorenderEnabled = ReadPersistedPreviewToggleEnabledState(
    ReaGitPreviewCacheToggleKind::Autorender,
    false);
}

void ShutdownReaGitBackend()
{
  TickReaGitBackend();
  FlushTelemetry(true);
}

void TickReaGitBackend()
{
  const double now = ReadPreciseNow();
  const bool firstSample = !g_telemetry.initialized;

  if (!g_telemetry.initialized)
  {
    g_telemetry.initialized = true;
    g_telemetry.lastFlushAt = now;
    g_telemetry.lastSampleAt = now;
  }

  const double delta = now - g_telemetry.lastSampleAt;
  g_telemetry.lastSampleAt = now;

  if (!firstSample && (delta <= 0.0 || delta > 30.0))
  {
    g_previewRender.currentProjectDirty = IsProjectDirty ? IsProjectDirty(nullptr) != 0 : false;
    ProcessPendingPreviewRender();
    FlushTelemetry(false);
    return;
  }

  const std::string currentProjectPath = ReadCurrentProjectPath();
  const std::string loweredExtension = ToLower(PathToUtf8(MakeFsPath(currentProjectPath).extension()));

  if (currentProjectPath.empty() || loweredExtension != ".rpp")
  {
    g_previewRender.currentProjectDirty = false;
    g_previewRender.currentProjectId.clear();
    g_previewRender.currentProjectPath.clear();
    g_previewRender.pendingCurrentProjectScan = false;
    g_previewRender.renderPending = false;
    g_previewRender.pendingProjectId.clear();
    g_previewRender.pendingProjectPath.clear();
    ResetTelemetryActivityState();
    FlushTelemetry(false);
    return;
  }

  const std::string projectId = MakeProjectId(currentProjectPath);
  const bool projectChanged =
    projectId != g_telemetry.currentProjectId ||
    !PathEqualsNormalized(currentProjectPath, g_telemetry.currentProjectPath);
  if (projectId != g_telemetry.currentProjectId)
  {
    g_telemetry.currentProjectId = projectId;
    g_telemetry.currentProjectPath = currentProjectPath;
    g_telemetry.lastInputActivityAt = now;
    g_telemetry.lastMouseX = std::numeric_limits<int>::min();
    g_telemetry.lastMouseY = std::numeric_limits<int>::min();
    g_telemetry.lastProjectStateChangeCount = std::numeric_limits<int>::min();
#ifdef _WIN32
    g_telemetry.lastSystemInputTick = 0;
#endif
  }

  g_telemetry.currentProjectPath = currentProjectPath;
  g_telemetry.knownProjectPaths[projectId] = currentProjectPath;
  const bool wasPreviewProjectDirty = g_previewRender.currentProjectDirty;
  g_previewRender.currentProjectId = projectId;
  g_previewRender.currentProjectPath = currentProjectPath;
  g_previewRender.currentProjectDirty = IsProjectDirty ? IsProjectDirty(nullptr) != 0 : false;

  if (projectChanged && g_previewRender.autorenderEnabled && !IsPreviewCacheCurrent(projectId, currentProjectPath))
  {
    g_previewRender.pendingCurrentProjectScan = true;
  }
  else if (
    !projectChanged &&
    wasPreviewProjectDirty &&
    !g_previewRender.currentProjectDirty &&
    g_previewRender.autorenderEnabled &&
    !IsPreviewCacheCurrent(projectId, currentProjectPath))
  {
    g_previewRender.pendingCurrentProjectScan = true;
  }

  if (g_previewRender.pendingCurrentProjectScan && !g_previewRender.currentProjectDirty)
  {
    QueueCurrentProjectPreviewRender();
  }

  PendingProjectTelemetry& pending = g_telemetry.pendingByProject[projectId];
  pending.lastSeenEpoch = std::max(pending.lastSeenEpoch, time(nullptr));

  DetectRecentProjectInput(now);

  if (g_telemetry.openTimerEnabled)
  {
    pending.openSeconds += delta;
  }

  if (g_telemetry.activeTimerEnabled && (IsProjectPlaybackActive() || IsActiveWorkWindowOpen(now)))
  {
    pending.activeSeconds += delta;
  }

  ProcessPendingPreviewRender();
  FlushTelemetry(false);
}

std::vector<std::string> NormalizeAndResolveProjectRoots(const std::vector<std::string>& projectRoots)
{
  std::vector<std::string> normalizedRoots;
  normalizedRoots.reserve(projectRoots.size());
  std::unordered_set<std::string> seenRoots;

  for (const std::string& projectRoot : projectRoots)
  {
    const std::string normalizedRoot = NormalizeProjectRootInput(projectRoot);
    if (normalizedRoot.empty())
    {
      continue;
    }

    const fs::path resolvedPath = ResolveProjectRootPath(MakeFsPath(normalizedRoot));
    std::error_code error;
    const bool resolvedExists = fs::exists(resolvedPath, error) && fs::is_directory(resolvedPath, error);
    const std::string finalRoot = resolvedExists ? PathToUtf8(resolvedPath) : normalizedRoot;
    if (resolvedExists && NormalizePathForId(finalRoot) != NormalizePathForId(normalizedRoot))
    {
      LogF(
        "[ReaGitRoots] resolved '%s' -> '%s'",
        normalizedRoot.c_str(),
        finalRoot.c_str());
    }
    const std::string dedupeKey = NormalizePathForId(finalRoot);

    if (seenRoots.insert(dedupeKey).second)
    {
      normalizedRoots.push_back(finalRoot);
    }
  }

  return normalizedRoots;
}

std::string GetProjectCoverDataUrl(const std::string& projectId)
{
  if (projectId.empty())
  {
    return {};
  }

  const std::string projectPath = GetKnownProjectPath(projectId);
  std::string coverDataUrl;
  if (!projectPath.empty() && ReadProjectCoverFileDataUrl(projectPath, coverDataUrl))
  {
    return coverDataUrl;
  }

  return ReadLegacyProjectCoverDataUrl(projectId);
}

bool PersistProjectCoverFromDataUrl(
  const std::string& projectId,
  const std::string& coverDataUrl,
  std::string& persistedCoverDataUrl,
  std::string& errorMessage)
{
  persistedCoverDataUrl.clear();
  errorMessage.clear();

  if (projectId.empty())
  {
    errorMessage = "Project id is required.";
    return false;
  }

  const std::string projectPath = GetKnownProjectPath(projectId);
  if (coverDataUrl.empty())
  {
    if (projectPath.empty())
    {
      ClearLegacyProjectCoverDataUrl(projectId);
      return true;
    }

    return RemovePersistedProjectCover(projectId, projectPath, errorMessage);
  }

  if (projectPath.empty())
  {
    if (!SetExtState)
    {
      errorMessage = "Project path is unavailable and legacy cover storage is unavailable.";
      return false;
    }

    SetExtState(kProjectCoversExtSection, projectId.c_str(), coverDataUrl.c_str(), true);
    persistedCoverDataUrl = coverDataUrl;
    return true;
  }

  std::string mimeType;
  std::vector<unsigned char> sourceBytes;
  if (!ParseDataUrl(coverDataUrl, mimeType, sourceBytes) || sourceBytes.empty())
  {
    errorMessage = "Project cover must be a valid base64 data URL.";
    return false;
  }

  DecodedImage coverImage;
  ProjectCoverMetadata metadata = ReadProjectCoverMetadata(projectPath);
  metadata.assignedAt = FormatIsoNow();
  metadata.provider = "manual";
  metadata.query.clear();
  metadata.sourceDomain.clear();
  metadata.sourceImageUrl.clear();
  metadata.sourcePageUrl.clear();
  if (!BuildPreparedCoverFromBytes(sourceBytes, coverImage, metadata, errorMessage))
  {
    return false;
  }

  std::vector<CoverRegistryEntry> registryEntries = ReadProjectCoverRegistry();
  if (!PersistPreparedProjectCover(
        projectId,
        projectPath,
        coverImage,
        metadata,
        registryEntries,
        persistedCoverDataUrl,
        errorMessage))
  {
    return false;
  }

  return true;
}

bool AutoAssignProjectCover(
  const std::string& projectId,
  const std::string& query,
  bool reroll,
  ReaGitProjectCoverResult& result,
  std::string& errorMessage)
{
  result = ReaGitProjectCoverResult{};
  errorMessage.clear();

  if (projectId.empty())
  {
    errorMessage = "Project id is required.";
    return false;
  }

  const std::string projectPath = GetKnownProjectPath(projectId);
  if (projectPath.empty())
  {
    errorMessage = "Project path is unavailable. Refresh the workspace and try again.";
    return false;
  }

  const std::string normalizedQuery = NormalizeProjectCoverQuery(
    Trim(query).empty() ? PathToUtf8(MakeFsPath(projectPath).stem()) : query);
  if (normalizedQuery.empty())
  {
    errorMessage = "Project cover search query is empty.";
    return false;
  }

  ProjectCoverMetadata currentMetadata = ReadProjectCoverMetadata(projectPath);
  const int rerollCount = reroll ? std::max(0, currentMetadata.rerollCount) + 1 : 0;

  std::vector<CoverSearchCandidate> candidates;
  if (!SearchDuckDuckGoImages(normalizedQuery, candidates, errorMessage))
  {
    return false;
  }

  ShuffleCoverCandidates(
    candidates,
    HashString(projectId + "|" + normalizedQuery + "|" + std::to_string(rerollCount)));

  std::vector<CoverRegistryEntry> registryEntries = ReadProjectCoverRegistry();
  std::string lastCandidateError = "No unique cover candidate could be assigned.";

  for (const CoverSearchCandidate& candidate : candidates)
  {
    std::string candidateError;
    if (TryAssignAutoCoverCandidate(
          projectId,
          projectPath,
          normalizedQuery,
          rerollCount,
          candidate,
          registryEntries,
          result,
          candidateError))
    {
      return true;
    }

    if (!candidateError.empty())
    {
      lastCandidateError = candidateError;
    }
  }

  errorMessage = lastCandidateError;
  return false;
}

bool PersistProjectRating(const std::string& projectId, int rating, std::string& errorMessage)
{
  if (projectId.empty())
  {
    errorMessage = "Project id is required.";
    return false;
  }

  if (!SetExtState)
  {
    errorMessage = "Project-rating storage API is unavailable.";
    return false;
  }

  rating = std::clamp(rating, 0, 5);

  if (rating == 0)
  {
    if (DeleteExtState)
    {
      DeleteExtState(kProjectRatingsExtSection, projectId.c_str(), true);
    }
    else
    {
      SetExtState(kProjectRatingsExtSection, projectId.c_str(), "0", true);
    }
  }
  else
  {
    const std::string value = std::to_string(rating);
    SetExtState(kProjectRatingsExtSection, projectId.c_str(), value.c_str(), true);
  }

  return true;
}

bool IsProjectTimerEnabled(ReaGitProjectTimerKind kind)
{
  return kind == ReaGitProjectTimerKind::Active
    ? g_telemetry.activeTimerEnabled
    : g_telemetry.openTimerEnabled;
}

bool SetProjectTimerEnabled(ReaGitProjectTimerKind kind, bool enabled, std::string& errorMessage)
{
  if (!WritePersistedTimerEnabledState(kind, enabled, errorMessage))
  {
    return false;
  }

  if (kind == ReaGitProjectTimerKind::Active)
  {
    g_telemetry.activeTimerEnabled = enabled;
    if (!enabled)
    {
      g_telemetry.lastInputActivityAt = 0.0;
    }
  }
  else
  {
    g_telemetry.openTimerEnabled = enabled;
  }

  WriteProjectTimeExportFile();
  return true;
}

bool ToggleProjectTimerEnabled(ReaGitProjectTimerKind kind, std::string& errorMessage)
{
  return SetProjectTimerEnabled(kind, !IsProjectTimerEnabled(kind), errorMessage);
}

std::string GetProjectTimeExportPath()
{
  return PathToUtf8(GetProjectTimeExportFilePathFs());
}

bool IsPreviewCacheToggleEnabled(ReaGitPreviewCacheToggleKind kind)
{
  switch (kind)
  {
    case ReaGitPreviewCacheToggleKind::Autorender:
      return g_previewRender.autorenderEnabled;
  }

  return false;
}

bool SetPreviewCacheToggleEnabled(ReaGitPreviewCacheToggleKind kind, bool enabled, std::string& errorMessage)
{
  if (!WritePersistedPreviewToggleEnabledState(kind, enabled, errorMessage))
  {
    return false;
  }

  switch (kind)
  {
    case ReaGitPreviewCacheToggleKind::Autorender:
      g_previewRender.autorenderEnabled = enabled;
      if (!enabled)
      {
        g_previewRender.pendingCurrentProjectScan = false;
        g_previewRender.renderPending = false;
        g_previewRender.pendingProjectId.clear();
        g_previewRender.pendingProjectPath.clear();
      }
      else if (!g_previewRender.currentProjectId.empty() && !g_previewRender.currentProjectPath.empty())
      {
        g_previewRender.pendingCurrentProjectScan = true;
        QueueCurrentProjectPreviewRender();
      }
      return true;
  }

  errorMessage = "Unknown preview-cache toggle.";
  return false;
}

bool TogglePreviewCacheToggleEnabled(ReaGitPreviewCacheToggleKind kind, std::string& errorMessage)
{
  return SetPreviewCacheToggleEnabled(kind, !IsPreviewCacheToggleEnabled(kind), errorMessage);
}

void NotifyPostCommand(int commandId)
{
  if (!g_previewRender.autorenderEnabled || g_previewRender.renderInProgress)
  {
    return;
  }

  if (commandId == kSaveProjectCommandId ||
      commandId == kSaveProjectAsCommandId ||
      commandId == kSaveAndRenderProxyCommandId)
  {
    g_previewRender.pendingCurrentProjectScan = true;
    QueueCurrentProjectPreviewRender();
  }
}

std::string BuildWorkspaceSnapshotJson(const std::vector<std::string>& projectRoots)
{
  TickReaGitBackend();
  FlushTelemetry(true);

  const std::vector<std::string> normalizedRoots = NormalizeAndResolveProjectRoots(projectRoots);

  WorkspaceScanStats scanStats;
  const std::unordered_map<std::string, ProjectScanEntry> projectsByPath = ScanProjectRoots(normalizedRoots, &scanStats);
  std::vector<ProjectScanEntry> orderedProjects;
  orderedProjects.reserve(projectsByPath.size());
  for (const auto& [_, project] : projectsByPath)
  {
    orderedProjects.push_back(project);
  }

  std::sort(
    orderedProjects.begin(),
    orderedProjects.end(),
    [](const ProjectScanEntry& left, const ProjectScanEntry& right) {
      return PathToUtf8(left.currentPath.filename()) < PathToUtf8(right.currentPath.filename());
    });

  std::unordered_map<std::string, ParsedProjectFile> parsedCache;
  for (const ProjectScanEntry& project : orderedProjects)
  {
    parsedCache.emplace(PathToUtf8(project.currentPath), ParseRppFile(project.currentPath));
    for (const fs::path& backupPath : project.backupPaths)
    {
      parsedCache.emplace(PathToUtf8(backupPath), ParseRppFile(backupPath));
    }
  }

  std::string projectsJson = "[";
  for (size_t index = 0; index < orderedProjects.size(); ++index)
  {
    if (index > 0)
    {
      projectsJson += ",";
    }

    projectsJson += BuildProjectJson(orderedProjects[index], parsedCache);
  }
  projectsJson += "]";

  WriteProjectTimeExportFile();

  const int previewQueueDepth =
    (g_previewRender.renderInProgress || g_previewRender.renderPending || g_previewRender.pendingCurrentProjectScan)
      ? 1
      : 0;

  return
    std::string("{\"bridgeMode\":\"Embedded Reaper React runtime\"") +
    ",\"capabilities\":" + BuildWorkspaceCapabilitiesJson() +
    ",\"projectRoots\":" + BuildStringArrayJson(normalizedRoots) +
    ",\"previewQueueDepth\":" + std::to_string(previewQueueDepth) +
    ",\"projects\":" + projectsJson +
    ",\"scanStats\":" + BuildScanStatsJson(scanStats) +
    ",\"workspaceName\":\"ReaGit project library\"}";
}

std::string BuildProjectTextDiffReport(const std::string& currentProjectPath, const std::string& comparedProjectPath)
{
  const fs::path currentPath = MakeFsPath(currentProjectPath);
  const fs::path comparedPath = MakeFsPath(comparedProjectPath);

  ParsedProjectFile currentFile = ParseRppFile(currentPath);
  ParsedProjectFile comparedFile = ParseRppFile(comparedPath);
  const VersionDiffSummary diff = BuildVersionDiff(currentFile, comparedFile);
  const std::vector<std::string> currentLines = ExtractSignificantLines(currentFile.lines);
  const std::vector<std::string> comparedLines = ExtractSignificantLines(comparedFile.lines);
  const std::vector<std::string> addedLines = OrderedSetDifference(currentLines, comparedLines);
  const std::vector<std::string> removedLines = OrderedSetDifference(comparedLines, currentLines);

  auto buildUniqueDelta = [](const std::vector<std::string>& left, const std::vector<std::string>& right) {
    std::unordered_map<std::string, int> rightCounts;
    for (const std::string& value : right)
    {
      rightCounts[ToLower(value)] += 1;
    }

    std::vector<std::string> delta;
    for (const std::string& value : left)
    {
      const std::string normalizedValue = ToLower(value);
      auto iterator = rightCounts.find(normalizedValue);
      if (iterator != rightCounts.end() && iterator->second > 0)
      {
        iterator->second -= 1;
        continue;
      }

      delta.push_back(value);
    }

    return delta;
  };

  const std::vector<std::string> addedTracks = buildUniqueDelta(currentFile.trackNames, comparedFile.trackNames);
  const std::vector<std::string> removedTracks = buildUniqueDelta(comparedFile.trackNames, currentFile.trackNames);
  const std::vector<std::string> addedPlugins = buildUniqueDelta(currentFile.pluginNames, comparedFile.pluginNames);
  const std::vector<std::string> removedPlugins = buildUniqueDelta(comparedFile.pluginNames, currentFile.pluginNames);

  std::ostringstream report;
  report << "TEXT DIFF REPORT\n\n";
  report << "CURRENT : " << currentProjectPath << '\n';
  report << "COMPARE : " << comparedProjectPath << "\n\n";
  report << "SUMMARY\n";
  report << "  + tracks added    : " << diff.addedTracks << '\n';
  report << "  - tracks removed  : " << diff.removedTracks << '\n';
  report << "  ~ FX touched      : " << diff.fxTouched << '\n';
  report << "  ~ markers touched : " << diff.markersTouched << '\n';
  report << "  ~ tempo delta     : " << (diff.tempoShift > 0 ? "+" : "") << diff.tempoShift << " BPM\n";
  report << "  ~ key             : " << comparedFile.keySignature << " -> " << currentFile.keySignature << "\n\n";

  AppendListSection(report, "TRACKS ADDED", addedTracks);
  AppendListSection(report, "TRACKS REMOVED", removedTracks);
  AppendListSection(report, "FX ADDED", addedPlugins);
  AppendListSection(report, "FX REMOVED", removedPlugins);
  AppendListSection(report, "STRUCTURAL LINES ADDED", addedLines);
  AppendListSection(report, "STRUCTURAL LINES REMOVED", removedLines);

  return report.str();
}
