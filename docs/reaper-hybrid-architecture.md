# ReaSounds Architecture

## Runtime Topology

ReaSounds is split into two layers:

- native REAPER extension host in C++
- embedded Svelte/WebView frontend bundled into the same DLL

The host is responsible for:

- command registration and dockable window lifecycle
- WebView bootstrap and bridge messaging
- project path and project media directory discovery
- native file drag
- native media insertion into the active REAPER project
- project tempo/key context for loop fitting

The frontend is responsible for:

- sample search/filter UI
- preview playback
- preview descramble/decode
- WAV rendering into the project media folder
- loop-fit render decisions and user prompts

## Save / Drag / Insert Flow

1. The frontend requests sample metadata from Splice.
2. The preview asset is downloaded and descrambled.
3. The preview is decoded to PCM.
4. ReaSounds renders a WAV file into `Media/ReaSounds` for the active project.
5. If loop-fit mode is enabled and the asset is a loop:
   - project tempo is read from REAPER
   - project key is inferred from MIDI notes
   - if confidence is too low, the user selects the key manually
   - the loop is stretched and pitch-shifted before WAV export
6. The saved file is registered with the project and either:
   - dragged natively, or
   - inserted into the arrange view

## Bridge Surface

Important runtime bridge calls:

- `GetProjectPath`
- `GetSoundBrowserSnapshot`
- `GetLoopFitContext`
- `HttpRequest`
- `InsertMediaFile`
- `RegisterProjectMediaFile`
- `StartFileDrag`
- `SetWebviewZoom`

## Packaging Model

- frontend assets are embedded directly into `reaper_reasounds.dll`
- the WebView2 loader is statically linked
- the bundle does not need `ReaSoundsApp/`
- the bundle still requires the Microsoft Edge WebView2 Runtime installed on the system

## Product Boundaries

This repo now ships the actual ReaSounds product surface. Legacy ReaGit project-library logic still exists in vendored host sources, but it is not the intended product surface for `reaper_reasounds.dll`.
