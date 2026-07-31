// Reaper WebView Plugin
// (c) Andrew "SadFrozz" Brodsky
// 2025 and later
// globals.mm

#define RWV_WITH_WEBVIEW2 1
#include "predef.h"
#include "embedded_splicerr.h"
#include "globals.h"
#include "helpers.h"
#include "log.h"

REAPER_PLUGIN_HINSTANCE g_hInst = nullptr;
HWND   g_hwndParent = nullptr;
int    g_command_id = 0;

const char* kDockIdent  = "splicerr";
const char* kDefaultURL = "splicerr://app";
const char* kTitleBase  = "Splicerr";

#ifdef _WIN32
HMODULE g_hWebView2Loader = nullptr;
bool    g_com_initialized = false;
#else
#endif

// Per-instance caching now inside WebViewInstanceRecord (lastTabTitle/lastWndText)

std::string g_instanceId;
std::string g_activeInstanceId; // explicit current active window instance
std::string g_lastFocusedInstanceId; // previous active instance
std::string g_focusPrimaryInstanceId; // last instance that actually owned focus

int  g_last_dock_idx        = -1;
bool g_last_dock_float      = false;
int  g_want_dock_on_create  = -1;

#ifdef _WIN32
int      g_titleBarH       = 24;  // фикс, без привязки к DPI
int      g_titlePadX       = 8;
int      g_findBarH        = 30;  // find bar height (Windows)
#else
CGFloat      g_titleBarH    = 24.0;
CGFloat      g_titlePadX    = 8.0;
CGFloat      g_findBarH     = 30.0; // find bar height (macOS)
#endif

std::unordered_map<std::string,int>      g_registered_commands;
std::unordered_map<int, CommandHandler>  g_cmd_handlers;
std::vector<std::unique_ptr<gaccel_register_t>> g_gaccels;

// ================= Multi-instance runtime storage =================
std::unordered_map<std::string, std::unique_ptr<WebViewInstanceRecord>> g_instances;
int g_randomInstanceCounter = 0;

namespace {
const char* kPersistSection = "Splicerr.WindowState";
const char* kPersistInstancesKey = "instances";

static bool HasId(const std::vector<std::string>& ids, const std::string& id)
{
  for (const auto& item : ids) {
    if (item == id) return true;
  }
  return false;
}

static std::vector<std::string> SplitPersistedIds(const char* raw)
{
  std::vector<std::string> ids;
  if (!raw || !*raw) return ids;

  std::string current;
  for (const char* p = raw; *p; ++p) {
    if (*p == ';') {
      if (!current.empty() && !HasId(ids, current)) ids.push_back(current);
      current.clear();
      continue;
    }
    current.push_back(*p);
  }

  if (!current.empty() && !HasId(ids, current)) ids.push_back(current);
  return ids;
}

static std::string JoinPersistedIds(const std::vector<std::string>& ids)
{
  std::string out;
  for (size_t i = 0; i < ids.size(); ++i) {
    if (i) out.push_back(';');
    out += ids[i];
  }
  return out;
}

static std::string MakePersistKey(const std::string& id)
{
  return std::string("state.") + id;
}

static void CaptureLiveWindowState(WebViewInstanceRecord* rec)
{
  if (!rec || !rec->hwnd || !IsWindow(rec->hwnd)) return;

  bool isFloat = false;
  int dockIdx = -1;
  const bool inDock = QueryDockState(rec->hwnd, &isFloat, &dockIdx);
  rec->wantDockOnCreate = inDock ? 1 : 0;
  rec->lastDockIdx = dockIdx;
  rec->lastDockFloat = isFloat;

  if (!inDock) {
    RECT rr{};
    GetWindowRect(rec->hwnd, &rr);
    const int w = rr.right - rr.left;
    const int h = rr.bottom - rr.top;
    if (w >= 200 && h >= 120) {
      rec->hasLastFloatBounds = true;
      rec->lastFloatX = rr.left;
      rec->lastFloatY = rr.top;
      rec->lastFloatW = w;
      rec->lastFloatH = h;
    }
  }
}

static std::string SerializeInstanceState(const WebViewInstanceRecord* rec)
{
  char buf[256];
  snprintf(buf, sizeof(buf), "%d|%d|%d|%d|%d|%d|%d|%d",
    rec ? rec->wantDockOnCreate : -1,
    rec ? rec->lastDockIdx : -1,
    rec && rec->lastDockFloat ? 1 : 0,
    rec && rec->hasLastFloatBounds ? 1 : 0,
    rec ? rec->lastFloatX : 0,
    rec ? rec->lastFloatY : 0,
    rec ? rec->lastFloatW : 900,
    rec ? rec->lastFloatH : 600);
  return buf;
}

static bool DeserializeInstanceState(const char* raw, WebViewInstanceRecord* rec)
{
  if (!raw || !*raw || !rec) return false;

  int wantDock = -1;
  int dockIdx = -1;
  int dockFloat = 0;
  int hasBounds = 0;
  int x = 0;
  int y = 0;
  int w = 900;
  int h = 600;
  if (sscanf(raw, "%d|%d|%d|%d|%d|%d|%d|%d", &wantDock, &dockIdx, &dockFloat, &hasBounds, &x, &y, &w, &h) != 8) {
    return false;
  }

  rec->wantDockOnCreate = wantDock;
  rec->lastDockIdx = dockIdx;
  rec->lastDockFloat = dockFloat != 0;
  rec->hasLastFloatBounds = hasBounds != 0;
  rec->lastFloatX = x;
  rec->lastFloatY = y;
  rec->lastFloatW = w;
  rec->lastFloatH = h;
  return true;
}
} // namespace

