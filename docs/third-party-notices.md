# Third-Party Notices

This document is for the packaged ReaSounds Windows DLL bundle.

## Native Host Layer

- REAPER WebView host sources under [webview original](/D:/_CODEX/ReaSounds/webview%20original)
  - upstream local host template license file: [LICENSE](/D:/_CODEX/ReaSounds/webview%20original/LICENSE)
  - license: MIT
- REAPER SDK and bundled WDL sources under [webview original/sdk](/D:/_CODEX/ReaSounds/webview%20original/sdk) and [webview original/WDL](/D:/_CODEX/ReaSounds/webview%20original/WDL)
  - distributed under their respective upstream terms included with those sources

## Embedded Frontend Runtime

Direct runtime/frontend dependencies currently included in the build:

- `buffer` 6.0.3, MIT
- `mode-watcher` 0.5.1, MIT
- `node-wav` 0.0.2, MIT
- `pako` 2.1.0, MIT AND Zlib
- `svelte-inview` 4.0.4, MIT
- `bits-ui` 1.8.0, MIT
- `lucide-svelte` 0.474.0, ISC
- `@sveltejs/kit` 2.55.0, MIT

## Special Notice: Loop-Fit DSP Dependency

- `soundtouchjs` 0.3.0, LGPL-2.1

This dependency currently requires explicit legal review before commercial distribution of ReaSounds because the frontend bundle is embedded into a single DLL.

## Special Notice: Splicerr-Derived Product Surface

The product behavior/UI is inspired by and partially derived from `Robert-K/splicerr`. That upstream repository does not publish a standard OSS license in the repo at this time.

Commercial distribution should keep written permission from the original author on file if any code or substantial product behavior has been reused from that source.

## Microsoft Runtime Dependency

ReaSounds requires the Microsoft Edge WebView2 Runtime installed on the end-user system. The runtime is not redistributed inside `reaper_reasounds.dll`.
