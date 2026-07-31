// Reaper WebView Plugin
// (c) Andrew "SadFrozz" Brodsky
// 2025 and later
// webview_win.cpp
// Edge WebView2 for Windows implementation

#ifdef _WIN32

#define RWV_WITH_WEBVIEW2 1
#include "predef.h"

#include <shlwapi.h>
#include <direct.h>
#include <cctype>
#include <thread>
#pragma comment(lib, "Shlwapi.lib")

#include "bridge.h"
#include "embedded_splicerr.h"
#include "log.h"
#include "globals.h"
#include "helpers.h"
#include "webview.h"

// Additional forward declarations / externs required by accelerator handler logic
extern void EnsureFindBarCreated(HWND hwnd); // defined in main.mm
extern void WinFindNavigate(struct WebViewInstanceRecord* rec, bool forward); // main.mm
extern bool g_findEnterActive; // navigation suppression flags from main.mm
extern DWORD g_findLastEnterTick;

// Shim: main.mm keeps real creation logic static. We provide a minimal forwarder that forces
// layout update to ensure bar exists when accelerator triggers before explicit toggle.
// If later we refactor creation into shared TU, this shim can be removed.
static void RWV_WinEnsureFindBarShim(HWND host)
{
  if (!host) return; WebViewInstanceRecord* rec = GetInstanceByHwnd(host); if (!rec) return; 
  if (rec->findBarWnd && IsWindow(rec->findBarWnd)) return; // already have
  // Force layout path which internally calls static EnsureFindBarCreated
  bool titleVisible = (rec->titleBar && IsWindow(rec->titleBar) && IsWindowVisible(rec->titleBar));
  LayoutTitleBarAndWebView(host, titleVisible);
}

// forward (panel layout kept in main.mm)
void LayoutTitleBarAndWebView(HWND hwnd, bool titleVisible);
// Forward declaration for updating find counters (implemented in main.mm)
void UpdateFindCounter(WebViewInstanceRecord* rec);

// Helper to escape a string for single-quoted JS literal
static std::wstring JSStringEscape(const std::string& s)
{
  std::wstring out; out.reserve(s.size());
  for (char c : s) {
    switch(c) {
      case '\\': out += L"\\\\"; break;
      case '\'': out += L"\\'"; break;
      case '\n': out += L"\\n"; break;
      case '\r': break; // skip
      default: out.push_back((wchar_t)(unsigned char)c); break;
    }
  }
  return out;
}

using Microsoft::WRL::Callback;

static constexpr const char* kLocalAppHostName = "surfaces-graphql.splice.com";
static constexpr const char* kLocalAppIndexUrl = "https://surfaces-graphql.splice.com/";

static std::string ToLowerAscii(std::string value);

static bool TryDispatchAsyncBridgeRequest(
  ICoreWebView2* sender,
  HWND hwnd,
  const std::string& requestJson,
  bool allowPrivilegedCalls)
{
  if (!sender || !IsWindow(hwnd) || !allowPrivilegedCalls)
  {
    return false;
  }

  if (requestJson.find("\"kind\":\"request\"") == std::string::npos ||
      requestJson.find("\"method\":\"HttpRequest\"") == std::string::npos)
  {
    return false;
  }

  sender->AddRef();
  std::thread([sender, hwnd, requestJson, allowPrivilegedCalls]() {
    std::string responseJson;
    const bool handled =
      HandleSplicerrBridgeRequestJson(
        requestJson,
        responseJson,
        allowPrivilegedCalls);

    if (!handled || responseJson.empty())
    {
      sender->Release();
      return;
    }

    auto* payload = new DeferredBridgeResponse();
    payload->webview = sender;
    payload->responseJson = std::move(responseJson);

    if (!PostMessage(hwnd, WM_RWV_BRIDGE_RESPONSE_READY, 0, reinterpret_cast<LPARAM>(payload)))
    {
      payload->webview->Release();
      delete payload;
    }
  }).detach();

  return true;
}

static std::string GetLocalAppRequestPath(const std::string& uri)
{
  const std::string prefix = std::string("https://") + kLocalAppHostName;
  if (uri.rfind(prefix, 0) != 0)
  {
    return {};
  }

  std::string path = uri.substr(prefix.size());
  const size_t queryPos = path.find_first_of("?#");
  if (queryPos != std::string::npos)
  {
    path.resize(queryPos);
  }

  if (path.empty())
  {
    path = "/";
  }

  return path;
}

static std::string GetLocalAppFileExtension(const std::string& requestPath)
{
  const size_t slashPos = requestPath.find_last_of('/');
  const std::string fileName = slashPos == std::string::npos
    ? requestPath
    : requestPath.substr(slashPos + 1);

  const size_t dotPos = fileName.find_last_of('.');
  if (dotPos == std::string::npos)
  {
    return {};
  }

  return ToLowerAscii(fileName.substr(dotPos + 1));
}

