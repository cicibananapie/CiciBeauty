# Standalone OBS Test Plugin for Floating Toast

This directory contains a dev-only, standalone OBS plugin (`toast_obs_test`) and external-window simulator (`toast_external_app_sim`) used to verify `ToastController`, `FloatingToastWidget`, and `ToastPlatform` directly inside real OBS Studio without polluting production `CiciBeautyApp` code.

## Build

Enabled automatically when `CICI_BUILD_TESTS=ON` and `OFFICIAL_BUILD=OFF`:

```bash
cmake -S <cicibeauty-src> -B <build-dir> -DCICI_BUILD_TESTS=ON
cmake --build <build-dir> --config Debug --target toast_obs_test toast_external_app_sim
```

Artifacts are emitted under `<build-dir>/cicibeauty/toast_obs_test/<Config>/` (outside `ciciinstaller.app` and official release bundles).

## Install & Run in Real OBS

### macOS

```bash
ln -sfn <build-dir>/cicibeauty/toast_obs_test/Debug/toast_obs_test.plugin \
  "$HOME/Library/Application Support/obs-studio/plugins/toast_obs_test.plugin"

open --env CICI_TOAST_LIVE_DEMO=single --env CICI_TOAST_ALLOW_CAPTURE=1 -a OBS
```

Remove the symlink when done testing:

```bash
rm -f "$HOME/Library/Application Support/obs-studio/plugins/toast_obs_test.plugin"
```

### Windows (PowerShell)

```powershell
$pluginDir = "$env:ProgramData\obs-studio\plugins\toast_obs_test\bin\64bit"
New-Item -ItemType Directory -Force -Path $pluginDir | Out-Null
Copy-Item "<build-dir>\cicibeauty\toast_obs_test\Debug\toast_obs_test.dll" "$pluginDir\toast_obs_test.dll" -Force

# Optional: automated run with capture opt-out so screen recorders can capture the toast
$env:CICI_TOAST_LIVE_DEMO = "single"      # or "multi"
$env:CICI_TOAST_ALLOW_CAPTURE = "1"
Start-Process "C:\Program Files\obs-studio\bin\64bit\obs64.exe" -WorkingDirectory "C:\Program Files\obs-studio\bin\64bit"
```

Logs are written to `%TEMP%\cici_toast_obs_test.log` (Windows) or `/var/folders/.../cici_toast_obs_test.log` (macOS). Remove `%ProgramData%\obs-studio\plugins\toast_obs_test` when done testing.

## Interactive Menu & Environment Variables

Open OBS → **Tools → Cici Toast Test (Plugin)** for manual triggers or automated suites, or launch with environment variables:

- `CICI_TOAST_LIVE_DEMO=single` — runs single-display regression suite (Steps 1–12).
- `CICI_TOAST_LIVE_DEMO=multi` — runs multi-monitor suite (M1–M14).
- `CICI_TOAST_ALLOW_CAPTURE=1` — opts out of OS capture exclusion so screen recorders can capture the toast visually.
- `CICI_TOAST_TEST_LOG_PATH=/path/to/log` — overrides the default temp log path (`cici_toast_obs_test.log`).
- `CICI_TOAST_EXTERNAL_SIM_PATH=/path/to/toast_external_app_sim` — overrides the default compiled simulator path.
