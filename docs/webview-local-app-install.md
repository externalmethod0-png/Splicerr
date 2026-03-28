# Splicerr Install

## Package Contents

`npm run package:standalone` produces:

- `standalone-dist/UserPlugins/reaper_splicerr.dll`
- `standalone-dist/INSTALL.md`
- `standalone-dist/COMMERCIAL_RELEASE_READINESS.md`
- `standalone-dist/THIRD_PARTY_NOTICES.md`

The Svelte frontend is embedded into `reaper_splicerr.dll`.

The package does not require:

- `SplicerrApp/`
- `WebView2Loader.dll`
- `Launch Splicerr Browser.lua`

## Install Steps

1. Build the package with `npm run package:standalone`.
2. Copy [reaper_splicerr.dll](/D:/_CODEX/ReaSounds/standalone-dist/UserPlugins/reaper_splicerr.dll) to your REAPER resource directory:
   - `REAPER/UserPlugins/reaper_splicerr.dll`
3. Restart REAPER.
4. Open the Action List and run:
   - `Splicerr: Open`

## Runtime Layout

- `reaper_splicerr.dll` contains the REAPER extension host
- frontend assets are embedded into the plugin DLL
- the WebView2 static loader is linked into the DLL

## System Requirement

Windows still requires the Microsoft Edge WebView2 Runtime installed system-wide. The browser engine itself is not redistributed inside the REAPER extension DLL.

## Notes For Release Builds

- `Splicerr: Open` is the only required user-facing action for the browser
- the plugin currently targets Windows only
- commercial distribution should include [THIRD_PARTY_NOTICES.md](/D:/_CODEX/ReaSounds/docs/third-party-notices.md) and [COMMERCIAL_RELEASE_READINESS.md](/D:/_CODEX/ReaSounds/docs/commercial-release-readiness.md)
