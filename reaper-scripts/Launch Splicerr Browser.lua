local navigate = reaper.WEBVIEW_Navigate or reaper.API_WEBVIEW_Navigate

if not navigate then
  reaper.ShowMessageBox(
    table.concat({
      "Bundled Splicerr host is not loaded in REAPER.",
      "",
      "Build and copy the current DLL into REAPER/UserPlugins first:",
      "reaper_splicerr.dll",
    }, "\n"),
    "Splicerr",
    0
  )
  return
end

local options = [[{
  "InstanceId":"wv_splicerr",
  "SetTitle":"Splicerr",
  "ShowPanel":"always"
}]]

navigate("splicerr://app", options)
