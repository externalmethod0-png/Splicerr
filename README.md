# ReaSounds

ReaSounds is a native REAPER extension for Windows that embeds a Svelte/WebView UI into `reaper_reasounds.dll`. The current product surface is a Splice-style sample browser with preview playback, WAV render to project media, native drag-out, and optional loop fitting to project tempo/key.

## Current Product Surface

- embedded single-file REAPER extension: `standalone-dist/UserPlugins/reaper_reasounds.dll`
- sample search and filtering UI
- preview playback inside the extension
- preview-to-WAV render into the active project media folder
- native drag-out from the browser into REAPER
- optional loop-fit mode that adapts loop tempo/key before save/drag/import
- native bridge for project path, project media path, tempo and MIDI-derived key context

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

- `standalone-dist/UserPlugins/reaper_reasounds.dll`
- `standalone-dist/INSTALL.md`
- `standalone-dist/COMMERCIAL_RELEASE_READINESS.md`
- `standalone-dist/THIRD_PARTY_NOTICES.md`

The frontend assets are embedded directly into the DLL. No `ReaSoundsApp/` folder and no companion `WebView2Loader.dll` are required.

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
