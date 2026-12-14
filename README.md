![](https://dec05eba.com/images/gpu_screen_recorder_logo_small.png)

# GPU Screen Recorder (Windows)

A Windows port of [GPU Screen Recorder](https://git.dec05eba.com/gpu-screen-recorder/about/) and [GPU Screen Recorder UI](https://git.dec05eba.com/gpu-screen-recorder-ui/about/) — a hardware-accelerated screen recorder designed for minimal impact on system performance by capturing and encoding directly on the GPU.

Includes a ShadowPlay-style fullscreen overlay (`Alt+Z`) and windowed UI, instant replay buffer, regular desktop/window/region recording, screenshots, per-application audio capture, animated toast notifications, and a built-in video editor.

## Features

* **Zero-copy GPU pipeline on Windows:** Uses DXGI Desktop Duplication and Direct3D 11 hardware encoding (NVIDIA NVENC, AMD AMF, Intel Quick Sync, and Media Foundation fallback) across single- and multi-GPU setups.
* **Instant Replay & Recording:** Record full sessions or keep a rolling replay buffer in RAM or on disk and save the last few seconds or minutes on demand.
* **ShadowPlay-style Overlay & Windowed UI:** Press `Alt+Z` (configurable) to toggle the fullscreen overlay, or switch to windowed mode at any time.
* **Per-Application Audio (WASAPI):** Record system output, microphones, specific applications, or exclude specific applications (Windows 10 build 20348+ / Windows 11).
* **HDR & High-Refresh-Rate Support:** Supports 10-bit and HDR (`hevc_hdr`, `av1_hdr`) capture and encoding as well as `content` (variable/synced) and constant framerate modes.
* **Built-in Video Editor & Player:** Trim, split, and export clips directly inside the UI without external tools.
* **Animated Toast Notifications (`gsr-notify`):** Non-intrusive, click-through layered notifications styled with your active GPU/theme color.
* **CLI & IPC Automation:** Scriptable via `gpu-screen-recorder.exe`, `gsr-cli.exe`, and `gsr-ui-cli.exe`.

### Supported Codecs & Formats

* **Video codecs:** H.264 (default), HEVC (8-bit, 10-bit, HDR), AV1 (8-bit, 10-bit, HDR)
* **Audio codecs:** Opus (default), AAC, MP3
* **Containers:** `.mp4`, `.mkv`, `.mov`
* **Image formats (screenshots):** JPEG, PNG

---

## Requirements

* **OS:** Windows 10 (64-bit, build 17763 or later; build 20348+ for per-app audio) or Windows 11 (64-bit)
* **GPU:** NVIDIA (NVENC), AMD (AMF), or Intel (Quick Sync / Media Foundation) with up-to-date GPU drivers

---

## Building from Source

### Prerequisites

* [CMake](https://cmake.org/) 3.20+
* [Ninja](https://ninja-build.org/)
* MinGW-w64 (WinLibs POSIX UCRT x64 `gcc` / `g++`)
* *(Optional, for packaging)* [Inno Setup 7](https://jrsoftware.org/isinfo.php) to build the installer from [gpu-screen-recorder.iss](gpu-screen-recorder.iss)

The required custom FFmpeg 9.0 headers, import libraries (`third_party/ffmpeg/`), and runtime DLLs (`avcodec-63.dll`, `avfilter-12.dll`, `avformat-63.dll`, `avutil-61.dll`, `swresample-7.dll`, `swscale-10.dll`) are included in this repository.

### Build Steps

```powershell
cmake -G Ninja -DCMAKE_BUILD_TYPE=Release -B build
cmake --build build -j 4
```

All executables, FFmpeg DLLs, and runtime resource folders (`images/`, `shaders/`, `translations/`, `gsr-notify/`) are placed directly in `build\bin\`:

* `gsr-ui.exe` — Main overlay/windowed UI (and system tray)
* `gpu-screen-recorder.exe` — Core GPU capture & encoder CLI
* `gsr-cli.exe` — IPC client for controlling a running `gpu-screen-recorder.exe` instance
* `gsr-ui-cli.exe` — CLI to remotely control a running `gsr-ui.exe` instance
* `gsr-notify.exe` — Layered toast notification renderer
* `gsr-game-tracker.exe` — Tracks running games for auto-replay
* `gsr-video-editor.exe`, `gsr-video-player.exe`, `gsr-video-metadata.exe`, `gsr-video-thumbnailer.exe` — Video editor/player helpers

---

## Usage

### Graphical UI (`gsr-ui.exe`)

1. Launch `build\bin\gsr-ui.exe` (or install using `gpu-screen-recorder.iss` and launch from the Start Menu).
2. Press **`Alt+Z`** to open/close the overlay, or right-click the GPU Screen Recorder icon in the Windows system tray.
3. Configure your capture target, video/audio quality, replay buffer, hotkeys, and output folder in the settings.

> **Tip for elevated (Administrator) games:** If a game runs as Administrator, run `gsr-ui.exe` as Administrator (or enable the elevated Task Scheduler startup option in the Inno Setup installer) so global hotkeys and capture work seamlessly over elevated windows.

### Command Line (`gpu-screen-recorder.exe`)

List available monitors, capture options, audio devices, and GPU capabilities:

```powershell
.\gpu-screen-recorder.exe --info
.\gpu-screen-recorder.exe --list-capture-options
.\gpu-screen-recorder.exe --list-audio-devices
.\gpu-screen-recorder.exe --list-application-audio
```

Record a monitor with default desktop audio:

```powershell
.\gpu-screen-recorder.exe -w DISPLAY1 -f 60 -a default_output -o "$env:USERPROFILE\Videos\recording.mp4"
```

Run in instant-replay mode (30-second buffer) with IPC control:

```powershell
.\gpu-screen-recorder.exe -w DISPLAY1 -f 60 -c mp4 -r 30 -a default_output -o "$env:USERPROFILE\Videos" -ipc "$env:TEMP\gsr.sock"
```

Control a running instance via `gsr-cli.exe`:

```powershell
.\gsr-cli.exe -ipc "$env:TEMP\gsr.sock" save-replay 30
.\gsr-cli.exe -ipc "$env:TEMP\gsr.sock" toggle-pause
.\gsr-cli.exe -ipc "$env:TEMP\gsr.sock" stop
```

Run `.\gpu-screen-recorder.exe --help` for the full list of CLI flags.

---

## Packaging the Installer

After building in `build\`, compile [gpu-screen-recorder.iss](gpu-screen-recorder.iss) with Inno Setup to produce `dist\GPUScreenRecorder-<version>-Setup.exe`.

---

## License

This software is licensed under **GPL-3.0-only** — see the `LICENSE` files inside each component directory for details. Third-party notices are located in each component's `external_licenses/` directory.
