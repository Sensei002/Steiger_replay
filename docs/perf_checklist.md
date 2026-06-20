# STEiGER Replay — Performance Checklist

Hard budgets for the target reference machine (Intel i5-4460 / NVIDIA GTX 950
/ 8 GB DDR3 / Windows 11). Numbers below are pass/fail gates for a release.

## Budgets

| Metric | Budget | How to measure |
|---|---|---|
| **Startup time** (process create → window painted) | ≤ 2.0 s | `New-Object`-style PowerShell stopwatch, or trace event at `MainWindow::create` exit. |
| **Working set** (steady state) | ≤ 300 MB | Process Explorer, "Working Set" column. |
| **Private bytes drift** over 30 min | ≤ +5 MB | Process Explorer + manual reading every 5 min. |
| **CPU usage** while recording 1080p60 Performance | ≤ 6 % of one core | Task Manager → Details → CPU column averaged over 60 s. |
| **Hotkey-to-save latency** (F8 → `.mp4` rename) | ≤ 600 ms for 60 s clip; ≤ 1.2 s for 120 s | Stopwatch from key press to file appear in Explorer. |
| **GPU memory** added by NVENC | ≤ 80 MB | NVIDIA SMI, `nvidia-smi --query-gpu=memory.used …` before / after. |
| **Buffer slab** | ≤ 200 MB for any preset | `slabCapacity()` logged at startup. |
| **Encoder bitrate adherence** (steady scene) | ±10 % of configured | `ffprobe -show_format` on a 120-s saved clip. |
| **Frame drops** at 60 fps target | ≤ 1 per 600 frames | Compare `encoder.framesSubmitted()` (log it on shutdown) against captured frames over the same window. |

## Per-preset bitrate baselines (1080p60)

| Preset    | Codec | Target avg | Saved clip should be | Sustainable on GTX 950? |
|---|---|---|---|---|
| Performance | H.264 | 12 Mbps | 11–13 Mbps | Yes |
| Balanced    | H.264 | 18 Mbps | 16–20 Mbps | Yes |
| Quality     | HEVC  | 24 Mbps | 22–26 Mbps | Marginal — drops to ~50 fps under demanding scenes |

## Measurement protocol

1. **Cold start the reference machine.** Don't measure on a hot cache — the
   2 s budget is a cold target.
2. **Close every other app.** A single Chrome tab can move CPU% by 2–3
   percentage points.
3. **Record from a real game**, not a static desktop. The encoder's rate
   control behaves differently when temporal redundancy is high.
4. **Take three readings** of each metric over a 5-minute window and use
   the median.
5. **Diff against the previous release** for regressions; absolute
   numbers swing with driver versions, but deltas don't lie.

## Common regressions to watch for

* **Working-set creep**: usually a missing `release()` on a `CaptureFrame` or
  `EncodedPacket`. Check pool free counts (logged on shutdown) — they should
  equal slot count.
* **CPU spike** at the top of every second: status-line `swprintf_s` was
  running too often. Stats poller is at 4 Hz by design; if you change that,
  re-run the CPU test.
* **GPU memory creep**: TexturePool leaking on resize. Should not happen
  because the WGC source calls `pool_.initialize` (which re-bases) — but a
  regression there is hard to spot without `nvidia-smi`.
* **Hotkey latency regression**: the muxer's worker queue is bounded to
  depth 4. If a previous save is still in flight, F8 is dropped (logged as
  `Mp4Muxer: queue full`). Check the log first before assuming the muxer
  itself slowed down.

## Profiling tools

| Tool | Use for |
|---|---|
| Concurrency Visualizer (VS) | Thread contention on the buffer mutex during stress tests. |
| Windows Performance Recorder + Analyzer | Cold-start trace; verifies the 2 s startup budget. |
| `nvidia-smi dmon -s pucm` | Per-second GPU memory + power; catches NVENC churn. |
| `ETW: Microsoft-Windows-Direct3D11` | Device-lost root causes when supervisor fires repeatedly. |
| PIX on Windows | GPU frame captures during the BGRA→NV12 hook decision. |
