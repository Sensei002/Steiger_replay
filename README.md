# STEiGER Replay

A focused, low-overhead **instant-replay recorder** for esports on Windows.

> Press a hotkey → the last 15 / 30 / 60 / 90 / 120 seconds of gameplay are
> saved as an MP4. No streaming, no overlays, no scenes — just replay.

## Why

OBS, ShadowPlay, and Medal each carry baggage that doesn't fit a 2014-era
gaming rig. STEiGER Replay is built around the **i5-4460 / GTX 950 / 8 GB DDR3 /
Windows 11** target — under 300 MB RAM, sub-2 s start-up, zero detectable in-game
performance impact.

| | |
|---|---|
| **Capture**  | Windows Graphics Capture → DXGI Desktop Duplication fallback |
| **Encoder**  | NVIDIA NVENC (H.264 / HEVC) — *never* x264 software fallback |
| **Buffer**   | Circular, GPU-fed, pool-allocated — no per-frame `malloc` |
| **Container**| MP4 via FFmpeg `libavformat` (mux only — no decode/encode) |
| **UI**       | Native Win32 + Direct2D, dark theme, STEiGER red `#E8202A` |

## Features

- Instant replay save: **F8** by default (configurable)
- Pause/resume recording: **F9 / F10**
- Replay length: 15, 30, 60, 90, 120 seconds
- 1080p60 / 1080p30 / 720p60 / 720p30 capture
- NVENC presets: Performance (default) / Balanced / Quality
- Built-in clip browser: view, rename, delete, search, sort, play, reveal-in-folder
- Global hotkeys that survive fullscreen-exclusive games

## Build & install

See [`docs/BUILD.md`](docs/BUILD.md) and [`docs/DEPENDENCIES.md`](docs/DEPENDENCIES.md).
TL;DR (Windows, VS 2022, vcpkg in `VCPKG_ROOT`):

```powershell
cmake -S . -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

## License

MIT — see [`LICENSE`](LICENSE).