static bool ShouldBypassLocalAppRequest(const std::string& requestPath)
{
  return requestPath == "/graphql" ||
    requestPath.rfind("/graphql?", 0) == 0 ||
    requestPath.rfind("/cdn-cgi/", 0) == 0;
}

static std::string GetLocalAppMimeType(const std::string& requestPath)
{
  const std::string extension = GetLocalAppFileExtension(requestPath);

  if (extension == "html") return "text/html; charset=utf-8";
  if (extension == "js" || extension == "mjs") return "application/javascript; charset=utf-8";
  if (extension == "css") return "text/css; charset=utf-8";
  if (extension == "json") return "application/json; charset=utf-8";
  if (extension == "svg") return "image/svg+xml";
  if (extension == "png") return "image/png";
  if (extension == "jpg" || extension == "jpeg") return "image/jpeg";
  if (extension == "gif") return "image/gif";
  if (extension == "webp") return "image/webp";
  if (extension == "ico") return "image/x-icon";
  if (extension == "woff") return "font/woff";
  if (extension == "woff2") return "font/woff2";
  if (extension == "ttf") return "font/ttf";
  if (extension == "map") return "application/json; charset=utf-8";

  return "application/octet-stream";
}

static bool ShouldServeLocalAppIndexFallback(const std::string& requestPath)
{
  if (requestPath.empty() || requestPath == "/" || requestPath == "/index.html")
  {
    return true;
  }

  if (requestPath.rfind("/_app/", 0) == 0)
  {
    return false;
  }

  if (requestPath.find("/_app/") != std::string::npos)
  {
    return false;
  }

  return GetLocalAppFileExtension(requestPath).empty();
}

static std::string NormalizeLocalAppAssetPath(const std::string& requestPath)
{
  const bool serveIndexFallback = ShouldServeLocalAppIndexFallback(requestPath);
  if (serveIndexFallback)
  {
    return "/index.html";
  }

  std::string normalizedPath = requestPath;
  if (normalizedPath.empty())
  {
    normalizedPath = "/";
  }

  while (!normalizedPath.empty() && normalizedPath.front() == '/')
  {
    normalizedPath.erase(normalizedPath.begin());
  }

  if (normalizedPath.empty() ||
      normalizedPath.find("..") != std::string::npos ||
      normalizedPath.find(':') != std::string::npos ||
      normalizedPath.find('\\') != std::string::npos)
  {
    return {};
  }

  return std::string("/") + normalizedPath;
}

static bool TryServeLocalAppRequest(
  WebViewInstanceRecord* rec,
  ICoreWebView2WebResourceRequestedEventArgs* args)
{
  if (!rec || !rec->environment || !args)
  {
    return false;
  }

  Microsoft::WRL::ComPtr<ICoreWebView2WebResourceRequest> request;
  if (FAILED(args->get_Request(&request)) || !request)
  {
    return false;
  }

  wil::unique_cotaskmem_string uri;
  if (FAILED(request->get_Uri(&uri)) || !uri)
  {
    return false;
  }

  const std::string requestUri = Narrow(std::wstring(uri.get()));
  const std::string requestPath = GetLocalAppRequestPath(requestUri);
  if (requestPath.empty())
  {
    return false;
  }

  if (ShouldBypassLocalAppRequest(requestPath))
  {
    return false;
  }

  const std::string assetPath = NormalizeLocalAppAssetPath(requestPath);
  const EmbeddedSplicerrAsset* asset = assetPath.empty()
    ? nullptr
    : GetEmbeddedSplicerrAsset(assetPath);
  if (!asset)
  {
    LogF("[LocalApp] unresolved embedded asset uri='%s' path='%s' asset='%s'",
      requestUri.c_str(),
      requestPath.c_str(),
      assetPath.c_str());
    return false;
  }

  Microsoft::WRL::ComPtr<IStream> responseStream;
  responseStream.Attach(SHCreateMemStream(
    asset->data,
    static_cast<UINT>(asset->size)));
  if (!responseStream)
  {
    LogF("[LocalApp] SHCreateMemStream failed for embedded asset '%s'", asset->path);
    return false;
  }

  const std::wstring headers = Widen(
    std::string("Content-Type: ") +
    (asset->mime_type ? asset->mime_type : GetLocalAppMimeType(requestPath)) +
    "\r\nCache-Control: no-cache\r\n");

  Microsoft::WRL::ComPtr<ICoreWebView2WebResourceResponse> response;
  const HRESULT hr = rec->environment->CreateWebResourceResponse(
    responseStream.Get(),
    200,
    L"OK",
    headers.c_str(),
    &response);
  if (FAILED(hr) || !response)
  {
    LogF("[LocalApp] CreateWebResourceResponse failed hr=0x%lX asset='%s'",
      (long)hr,
      asset->path);
    return false;
  }

  args->put_Response(response.Get());
  LogF("[LocalApp] served uri='%s' from embedded asset '%s'", requestUri.c_str(), asset->path);
  return true;
}

