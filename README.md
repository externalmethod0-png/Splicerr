# Splicerr

Splicerr is a native REAPER extension for Windows. It embeds a Svelte/WebView UI
into a single `reaper_splicerr.dll` and gives you a Splice-style sample browser
inside REAPER: search, preview playback, WAV render into the project media
folder, native drag-out onto a track, and optional loop fitting to the project
tempo and key.

## Install & Update via ReaPack

**Repository URL**

```
https://raw.githubusercontent.com/externalmethod0-png/Splicerr/main/index.xml
```

**One-click setup**

1. Download [`install_splicerr.lua`](install_splicerr.lua).
2. In REAPER: `Actions -> Show action list -> Load ReaScript...` and run it once.
   It registers the repository in ReaPack for you.
3. `Extensions -> ReaPack -> Browse packages`, search for `Splicerr`, install it.
4. Restart REAPER. Extensions are only loaded at startup.

**Manual setup**

`Extensions -> ReaPack -> Import repositories...`, paste the repository URL above,
then browse packages and install Splicerr.

**Updating**

`Extensions -> ReaPack -> Synchronize packages`, then restart REAPER.

Manual install without ReaPack: drop `reaper_splicerr.dll` from the
[latest release](https://github.com/externalmethod0-png/Splicerr/releases/latest)
into `%APPDATA%\REAPER\UserPlugins\` and restart REAPER.

## Requirements

- Windows 64-bit
- REAPER
- Microsoft Edge WebView2 runtime installed system-wide

## Features

- sample search and filtering
- preview playback inside the extension
- preview-to-WAV render into the active project media folder
- native drag-out from the browser onto a REAPER track
- loop fit: adapts a loop to the project tempo, and optionally to the project key,
  before save, drag or import
- native bridge for project path, project media path, tempo and MIDI-derived key

### Loop fit

Enable it in `Settings -> Download Mode -> Fit Loops To Track`.

Tempo is always matched: a fitted loop is rendered to an exact whole number of
beats at the project tempo, so it lands on the grid. Loops that carry a BPM but
no key (drums, percussion, FX) are tempo matched too.

Key handling is configurable in `Settings -> Loop Fit: Key Matching`:

| Mode | Behaviour |
| --- | --- |
| Auto (default) | Transpose only when the project key is detected confidently. Never prompts. |
| Ask when unsure | Prompt when the key cannot be detected. The prompt can be skipped. |
| Fixed project key | Always transpose to a key you pick. |
| Tempo only | Never transpose. |

## Build

```bash
npm install
npm run verify
npm run build
npm run build:native -- --config Release --skip-frontend-build
```

A plain `npm run build` produces the released extension. Batch downloading
(bulk add to track, download queue, download multi-select) is not part of this
build; it is compiled out unless a build sets `VITE_SPLICERR_BATCH=1`.

The frontend assets are embedded directly into the DLL, so there is no companion
app folder and no separate `WebView2Loader.dll`.

## Notes

- The Splice integration relies on unofficial GraphQL/preview behaviour and can
  break whenever Splice changes it.
- Loop fitting uses [`soundtouchjs`](https://github.com/cutterbl/SoundTouchJS),
  which is licensed under LGPL-2.1.
- The native WebView host is based on MIT-licensed work by
  Andrew "SadFrozz" Brodsky; see `webview original/LICENSE`.
