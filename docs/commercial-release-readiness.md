# Commercial Release Readiness

## Current Verdict

ReaSounds is build-ready, package-ready, and functionally far beyond a prototype, but it is **not yet safe to call commercially release-ready**.

## What Is Ready

- standalone Windows DLL packaging
- embedded frontend with no companion app folder
- native REAPER action and dockable host
- preview playback
- WAV export into project media
- native drag-out and insert flow
- loop-fit mode with tempo/key context
- zero known `npm audit` vulnerabilities in the current build chain
- green local verification:
  - `npm run test`
  - `npm run check`
  - `npm run lint`
  - `npm run build`
  - `npm run build:native -- --config Release --skip-frontend-build`
  - `node scripts/package-webview-app.mjs`

## Commercial Release Blockers

### 1. Splice Integration Is Not Official

Current sample search uses copied GraphQL request templates and preview descramble logic from observed network behavior. That is a hard business/legal blocker until one of these is true:

- Splice provides a written commercial integration approval or API agreement
- the product switches to an officially licensed backend

Without that, the code may work technically but the product surface is not commercially safe.

### 2. Loop-Fit DSP Uses `soundtouchjs` Under LGPL-2.1

ReaSounds currently uses `soundtouchjs` for offline loop stretch/pitch processing. The dependency is LGPL-2.1, and the app bundle is embedded into a single DLL. That combination needs an explicit compliance strategy before commercial distribution.

Practical options:

- replace it with a permissively licensed implementation
- or ship a legally reviewed LGPL compliance model

Until that decision is made, this is a release blocker.

### 3. Public-License Provenance For Borrowed Splicerr UI Code

Some behavior/UI is derived from `Robert-K/splicerr`, which does not expose a standard public OSS license in the repo. If there is private permission from the author, that permission needs to be archived in the release record before distribution.

## Release-Critical Engineering Risks

These are not necessarily legal blockers, but they still require sign-off before calling the product release-ready:

- MIDI-derived key detection is heuristic and can be wrong on sparse or harmonically ambiguous projects
- no DAW-integrated automated end-to-end test suite currently proves drag/save/import behavior inside REAPER itself
- Windows-only scope and WebView2 Runtime dependency need to be explicit in customer-facing support docs

## Required Release Gate

Do not mark the product `commercially releasable` until all of the following are satisfied:

- official/legal approval exists for the Splice integration path
- LGPL handling for loop-fit DSP is resolved or the dependency is replaced
- written provenance/permission for borrowed non-publicly-licensed code is archived
- manual QA sign-off is recorded on the supported matrix