static std::string ToLowerAscii(std::string value)
{
  for (char& ch : value)
  {
    ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
  }
  return value;
}

static bool IsTrustedSplicerrDocumentUri(const std::string& uri)
{
  return uri == "about:blank" ||
    uri.rfind("https://surfaces-graphql.splice.com/", 0) == 0 ||
    uri.rfind("https://splicerr.local/", 0) == 0 ||
    IsEmbeddedSplicerrUrl(uri);
}

static bool IsExplicitlyUntrustedSplicerrDocumentUri(const std::string& uri)
{
  const std::string loweredUri = ToLowerAscii(uri);

  if (loweredUri.empty() || IsTrustedSplicerrDocumentUri(loweredUri))
  {
    return false;
  }

  return loweredUri.rfind("http://", 0) == 0 ||
    loweredUri.rfind("https://", 0) == 0 ||
    loweredUri.rfind("file://", 0) == 0 ||
    loweredUri.rfind("ftp://", 0) == 0 ||
    loweredUri.rfind("about:", 0) == 0 ||
    loweredUri.rfind("javascript:", 0) == 0;
}

static void SetBridgeTrustForTarget(WebViewInstanceRecord* rec, const std::string& target)
{
  if (!rec) return;
  rec->bridgeTrustedPage = IsEmbeddedSplicerrUrl(target);
}

static bool ResolveTrustedBridgeMessageSource(WebViewInstanceRecord* rec, const std::string& sourceUri)
{
  if (!rec) return false;

  if (sourceUri.empty() || sourceUri == "about:blank")
  {
    return rec->bridgeTrustedPage;
  }

  if (IsTrustedSplicerrDocumentUri(sourceUri))
  {
    rec->bridgeTrustedPage = true;
    return true;
  }

  if (IsExplicitlyUntrustedSplicerrDocumentUri(sourceUri))
  {
    rec->bridgeTrustedPage = false;
    return false;
  }

  return rec->bridgeTrustedPage;
}

static HRESULT LoadSplicerrOrNavigate(ICoreWebView2* webView, const std::string& url)
{
  if (!webView)
  {
    return E_POINTER;
  }

  if (IsEmbeddedSplicerrUrl(url))
  {
    return webView->Navigate(Widen(kLocalAppIndexUrl).c_str());
  }

  return webView->Navigate(Widen(url).c_str());
}