WebViewInstanceRecord* GetInstanceById(const std::string& id)
{
	auto it = g_instances.find(id);
	return it == g_instances.end() ? nullptr : it->second.get();
}

WebViewInstanceRecord* GetInstanceByHwnd(HWND hwnd)
{
	if (!hwnd) return nullptr;
	for (auto &kv : g_instances) {
		if (kv.second && kv.second->hwnd == hwnd) return kv.second.get();
	}
	return nullptr;
}

std::string NormalizeInstanceId(const std::string& raw, bool* outWasRandom)
{
	if (outWasRandom) *outWasRandom = false;
	if (raw.empty()) return "wv_default";

	if (raw == "random") {
		if (outWasRandom) *outWasRandom = true;
		++g_randomInstanceCounter;
		char buf[64]; snprintf(buf, sizeof(buf), "wv_%d", g_randomInstanceCounter);
		return buf;
	}

	// Правило: пользователь обязан передать id, начинающийся с wv_. Если не так — игнор и default.
	if (raw.rfind("wv_", 0) != 0) return "wv_default";
	return raw;
}

WebViewInstanceRecord* EnsureInstanceAndMaybeNavigate(const std::string& id, const std::string& url, bool navigate, const std::string& newTitle, ShowPanelMode newMode)
{
	WebViewInstanceRecord* rec = GetInstanceById(id);
	if (!rec) {
		auto ptr = std::make_unique<WebViewInstanceRecord>();
		ptr->id = id;
		// Наследуем состояние от wv_default при первом создании НЕ default инстанса
		if (id != "wv_default") {
			WebViewInstanceRecord* def = GetInstanceById("wv_default");
			if (def) {
				ptr->titleOverride = def->titleOverride.empty()? kTitleBase : def->titleOverride;
				ptr->panelMode     = def->panelMode;
				ptr->lastUrl       = def->lastUrl; // стартовая навигация может унаследовать
				ptr->basicCtxMenu  = def->basicCtxMenu;
				ptr->wantDockOnCreate = def->wantDockOnCreate;
				ptr->lastDockIdx      = def->lastDockIdx;
				ptr->lastDockFloat    = def->lastDockFloat;
			} else {
				ptr->titleOverride = kTitleBase;
			}
		} else {
			ptr->titleOverride = kTitleBase;
		}
		rec = ptr.get();
		g_instances[id] = std::move(ptr);
	}
	// Apply changes
	// Не сбрасываем кастомный заголовок обратно на kTitleBase если SetTitle не пришёл.
	if (!newTitle.empty()) rec->titleOverride = newTitle;
	if (newMode != ShowPanelMode::Unset) rec->panelMode = newMode;
	if (navigate && !url.empty()) rec->lastUrl = url; // actual navigation performed elsewhere for now
	return rec;
}

