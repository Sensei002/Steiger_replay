# Dependencies

STEiGER Replay deliberately keeps third-party usage tiny.

## Runtime dependencies (ship to user)

| Library | What | Source |
|---|---|---|
| Windows 10 1903+ / 11 | OS APIs (Win32, Direct2D, WGC, MediaFoundation) | already on user's machine |
| NVIDIA driver R535+ | `nvEncodeAPI64.dll` for NVENC | already on user's machine |
| `avformat-60.dll`, `avcodec-60.dll`, `avutil-58.dll` | MP4 muxing | shipped beside the EXE |

Only the FFmpeg DLLs ship. No CRT redistributable: we link `/MD` against the
VS 2022 14.40+ universal runtime which is preinstalled on Windows 10/11.

## Build-time dependencies (developer machine only)

### FFmpeg (via vcpkg)

The recommended path is the vcpkg manifest mode:

```powershell
# CMake auto-bootstraps vcpkg when VCPKG_ROOT is set and uses vcpkg.json.
cmake -S . -B build ...
```

The repo's `vcpkg.json` requests only `avformat + avcodec + nvcodec` features
of `ffmpeg` to keep build times reasonable.

If you don't use vcpkg, set `FFMPEG_DIR` to a folder containing
`include/libavformat/avformat.h` and `lib/avformat.lib` etc.

### NVIDIA Video Codec SDK headers

NVIDIA does not redistribute the SDK through vcpkg. Download it manually:

1. <https://developer.nvidia.com/video-codec-sdk> → Download (free, requires
   an NVIDIA developer account).
2. Unzip somewhere stable.
3. Either:
   - Set `NVENC_SDK_DIR` to the unzipped folder, **or**
   - Copy the `Interface` folder to `third_party/nvenc-sdk/Interface`.

CI uses `nv-codec-headers` (an MIT-licensed mirror of the public NVENC headers
from the FFmpeg project) so PRs don't require the developer account.

> The encoder DLL itself (`nvEncodeAPI64.dll`) is part of the driver and is
> loaded at runtime via `LoadLibrary`. We never link it.

## Dependency graph

```
steiger_replay (exe)
├── Windows SDK            (system)
│   ├── d3d11, dxgi, dxguid
│   ├── windowsapp (WinRT)
│   ├── dwmapi
│   └── user32, shell32, ole32, uuid, winmm, pathcch
├── NVENC::headers         (header-only, build-time)
└── FFmpeg::FFmpeg         (DLLs ship alongside exe)
    ├── avformat
    ├── avcodec
    └── avutil
```

No Qt. No Boost. No JSON library yet — Phase 1 doesn't need persistence; if
config persistence in Phase 7 grows beyond a hand-rolled parser we'll pull in
`nlohmann/json` (header-only, ~1 ms compile, zero runtime cost).