void StartWebView(HWND hwnd, const std::string& initial_url)
{
  if (!g_com_initialized)
  {
    HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    g_com_initialized = SUCCEEDED(hr);
    LogF("CoInitializeEx -> 0x%lX (ok=%d)", (long)hr, (int)g_com_initialized);
  }

  const char* res = GetResourcePath ? GetResourcePath() : nullptr;
  std::string base = (res && *res) ? std::string(res) : ".";
  std::string udf  = base + "\\SplicerrWebView2Data";
  LogF("userDataFolder: %s", udf.c_str());
  _mkdir(udf.c_str());

  LPWSTR ver = nullptr;
  HRESULT hrVer = GetAvailableCoreWebView2BrowserVersionString(nullptr, &ver);
  LogF("GetAvailableCoreWebView2BrowserVersionString -> hr=0x%lX ver=%S", (long)hrVer, ver ? ver : L"(null)");
  if (ver) CoTaskMemFree(ver);

  std::string initialTarget = initial_url.empty() ? std::string(GetEmbeddedSplicerrUrl()) : initial_url;
  std::string activeId = g_instanceId.empty()?std::string("wv_default"):g_instanceId;
  std::wstring wudf(udf.begin(), udf.end());

  LogRaw("Start WebView2 environment...");
  HRESULT hrEnv = CreateCoreWebView2EnvironmentWithOptions(nullptr, wudf.c_str(), nullptr,
    Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
  [hwnd, initialTarget, activeId](HRESULT result, ICoreWebView2Environment* env)->HRESULT
  {
        LogF("[EnvCompleted] hr=0x%lX env=%p", (long)result, (void*)env);
        if (FAILED(result) || !env) return S_OK;

        env->CreateCoreWebView2Controller(hwnd,
          Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
            [hwnd, initialTarget, activeId, env](HRESULT result, ICoreWebView2Controller* controller)->HRESULT
            {
              LogF("[ControllerCompleted] hr=0x%lX controller=%p", (long)result, (void*)controller);
              if (!controller) return S_OK;
              wil::com_ptr<ICoreWebView2> localWebView;
              controller->get_CoreWebView2(&localWebView);

              // Store into instance record
              WebViewInstanceRecord* rec = GetInstanceById(activeId);
              if (rec) {
                // Release any previous pointers before overwriting (should normally be null for first creation)
                if (rec->controller) { rec->controller->Release(); rec->controller = nullptr; }
                if (rec->webview)    { rec->webview->Release();    rec->webview = nullptr; }
                if (rec->environment) { rec->environment->Release(); rec->environment=nullptr; }
                rec->controller = controller; if (rec->controller) rec->controller->AddRef();
                rec->webview    = localWebView.Get(); if (rec->webview) rec->webview->AddRef();
                if (env) { env->AddRef(); rec->environment = env; }
                if (!rec->hwnd) rec->hwnd = hwnd;
              }
              else {
                LogF("[ControllerCompleted] instance '%s' not found, releasing controller immediately", activeId.c_str());
                controller->Close();
                return S_OK;
              }

              if (localWebView)
              {
                // Subscribe to controller focus events for more reliable multi-dock focus tracking
                if (rec && rec->controller) {
                  auto gotCb = Microsoft::WRL::Callback<ICoreWebView2FocusChangedEventHandler>(
                    [rec](ICoreWebView2Controller* /*sender*/, IUnknown* /*args*/) -> HRESULT {
                      UpdateFocusChain(rec->id);
                      LogF("[FocusEvt] GotFocus id='%s' tick=%lu", rec->id.c_str(), (unsigned long)rec->lastFocusTick);
                      return S_OK;
                    });
                  EventRegistrationToken tok1{}; if (SUCCEEDED(rec->controller->add_GotFocus(gotCb.Get(), (EventRegistrationToken*)&tok1))) rec->gotFocusToken = *(WebViewInstanceRecord::EventRegistrationToken*)&tok1;
                  auto lostCb = Microsoft::WRL::Callback<ICoreWebView2FocusChangedEventHandler>(
                    [rec](ICoreWebView2Controller* /*sender*/, IUnknown* /*args*/) -> HRESULT {
                      // LostFocus not always essential, but we log for diagnostics (do NOT update lastFocusTick)
                      LogF("[FocusEvt] LostFocus id='%s'", rec->id.c_str());
                      return S_OK;
                    });
                  EventRegistrationToken tok2{}; rec->controller->add_LostFocus(lostCb.Get(), (EventRegistrationToken*)&tok2); rec->lostFocusToken = *(WebViewInstanceRecord::EventRegistrationToken*)&tok2;
                }
                // Intercept Ctrl+F via AcceleratorKeyPressed to suppress default WebView find dialog
                if (rec && rec->controller) {
                  EventRegistrationToken accelTok{};
                  rec->controller->add_AcceleratorKeyPressed(Callback<ICoreWebView2AcceleratorKeyPressedEventHandler>(
                    [rec](ICoreWebView2Controller* /*sender*/, ICoreWebView2AcceleratorKeyPressedEventArgs* args)->HRESULT {
                      COREWEBVIEW2_KEY_EVENT_KIND kind; if (FAILED(args->get_KeyEventKind(&kind))) return S_OK;
                      if (kind != COREWEBVIEW2_KEY_EVENT_KIND_KEY_DOWN && kind != COREWEBVIEW2_KEY_EVENT_KIND_SYSTEM_KEY_DOWN) return S_OK;
                      UINT key=0; args->get_VirtualKey(&key);
                      INT modifiers=0; args->get_KeyEventLParam(&modifiers); // modifiers not directly exposed; use GetKeyState as fallback
                      bool ctrl = (GetKeyState(VK_CONTROL)&0x8000)!=0;
                      bool shift = (GetKeyState(VK_SHIFT)&0x8000)!=0;
                      if (ctrl && (key=='F' || key=='f')) {
                        // Mark handled to suppress default dialog
                        args->put_Handled(TRUE);
                        // Show or navigate find bar
                        if (!rec->showFindBar) {
                          rec->showFindBar = true; LogRaw("[AccelCtrlF] show find bar");
                          bool titleVisible = (rec->titleBar && IsWindow(rec->titleBar) && IsWindowVisible(rec->titleBar));
                          LayoutTitleBarAndWebView(rec->hwnd, titleVisible);
                          RWV_WinEnsureFindBarShim(rec->hwnd);
                          if (rec->findEdit && IsWindow(rec->findEdit)) { SetFocus(rec->findEdit); SendMessageW(rec->findEdit, EM_SETSEL, 0, -1); }
                        } else {
                          RWV_WinEnsureFindBarShim(rec->hwnd);
                          if (rec->findEdit && IsWindow(rec->findEdit)) SetFocus(rec->findEdit);
                          g_findEnterActive = true; g_findLastEnterTick = GetTickCount();
                          WinFindNavigate(rec, !shift);
                          LogF("[AccelCtrlF] nav %s query='%s'", shift?"prev":"next", rec->findQuery.c_str());
                          if (rec->findEdit && IsWindow(rec->findEdit)) SendMessageW(rec->findEdit, EM_SETSEL, (WPARAM)-1, (LPARAM)-1);
                        }
                        // Update focus chain explicitly (user intent is on this instance)
                        UpdateFocusChain(rec->id);
                      }
                      return S_OK;
                    }
                  ).Get(), &accelTok);
                }
                // Try to acquire native Find interface once controller/webview ready
                WebViewInstanceRecord* recAcquire = GetInstanceById(activeId);
                if (recAcquire && recAcquire->webview) {
                  // Query latest extended interface that exposes get_Find (ICoreWebView2_28 onwards). We use raw QueryInterface by IID.
                  // The header might not expose symbolic name; use documented IID via __uuidof trick if available, else skip.
                  // Simplified: attempt to QI for ICoreWebView2_28 by GUID (fallback: ignore if not found).
                  // NOTE: If newer SDK not available in this header subset, this will safely fail.
                  struct ICoreWebView2_28; // forward (avoid including heavy sections)
                  // We cannot directly use __uuidof(ICoreWebView2_28) without full declaration; skip until WinEnsureNativeFind.
                }
                wil::com_ptr<ICoreWebView2Settings> settings;
                if (SUCCEEDED(localWebView->get_Settings(&settings)) && settings)
                  settings->put_AreDefaultContextMenusEnabled(FALSE);

                localWebView->AddWebResourceRequestedFilter(
                  Widen(std::string("https://") + kLocalAppHostName + "/*").c_str(),
                  COREWEBVIEW2_WEB_RESOURCE_CONTEXT_ALL);
                localWebView->add_WebResourceRequested(
                  Callback<ICoreWebView2WebResourceRequestedEventHandler>(
                    [activeId](ICoreWebView2*, ICoreWebView2WebResourceRequestedEventArgs* args)->HRESULT
                    {
                      if (WebViewInstanceRecord* recResource = GetInstanceById(activeId))
                      {
                        TryServeLocalAppRequest(recResource, args);
                      }
                      return S_OK;
                    }).Get(),
                  nullptr);

                // JS bridge: ПКМ из WebView2 -> локальное меню (без JS find fallback)
                {
                  const std::wstring bridgeBootstrap = Widen(GetSplicerrBridgeBootstrapScript());
                  static const wchar_t* kFRZCtxJS = LR"JS(
                    window.addEventListener('contextmenu', function(e){
                      e.preventDefault();
                      var scale = window.devicePixelRatio || 1;
                      var px = Math.round(e.screenX * scale);
                      var py = Math.round(e.screenY * scale);
                      var s = 'CTX|' + px + '|' + py;
                      if (window.chrome && window.chrome.webview) window.chrome.webview.postMessage(s);
                    }, true);
                  )JS";
                  localWebView->AddScriptToExecuteOnDocumentCreated(
                    bridgeBootstrap.c_str(),
                    Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(
                      [](HRESULT /*ec*/, PCWSTR /*id*/) -> HRESULT { return S_OK; }
                    ).Get());
                  localWebView->AddScriptToExecuteOnDocumentCreated(
                    kFRZCtxJS,
                    Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(
                      [](HRESULT /*ec*/, PCWSTR /*id*/) -> HRESULT { return S_OK; }
                    ).Get());
                }

                // Receive 'CTX|x|y' и показать локальное меню
                localWebView->add_WebMessageReceived(
                  Callback<ICoreWebView2WebMessageReceivedEventHandler>(
                    [hwnd, activeId](ICoreWebView2* sender, ICoreWebView2WebMessageReceivedEventArgs* args)->HRESULT {
                      wil::unique_cotaskmem_string json;
                      if (SUCCEEDED(args->get_WebMessageAsJson(&json)) && json) {
                        std::string messageJson = Narrow(std::wstring(json.get()));
                        std::string maybeString = messageJson;
                        if (!maybeString.empty() && maybeString.front()=='"' && maybeString.back()=='"') {
                          maybeString = maybeString.substr(1, maybeString.size()-2);
                        }
                        if (maybeString.rfind("CTX|", 0) == 0) {
                          int sx=0, sy=0;
                          #ifdef _WIN32
                            sscanf_s(maybeString.c_str()+4, "%d|%d", &sx, &sy);
                          #else
                            sscanf(maybeString.c_str()+4, "%d|%d", &sx, &sy);
                          #endif
                          PostMessage(hwnd, WM_CONTEXTMENU, (WPARAM)hwnd, MAKELPARAM(sx, sy));
                          return S_OK;
                        }

                        wil::unique_cotaskmem_string source;
                        bool allowPrivilegedCalls = false;
                        WebViewInstanceRecord* messageOwner = GetInstanceById(activeId);
                        if (!messageOwner) {
                          messageOwner = GetInstanceByHwnd(hwnd);
                        }
                        if (SUCCEEDED(args->get_Source(&source)) && source) {
                          allowPrivilegedCalls = ResolveTrustedBridgeMessageSource(
                            messageOwner,
                            Narrow(std::wstring(source.get())));
                        } else {
                          allowPrivilegedCalls = ResolveTrustedBridgeMessageSource(messageOwner, {});
                        }

                        std::string responseJson;
                        if (TryDispatchAsyncBridgeRequest(sender, hwnd, messageJson, allowPrivilegedCalls)) {
                          return S_OK;
                        }

                        if (HandleSplicerrBridgeRequestJson(messageJson, responseJson, allowPrivilegedCalls) && !responseJson.empty()) {
                          sender->PostWebMessageAsJson(Widen(responseJson).c_str());
                        }
                      }
                      return S_OK;
                    }).Get(), nullptr);

                // Глушим дефолтное контекстное меню Edge
                Microsoft::WRL::ComPtr<ICoreWebView2_13> wv13;
                if (localWebView && SUCCEEDED(localWebView.Get()->QueryInterface(IID_PPV_ARGS(&wv13)))) {
                  wv13->add_ContextMenuRequested(
                    Callback<ICoreWebView2ContextMenuRequestedEventHandler>(
                      [](ICoreWebView2*, ICoreWebView2ContextMenuRequestedEventArgs* args)->HRESULT {
                        args->put_Handled(TRUE);
                        return S_OK;
                      }).Get(),
                    nullptr);
                }

                localWebView->add_DocumentTitleChanged(
                  Callback<ICoreWebView2DocumentTitleChangedEventHandler>(
                    [activeId, hwnd](ICoreWebView2*, IUnknown*)->HRESULT
                    {
                      WebViewInstanceRecord* r = GetInstanceById(activeId);
                      HWND target = (r && r->hwnd && IsWindow(r->hwnd)) ? r->hwnd : (IsWindow(hwnd)?hwnd:NULL);
                      if (target) PostMessage(target, WM_RWV_DEFERRED_TITLE_UPDATE, 0, 0); else LogF("[CallbackSkip] TitleChanged dead hwnd activeId='%s'", activeId.c_str());
                      return S_OK;
                    }).Get(), nullptr);

                localWebView->add_NavigationStarting(
                  Callback<ICoreWebView2NavigationStartingEventHandler>(
                    [activeId, hwnd](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args)->HRESULT
                    {
                      wil::unique_cotaskmem_string uri;
                      WebViewInstanceRecord* r = GetInstanceById(activeId);
                      if (args && SUCCEEDED(args->get_Uri(&uri)) && uri) {
                        const std::string sourceUri = Narrow(std::wstring(uri.get()));
                        LogF("[NavigationStarting] %s", sourceUri.c_str());
                        if (r && IsTrustedSplicerrDocumentUri(sourceUri)) {
                          r->bridgeTrustedPage = true;
                        } else if (r && IsExplicitlyUntrustedSplicerrDocumentUri(sourceUri)) {
                          r->bridgeTrustedPage = false;
                        }
                      }
                      return S_OK;
                    }).Get(), nullptr);

                localWebView->add_NavigationCompleted(
                  Callback<ICoreWebView2NavigationCompletedEventHandler>(
                    [activeId, hwnd](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args)->HRESULT
                    {
                      BOOL ok = FALSE; if (args) args->get_IsSuccess(&ok);
                      COREWEBVIEW2_WEB_ERROR_STATUS st = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
                      if (args) args->get_WebErrorStatus(&st);
                      LogF("[NavigationCompleted] ok=%d status=%d", (int)ok, (int)st);
                      return S_OK;
                    }).Get(), nullptr);

              }

              RECT rc; GetClientRect(hwnd, &rc);
              LayoutTitleBarAndWebView(hwnd, false);
              controller->put_IsVisible(TRUE);
              LogRaw("Navigate initial URL...");
              WebViewInstanceRecord* recInit = GetInstanceById(activeId);
              if (recInit && recInit->webview) {
                SetBridgeTrustForTarget(recInit, initialTarget);
                HRESULT hrNav = LoadSplicerrOrNavigate(recInit->webview, initialTarget);
                LogF("[NavigateInitial] id='%s' target='%s' hr=0x%lX", activeId.c_str(), initialTarget.c_str(), (long)hrNav);
              }
              UpdateTitlesExtractAndApply(hwnd);
              return S_OK;
            }).Get());
        return S_OK;
      }).Get());
  LogF("CreateCoreWebView2EnvironmentWithOptions returned 0x%lX", (long)hrEnv);
}