void PurgeDeadInstances()
{
	for (auto it = g_instances.begin(); it != g_instances.end(); ) {
		WebViewInstanceRecord* r = it->second.get();
#ifdef _WIN32
		const bool dead = (!r->hwnd || !IsWindow(r->hwnd)) && r->controller==nullptr && r->webview==nullptr;
#else
		const bool dead = (!r->hwnd) && r->webView==nil;
#endif
		if (dead) {
			LogF("[InstancePurge] removing dead record id='%s'", it->first.c_str());
#ifndef _WIN32
			// Снятие KVO наблюдателя теперь инкапсулировано
			if (r->webView) FRZ_RemoveTitleObserverFor(r->webView);
#endif
			it = g_instances.erase(it);
		} else ++it;
	}
}

void SaveInstanceStateAll()
{
	if (!SetExtState) {
		LogRaw("[Persist] Save skipped: SetExtState unavailable");
		return;
	}

	std::vector<std::string> staleIds;
	if (GetExtState) staleIds = SplitPersistedIds(GetExtState(kPersistSection, kPersistInstancesKey));

	std::vector<std::string> savedIds;
	for (auto &kv : g_instances) {
		WebViewInstanceRecord* r = kv.second.get();
		if (!r) continue;

		CaptureLiveWindowState(r);
		const std::string key = MakePersistKey(kv.first);
		const std::string value = SerializeInstanceState(r);
		SetExtState(kPersistSection, key.c_str(), value.c_str(), true);
		savedIds.push_back(kv.first);
		LogF("[Persist] saved id='%s' wantDock=%d dockIdx=%d float=%d bounds=%d (%d,%d %dx%d)",
			kv.first.c_str(), r->wantDockOnCreate, r->lastDockIdx, (int)r->lastDockFloat, (int)r->hasLastFloatBounds,
			r->lastFloatX, r->lastFloatY, r->lastFloatW, r->lastFloatH);
	}

	SetExtState(kPersistSection, kPersistInstancesKey, JoinPersistedIds(savedIds).c_str(), true);
	if (DeleteExtState) {
		for (const auto& staleId : staleIds) {
			if (!HasId(savedIds, staleId)) {
				const std::string key = MakePersistKey(staleId);
				DeleteExtState(kPersistSection, key.c_str(), true);
			}
		}
	}
}

void LoadInstanceStateAll()
{
	if (!GetExtState) {
		LogRaw("[Persist] Load skipped: GetExtState unavailable");
		return;
	}

	std::vector<std::string> ids = SplitPersistedIds(GetExtState(kPersistSection, kPersistInstancesKey));
	if (HasExtState) {
		const std::string defaultKey = MakePersistKey("wv_default");
		if (HasExtState(kPersistSection, defaultKey.c_str()) && !HasId(ids, "wv_default")) {
			ids.push_back("wv_default");
		}
	}

	for (const auto& id : ids) {
		const std::string key = MakePersistKey(id);
		const char* raw = GetExtState(kPersistSection, key.c_str());
		if (!raw || !*raw) continue;

		WebViewInstanceRecord* rec = EnsureInstanceAndMaybeNavigate(id, std::string(), false, std::string(), ShowPanelMode::Unset);
		if (!rec) continue;
		if (!DeserializeInstanceState(raw, rec)) continue;

		LogF("[Persist] loaded id='%s' wantDock=%d dockIdx=%d float=%d bounds=%d (%d,%d %dx%d)",
			id.c_str(), rec->wantDockOnCreate, rec->lastDockIdx, (int)rec->lastDockFloat, (int)rec->hasLastFloatBounds,
			rec->lastFloatX, rec->lastFloatY, rec->lastFloatW, rec->lastFloatH);
	}

	WebViewInstanceRecord* def = GetInstanceById("wv_default");
	if (def) {
		if (def->wantDockOnCreate >= 0) g_want_dock_on_create = def->wantDockOnCreate;
		g_last_dock_idx = def->lastDockIdx;
		g_last_dock_float = def->lastDockFloat;
	}
}
