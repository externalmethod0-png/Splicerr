# ReaSounds Test Environment

`testenv/` is the isolated REAPER runtime harness for `ReaSounds`.

## Purpose

- validate the native DLL in a real REAPER host
- verify `search -> preview -> WAV render -> InsertMedia`
- keep result artifacts inside the workspace

## Structure

- `projects/` contains `.rpp` fixtures used by the smoke run
- `reaper/` is the template isolated REAPER resource directory
- `scripts/` contains the PowerShell harness
- `reaper_run_*` directories are generated runtime outputs

## Main Flow

Build first:

```powershell
npm run build
npm run build:native -- --skip-frontend-build
```

Run the live smoke test:

```powershell
powershell -ExecutionPolicy Bypass -File .\testenv\scripts\run_reaper_smoke.ps1
```

The standalone runtime is now autonomous:

- `reaper_reasounds.dll`

The frontend bundle is embedded inside the DLL. `ReaSoundsApp/` is no longer staged or required.

If `testenv\reaper-bin\reaper.exe` exists, the smoke harness uses it by default. Optional audio config import is disabled unless `-AudioConfigSourceFile` is passed explicitly.

The run writes these files into the generated `reaper_run_*` directory:

- `reasounds_runtime_diag.txt`
- `reasounds_runtime_test_result.json`
- `reasounds_run_metadata.txt`