// ================= Native Find helpers =================
// Acquire find interface & options lazily
// Forward declare interface so we can QI (full vtbl already in included header).
struct ICoreWebView2_28;

// Helper to update counter labels (implemented in main.mm for Windows)

static void WinNativeFindUpdateCounters(WebViewInstanceRecord* rec)
{
  if (!rec || !rec->nativeFind) return;
  INT32 idx=0, total=0;
  HRESULT hrIdx = rec->nativeFind->get_ActiveMatchIndex(&idx);
  rec->nativeFind->get_MatchCount(&total);
  if (total <= 0) {
    rec->findCurrentIndex = 0; rec->findTotalMatches = 0;
  } else {
    rec->findTotalMatches = (int)total;
    // Docs: ActiveMatchIndex starts at 1, returns -1 if none.
    if (FAILED(hrIdx) || idx <= 0) rec->findCurrentIndex = 0; else rec->findCurrentIndex = (int)idx;
    if (rec->findCurrentIndex > rec->findTotalMatches) rec->findCurrentIndex = rec->findTotalMatches;
  }
  UpdateFindCounter(rec);
}

void WinEnsureNativeFind(WebViewInstanceRecord* rec)
{
  if (!rec || rec->nativeFind || !rec->webview) return;
  Microsoft::WRL::ComPtr<ICoreWebView2_28> wv28;
  if (FAILED(rec->webview->QueryInterface(IID_PPV_ARGS(&wv28))) || !wv28) {
    LogRaw("[FindNative] ICoreWebView2_28 not supported (no native find)");
    return;
  }
  if (FAILED(wv28->get_Find(&rec->nativeFind)) || !rec->nativeFind) {
    LogRaw("[FindNative] get_Find failed");
    return;
  }
  // Try to create initial options via Environment15 factory (will recreate per Start as needed)
  if (rec->environment && !rec->nativeFindOpts) {
    Microsoft::WRL::ComPtr<ICoreWebView2Environment15> env15;
    if (SUCCEEDED(rec->environment->QueryInterface(IID_PPV_ARGS(&env15))) && env15) {
      ICoreWebView2FindOptions* tmp = nullptr;
      HRESULT hrCF = env15->CreateFindOptions(&tmp);
      if (SUCCEEDED(hrCF) && tmp) {
        rec->nativeFindOpts = tmp; // keep
        LogF("[FindNative] initial CreateFindOptions hr=0x%lX opts=%p", (long)hrCF, (void*)rec->nativeFindOpts);
      } else {
        LogF("[FindNative] CreateFindOptions failed hr=0x%lX", (long)hrCF);
      }
    } else {
      LogRaw("[FindNative] Environment15 not available (no CreateFindOptions)");
    }
  }
  LogRaw("[FindNative] acquired ICoreWebView2Find (events subscribe)");
  // Subscribe events
  auto hr1 = rec->nativeFind->add_ActiveMatchIndexChanged(Callback<ICoreWebView2FindActiveMatchIndexChangedEventHandler>(
    [rec](ICoreWebView2Find*, IUnknown*)->HRESULT { WinNativeFindUpdateCounters(rec); return S_OK; }
  ).Get(), (EventRegistrationToken*)&rec->nativeFindActiveToken);
  auto hr2 = rec->nativeFind->add_MatchCountChanged(Callback<ICoreWebView2FindMatchCountChangedEventHandler>(
    [rec](ICoreWebView2Find*, IUnknown*)->HRESULT { WinNativeFindUpdateCounters(rec); return S_OK; }
  ).Get(), (EventRegistrationToken*)&rec->nativeFindCountToken);
  LogF("[FindNative] ready find=%p opts=%p ev1=0x%lX ev2=0x%lX", (void*)rec->nativeFind, (void*)rec->nativeFindOpts, (long)hr1, (long)hr2);
}

