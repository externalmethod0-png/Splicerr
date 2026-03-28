local navigate = reaper.WEBVIEW_Navigate or reaper.API_WEBVIEW_Navigate

local function join_path(...)
  local sep = package.config and package.config:sub(1, 1) or "/"
  local parts = { ... }
  return table.concat(parts, sep)
end

local function file_exists(path)
  local file = io.open(path, "rb")
  if not file then
    return false
  end
  file:close()
  return true
end

local function current_script_dir()
  local info = debug.getinfo(1, "S")
  local source = info and info.source or ""
  if source:sub(1, 1) == "@" then
    source = source:sub(2)
  end
  return source:match("^(.*)[/\\][^/\\]+$") or ""
end

local function encode_path_component(value)
  return (value:gsub("([^%w%-%._~/%:])", function(char)
    return string.format("%%%02X", string.byte(char))
  end))
end

local function to_file_url(path)
  local normalized = path:gsub("\\", "/")
  local encoded = encode_path_component(normalized)

  if encoded:match("^%a:/") then
    return "file:///" .. encoded
  end

  if encoded:sub(1, 1) == "/" then
    return "file://" .. encoded
  end

  return "file:///" .. encoded
end

local script_dir = current_script_dir()
local bundled_web_root = join_path(script_dir, "reagit-web")
local bundled_index = join_path(bundled_web_root, "index.html")
local bundled_plugins = join_path(script_dir, "UserPlugins")

if not navigate then
  local message = {
    "Bundled reaper_webview host is not loaded in REAPER.",
    "",
    "Copy these files into your REAPER UserPlugins folder and restart REAPER:",
    join_path(bundled_plugins, "reaper_webview.dll"),
  }

  reaper.ShowMessageBox(table.concat(message, "\n"), "Splicerr", 0)
  return
end

if not file_exists(bundled_index) then
  reaper.ShowMessageBox(
    table.concat({
      "Splicerr bundle is incomplete.",
      "",
      "Expected UI entry:",
      bundled_index,
    }, "\n"),
    "Splicerr",
    0
  )
  return
end

local options = [[{
  "InstanceId":"wv_reagit",
  "SetTitle":"Splicerr",
  "ShowPanel":"always"
}]]

navigate(to_file_url(bundled_index), options)
