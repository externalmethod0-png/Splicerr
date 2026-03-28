# Release Roadmap

## Shipping Scope

The current intended Windows release scope is:

- open the browser from REAPER via `ReaSounds: Open`
- search and browse samples
- preview samples inside the extension
- save previews as WAV into `Media/ReaSounds`
- drag samples into REAPER
- insert saved samples into the current project
- optionally fit loops to project tempo/key before save/drag/import

## Release-Critical Remaining Work

1. Product/legal sign-off for the Splice integration path.
2. Product/legal sign-off or replacement for the LGPL loop-fit dependency.
3. Structured manual QA across the supported matrix:
   - REAPER versions in support
   - Windows 10/11
   - WebView2 Runtime versions
   - projects with and without MIDI note material
4. Support policy and crash-reporting policy for end users.

## Post-Release Work

1. Replace any remaining legacy ReaGit storage/bridge terminology that is still only present internally.
2. Consider moving loop-fit DSP from the frontend bundle to a native or permissively licensed implementation.
3. Add deterministic regression coverage for drag/import/save flows outside the current unit-test layer.