void WinFindStartOrUpdate(WebViewInstanceRecord* rec)
{
  if (!rec) return;
  WinEnsureNativeFind(rec);
  if (!rec->nativeFind) { LogRaw("[FindNative] not available (start/update ignored)" ); return; }
  if (rec->findQuery.empty()) {
    if (rec->nativeFindActive) { rec->nativeFind->Stop(); rec->nativeFindActive=false; rec->findCurrentIndex=0; rec->findTotalMatches=0; UpdateFindCounter(rec); }
    return;
  }
  // Always create a fresh options object to guarantee Start sees a "new or modified" instance per docs.
  if (rec->nativeFindOpts) { rec->nativeFindOpts->Release(); rec->nativeFindOpts = nullptr; }
  if (rec->environment) {
    Microsoft::WRL::ComPtr<ICoreWebView2Environment15> env15;
    if (SUCCEEDED(rec->environment->QueryInterface(IID_PPV_ARGS(&env15))) && env15) {
      ICoreWebView2FindOptions* fresh = nullptr; HRESULT hrC = env15->CreateFindOptions(&fresh);
      if (SUCCEEDED(hrC) && fresh) {
        rec->nativeFindOpts = fresh;
        // Convert UTF-8 query to UTF-16 for WebView2 FindTerm
        std::wstring wq; if (!rec->findQuery.empty()) {
          int wlen = MultiByteToWideChar(CP_UTF8, 0, rec->findQuery.c_str(), -1, nullptr, 0);
          if (wlen>0) { wq.resize(wlen-1); MultiByteToWideChar(CP_UTF8,0,rec->findQuery.c_str(),-1,(LPWSTR)wq.data(),wlen); }
        }
        rec->nativeFindOpts->put_FindTerm(wq.c_str());
        rec->nativeFindOpts->put_IsCaseSensitive(rec->findCaseSensitive ? TRUE : FALSE);
        rec->nativeFindOpts->put_ShouldHighlightAllMatches(TRUE); // forced
        rec->nativeFindOpts->put_SuppressDefaultFindDialog(TRUE);
        // We do NOT set ShouldMatchWord (leave default false)
      } else {
        LogF("[FindNative] CreateFindOptions (Start) failed hr=0x%lX", (long)hrC);
      }
    } else {
      LogRaw("[FindNative] Environment15 unavailable at Start (cannot create options)");
    }
  }
  if (!rec->nativeFindOpts) { LogRaw("[FindNative] Start aborted (no options)"); return; }
  // If previously active and query changed, stop to start a new session from top
  if (rec->nativeFindActive) rec->nativeFind->Stop();
  rec->nativeFindActive = true;
  HRESULT hrStart = rec->nativeFind->Start(rec->nativeFindOpts, Callback<ICoreWebView2FindStartCompletedHandler>(
    [rec](HRESULT /*result*/) -> HRESULT { /* initial events will follow */ return S_OK; }
  ).Get());
  LogF("[FindNative] Start term='%s' case=%d highlight=1 hr=0x%lX", rec->findQuery.c_str(), (int)rec->findCaseSensitive, (long)hrStart);
}

