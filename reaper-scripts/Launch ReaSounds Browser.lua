local navigate = reaper.WEBVIEW_Navigate or reaper.API_WEBVIEW_Navigate

if not navigate then
  reaper.ShowMessageBox(
    table.concat({
      "Bundled ReaSounds host is not loaded in REAPER.",
      "",
      "Build and copy the current DLL into REAPER/UserPlugins first:",
      "reaper_reasounds.dll",
    }, "\n"),
    "ReaSounds",
    0
  )
  return
end

local options = [[{
  "InstanceId":"wv_reasounds",
  "SetTitle":"ReaSounds",
  "ShowPanel":"always"
}]]

navigate("reasounds://app", options)
