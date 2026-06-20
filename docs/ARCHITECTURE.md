# Architecture

## Design constraints

| Constraint | Source |
|---|---|
| < 300 MB RAM while active | 8 GB DDR3 target |
| < 2 s cold start | UX requirement |
| Zero perceptible in-game FPS impact | Esports use case |
| NVENC only — no x264 fallback | i5-4460 cannot keep up with x264 1080p60 |
| C++20, MSVC, CMake | Stated tech stack |
| SOLID + modular | Stated quality bar |

Every architectural choice below is justified by one of these.

## High-level data flow

```
   Monitor / Window
        │
        ▼
 ┌──────────────────┐    GPU texture     ┌───────────────┐
 │  ICaptureSource  │ ─────────────────▶ │   IEncoder    │
 │  (WGC | DXGI)    │  (no CPU copy)     │   (NVENC)     │
 └──────────────────┘                    └──────┬────────┘
                                                │ EncodedPacket
                                                ▼
                                       ┌──────────────────┐
                                       │  IReplayBuffer   │
                                       │  (ring + pool)   │
                                       └──────┬───────────┘
                                              │ snapshotLast()
                                              ▼
   F8 hotkey  ──▶  IHotkeyManager ──▶  IClipWriter  ──▶  *.mp4
```

The hot path — **capture → encode → buffer** — runs across three threads with
zero CPU memcpy of pixels and exactly one tiny mutex (the buffer's
push/snapshot lock).

## Modules

| Folder | Owner | Phase | Notes |
|---|---|---|---|
| `core/`     | App  | 1 | `Result<T,E>`, logger, config, thread naming |
| `platform/` | App  | 1 | Shared `ID3D11Device` (capture ↔ encoder interop) |
| `capture/`  | App  | 2 | WGC primary, DXGI Desktop Duplication fallback |
| `encode/`   | App  | 4 | NVENC via shared D3D11 device |
| `buffer/`   | App  | 3 | Circular ring + slab pool for packet data |
| `clip/`     | App  | 5 | FFmpeg mp4 muxer — copy mode, no re-encode |
| `hotkey/`   | App  | 6 | `RegisterHotKey` on a dedicated message-only window |
| `ui/`       | App  | 6 | Win32 + Direct2D dark theme |

The `App` class (`src/App.h`) is the composition root: it owns one instance
of each concrete subsystem but only references them through their interfaces.
Subsystems never know about each other.

## Memory budget (target machine)

| Allocation | Approx size | Notes |
|---|---|---|
| Process working set baseline | 35 MB | Win32 + Direct2D, no Qt/WebView |
| D3D11 + WGC textures | 30 MB | Double-buffered 1920×1080 BGRA |
| NVENC input/output queues | 25 MB | Pipeline depth 2 |
| **Replay buffer (120 s @ 12 Mbps)** | **180 MB** | Slab-allocated bitstream |
| UI render targets | 8 MB | Off-screen dark-theme cache |
| Other (logger ring, config, etc.) | 5 MB | |
| **Total** | **~283 MB** | Under the 300 MB target |

The buffer is by far the dominant cost; halving the user's `bufferSpan` from
120 s to 60 s drops total working set under 200 MB.

## Threading model

| Thread | Owner | Behavior |
|---|---|---|
| UI thread | `App` | Window proc, Direct2D rendering, ~60 Hz idle |
| Capture | `ICaptureSource` | Driven by WGC `FrameArrived`; only handoff |
| Encoder | `IEncoder` | Pulls input, submits to NVENC, drains output |
| Buffer GC | `IReplayBuffer` | (Optional) trims aged packets in background |
| Hotkey | `IHotkeyManager` | Message-only window for `WM_HOTKEY` |
| Clip writer | `IClipWriter` | One short-lived thread per save |
| Logger flush | `ILogger` | Low-priority, batches to disk |

All cross-thread communication is via `std::function` sinks or a single mutex
+ condition variable — no global queues, no actor framework.

## SOLID

- **S — single responsibility**: each interface is one verb (capture, encode,
  store, save, hotkey).
- **O — open/closed**: adding HEVC, AV1, or a new capture backend means a new
  implementation of an existing interface; no edits to call sites.
- **L — Liskov**: interfaces never expose implementation-specific lifetime
  rules; both capture sources are interchangeable.
- **I — interface segregation**: there is no "everything" subsystem — clip
  writing doesn't depend on the encoder, only on the buffer.
- **D — dependency inversion**: `App` owns concrete types but every other
  module sees only abstract interfaces (via the pimpl in `App.cpp`).

## What we intentionally do *not* do

- **No software encoding fallback.** If NVENC is unavailable the app shows an
  error and exits. x264 at 1080p60 on an i5-4460 is incompatible with the
  performance goals.
- **No scenes, overlays, sources, filters, mixers.** This is not OBS.
- **No streaming, no networking.** Reduces attack surface and dependencies.
- **No GPU preview while recording.** The recording engine never composites
  to a visible window. The clip browser uses Media Foundation for playback,
  which is only active when the user opens a clip.
- **No third-party UI framework.** Qt or webview would balloon working set
  and start-up time past the targets.