void WinFindNavigate(WebViewInstanceRecord* rec, bool forward)
{
  if (!rec) return;
  if (!rec->nativeFindActive || !rec->nativeFind) { LogRaw("[FindNative] navigate ignored (inactive)"); return; }
  if (forward) rec->nativeFind->FindNext(); else rec->nativeFind->FindPrevious();
  LogF("[FindNative] Navigate %s", forward?"next":"prev");
}

void WinFindClose(WebViewInstanceRecord* rec)
{
  if (!rec) return;
  if (rec->nativeFind) {
    rec->nativeFind->Stop();
    rec->nativeFindActive = false;
    if (rec->nativeFindActiveToken) rec->nativeFind->remove_ActiveMatchIndexChanged(*(EventRegistrationToken*)&rec->nativeFindActiveToken);
    if (rec->nativeFindCountToken) rec->nativeFind->remove_MatchCountChanged(*(EventRegistrationToken*)&rec->nativeFindCountToken);
    rec->nativeFindActiveToken = 0; rec->nativeFindCountToken=0;
    if (rec->nativeFindOpts) { rec->nativeFindOpts->Release(); rec->nativeFindOpts = nullptr; }
    rec->nativeFind->Release(); rec->nativeFind = nullptr;
    LogRaw("[FindNative] stopped & released");
  }
}

