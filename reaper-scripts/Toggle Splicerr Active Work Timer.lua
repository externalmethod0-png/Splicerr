local get_state = reaper.REAGIT_GetProjectActiveTimerEnabled or reaper.API_REAGIT_GetProjectActiveTimerEnabled
local toggle_state = reaper.REAGIT_ToggleProjectActiveTimer or reaper.API_REAGIT_ToggleProjectActiveTimer

if not get_state or not toggle_state then
  reaper.ShowMessageBox(
    "Splicerr timer API is unavailable. Load the current reaper_splicerr build first.",
    "Splicerr",
    0
  )
  return
end

local next_state = toggle_state()
if next_state < 0 then
  reaper.ShowMessageBox(
    "Splicerr could not toggle the active work timer.",
    "Splicerr",
    0
  )
  return
end

local _, _, section_id, command_id = reaper.get_action_context()
if command_id and command_id ~= -1 and reaper.SetToggleCommandState and reaper.RefreshToolbar2 then
  reaper.SetToggleCommandState(section_id, command_id, next_state > 0 and 1 or 0)
  reaper.RefreshToolbar2(section_id, command_id)
end
