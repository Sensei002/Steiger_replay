# Build instructions

## Prerequisites

| Tool | Minimum | Notes |
|---|---|---|
| Windows | 10 1903 / 11 | WGC requires 1903+ |
| Visual Studio 2022 | 17.8 | Desktop C++ workload, Windows 11 SDK |
| CMake | 3.24 | Bundled with VS works |
| Git | any | for vcpkg + repo clone |
| vcpkg | latest | `VCPKG_ROOT` env var should be set |
| NVIDIA driver | R535+ | NVENC SDK 12 compatibility |
| NVIDIA Video Codec SDK headers | 12.0+ | See [DEPENDENCIES](DEPENDENCIES.md) |

GPU: a Maxwell-or-newer NVIDIA card (GTX 750 / 950 / 1050 / RTX series).

## One-time setup

```powershell
# 1. vcpkg
git clone https://github.com/microsoft/vcpkg.git C:\dev\vcpkg
C:\dev\vcpkg\bootstrap-vcpkg.bat
setx VCPKG_ROOT C:\dev\vcpkg
# open a new shell so VCPKG_ROOT is picked up

# 2. NVENC SDK headers — see docs/DEPENDENCIES.md
#    Drop the SDK in third_party/nvenc-sdk OR set NVENC_SDK_DIR.
```

## Build

```powershell
cd <repo>
cmake -S . -B build -G "Visual Studio 17 2022" -A x64 -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release --parallel
```

Output: `build/bin/Release/STEiGER Replay.exe`

## Build variants

| Flag | Purpose |
|---|---|
| `-DSTEIGER_BUILD_TESTS=ON` | Build and register unit tests (Phase 8) |
| `-DSTEIGER_ENABLE_LTO=OFF` | Disable LTO when iterating quickly |
| `-DSTEIGER_ENABLE_ASAN=ON` | AddressSanitizer (Debug only) |

## Packaging

```powershell
cmake --build build --config Release --target package        # ZIP
# After tagging vX.Y.Z, CI also produces installer/Output/*.exe via Inno Setup
```

## Run locally

```powershell
build\bin\Release\STEiGER Replay.exe
```

Logs land in `%LOCALAPPDATA%\STEiGER Replay\logs\steiger.log`.

## Troubleshooting

| Symptom | Likely cause |
|---|---|
| `find_package(NVENC) — not found` | `NVENC_SDK_DIR` unset and nothing in `third_party/nvenc-sdk` |
| `find_package(FFmpeg) — not found` | `VCPKG_ROOT` not exported, or `vcpkg install` failed |
| App exits with "NVENC unavailable" | Driver too old, or non-NVIDIA GPU |
| Build OK but WGC error at runtime | Windows older than 10 1903 |