void NavigateExisting(const std::string& url)
{
  // Use active instance id
  std::string activeId = g_instanceId.empty()?std::string("wv_default"):g_instanceId;
  WebViewInstanceRecord* rec = GetInstanceById(activeId);
  if (!rec || !rec->webview) { LogF("[NavigateExisting] active instance '%s' has no webview", activeId.c_str()); return; }
  const std::string target = url.empty() ? std::string(GetEmbeddedSplicerrUrl()) : url;
  SetBridgeTrustForTarget(rec, target);
  HRESULT hr = LoadSplicerrOrNavigate(rec->webview, target);
  LogF("[NavigateExisting] id='%s' target='%s' hr=0x%lX", activeId.c_str(), target.c_str(), (long)hr);
}

void NavigateExistingInstance(const std::string& instanceId, const std::string& url)
{
  WebViewInstanceRecord* rec = GetInstanceById(instanceId);
  if (!rec || !rec->webview) { LogF("[NavigateExistingInstance] instance '%s' has no webview yet", instanceId.c_str()); return; }
  const std::string target = url.empty() ? std::string(GetEmbeddedSplicerrUrl()) : url;
  SetBridgeTrustForTarget(rec, target);
  HRESULT hr = LoadSplicerrOrNavigate(rec->webview, target);
  LogF("[NavigateExistingInstance] id='%s' target='%s' hr=0x%lX", instanceId.c_str(), target.c_str(), (long)hr);
  rec->lastUrl = target;
}

#endif // _WIN32
