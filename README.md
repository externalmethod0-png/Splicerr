# Splicerr

Splicerr is a native REAPER extension for Windows that embeds a Svelte/WebView UI into `reaper_splicerr.dll`. The current product surface is a Splice-style sample browser with preview playback, WAV render to project media, native drag-out, and optional loop fitting to project tempo/key.

## Current Product Surface

- embedded single-file REAPER extension: `standalone-dist/UserPlugins/reaper_splicerr.dll`
- sample search and filtering UI
- preview playback inside the extension
- preview-to-WAV render into the active project media folder
- native drag-out from the browser into REAPER
- optional loop-fit mode that adapts loop tempo/key before save/drag/import
- native bridge for project path, project media path, tempo and MIDI-derived key context

## Install & Update via ReaPack

Splicerr is distributed as a ReaPack repository, so installing and updating works
the same way as any other REAPER extension.

**Repository URL**

```
https://raw.githubusercontent.com/externalmethod0-png/Splicerr/main/index.xml
```

**One-click setup**

1. Download [`install_splicerr.lua`](install_splicerr.lua).
2. In REAPER: `Actions -> Show action list -> Load ReaScript...` and run it once.
   It registers the repository in ReaPack for you.
3. `Extensions -> ReaPack -> Browse packages`, search for `Splicerr`, install it.
4. Restart REAPER. REAPER only loads extensions at startup.

**Manual setup**

`Extensions -> ReaPack -> Import repositories...`, paste the repository URL above,
then browse packages and install Splicerr.

**Updating**

`Extensions -> ReaPack -> Synchronize packages`, then restart REAPER.

Requirements: Windows 64-bit, REAPER, and the Microsoft Edge WebView2 runtime.

## Build Commands

```bash
npm install
npm run verify
npm run build
npm run build:native -- --config Release --skip-frontend-build
npm run package:standalone
```

## Standalone Output

`npm run package:standalone` produces:

- `standalone-dist/UserPlugins/reaper_splicerr.dll`
- `standalone-dist/INSTALL.md`
- `standalone-dist/COMMERCIAL_RELEASE_READINESS.md`
- `standalone-dist/THIRD_PARTY_NOTICES.md`

The frontend assets are embedded directly into the DLL. No `SplicerrApp/` folder and no companion `WebView2Loader.dll` are required.

## Key Docs

- [Install Guide](/D:/_CODEX/ReaSounds/docs/webview-local-app-install.md)
- [Architecture](/D:/_CODEX/ReaSounds/docs/reaper-hybrid-architecture.md)
- [Commercial Release Readiness](/D:/_CODEX/ReaSounds/docs/commercial-release-readiness.md)
- [Third-Party Notices](/D:/_CODEX/ReaSounds/docs/third-party-notices.md)

## Runtime Requirement

- Windows
- REAPER
- Microsoft Edge WebView2 Runtime installed system-wide

## Honest Release Status

The codebase is buildable and packageable, but it is not yet cleanly releasable as a commercial product without additional product/legal sign-off.

Main reasons:

- the Splice integration currently relies on unofficial GraphQL/preview behavior
- loop fitting currently depends on `soundtouchjs` under LGPL-2.1, which needs a deliberate commercial compliance strategy or replacement
- commercial QA still needs a formal manual validation pass across supported REAPER/WebView2 setups
