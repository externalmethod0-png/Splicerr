-- Splicerr installer / updater
--
-- Run this once from REAPER (Actions -> Load ReaScript...). It registers the
-- Splicerr repository in ReaPack; after that every future Splicerr update
-- arrives through ReaPack -> Synchronize packages like any other extension.

local REPOSITORY_NAME = "Splicerr"
local REPOSITORY_URL =
  "https://raw.githubusercontent.com/externalmethod0-png/Splicerr/main/index.xml"

local function abort(message)
  reaper.MB(message, "Splicerr installer", 0)
end

if not reaper.ReaPack_AddSetRepository then
  abort(
    "ReaPack is not installed in this REAPER.\n\n" ..
    "Install ReaPack first (https://reapack.com), restart REAPER, " ..
    "then run this script again."
  )
  return
end

local added, addError =
  reaper.ReaPack_AddSetRepository(REPOSITORY_NAME, REPOSITORY_URL, true, 1)

if not added then
  abort("Could not register the Splicerr repository:\n\n" .. tostring(addError))
  return
end

reaper.ReaPack_ProcessQueue(true)

abort(
  "The Splicerr repository is now registered in ReaPack.\n\n" ..
  "Next: ReaPack -> Browse packages -> search for \"Splicerr\" -> Install.\n" ..
  "REAPER extensions only load at startup, so restart REAPER afterwards.\n\n" ..
  "Later updates: ReaPack -> Synchronize packages."
)
