# STEiGER Replay — Manual Test Plan

The unit + integration tests under `tests/` cover the buffer, retention pruner,
and the capture→encoder→buffer contract. Everything below requires real
hardware, a real GPU, and (for some checks) a running game — they are the
acceptance gate before a release build.

Target reference machine: **Intel i5-4460, NVIDIA GTX 950, 8 GB DDR3,
Windows 11**. Pass criteria assume this machine unless noted.

## 1. Cold start

| Step | Expected |
|---|---|
| Double-click `STEiGER Replay.exe` from a fresh install. | Window appears within 2 s. Tray icon present. Status bar reads "Recording · N fps · …" within 1 s of window appearing. |
| Check `%LOCALAPPDATA%\STEiGER Replay\logs\steiger-YYYYMMDD.log`. | One log file exists; tail shows bootstrap steps 1–11 and "Entering message loop". |
| Verify NVENC probe. | If a non-NVIDIA GPU is the only adapter, the app shows the "NVENC was not detected" message box and exits with code 2. |
| Resident memory after 30 s idle (Process Explorer). | ≤ 250 MB working set. |

## 2. Hotkeys

| Step | Expected |
|---|---|
| Press F8 with a game in the foreground. | Clip saved to `%USERPROFILE%\Videos\STEiGER Replay\replay__YYYYMMDD-HHMMSS.mp4`. Status bar increments "saved clips" counter. Log emits "Clip saved". |
| Press F9. | Recording stops; tray + UI both show "Paused". F8 still works (saves what's in the buffer at the moment of pause). |
| Press F10. | Recording resumes; FPS recovers. |
| Bind F8 to a key already in use by the OS (e.g. PrtScn). | Hotkey log warns about RegisterHotKey failure; clip can still be saved via tray menu / in-app button. |
| Tray menu → Show, Pause/Resume, Quit. | Window toggles, recording toggles, app exits cleanly. |

## 3. WGC → DXGI fallback

| Step | Expected |
|---|---|
| Run on Windows 10 < 1903 (or in a Remote Desktop session that blocks WGC). | Capture source factory selects DXGI; log line: "WGC unavailable, using DXGI Duplication". |
| In a DXGI session, switch to an exclusive-fullscreen game. | `DXGI_ERROR_ACCESS_LOST` logged; recovery loop reacquires within ~1 s. Buffer continuity preserved (a couple of frames dropped, no crash). |

## 4. Device-lost recovery

| Step | Expected |
|---|---|
| While recording, force a TDR via NVIDIA Inspector → "Driver Reset". | UI flips to "GPU device lost — recovering". Within ≤2 s the status returns to "Recording …". `deviceLostRecoveries` increments in the log. |
| Hot-unplug + replug an external GPU (rare but worth checking). | Same recovery path. |
| Run two recoveries back-to-back. | App stays stable; no leaked threads or NVENC sessions (check the log for "session destroyed" before "session created" each time). |

## 5. Clip integrity

| Step | Expected |
|---|---|
| Open a saved `.mp4` in VLC. | Plays from frame 1; audio absent (we don't record audio); seek bar accurate. |
| Open in `ffprobe` — check codec, profile, GOP. | `Video: h264 (High)` (or `hevc (Main)` for HEVC preset), keyframe every ~`gop_frames` frames. |
| Save with the 120 s preset. | File covers ~120 s of footage; start frame is an IDR; no DTS/PTS reorder errors when re-muxed with `ffmpeg -c copy`. |

## 6. Retention

| Step | Expected |
|---|---|
| Set `storage.max_clips=5` in config.ini, restart, save 8 clips. | Only the 5 newest remain after each save. Log emits "Retention prune (count): removed …" three times. |
| Set `storage.max_dir_mb=20`, save until > 20 MB. | Pruner removes oldest until ≤ 20 MB. Log emits "Retention prune (size): …". |
| Manually drop a `.part` file into the clip dir. | Pruner leaves it alone. |

## 7. UI

| Step | Expected |
|---|---|
| Resize the window. | No flicker; D2D resizes cleanly. Tab strip + status bar reflow. |
| Switch monitor (different DPI). | `WM_DPICHANGED` rebuilds the render target without leaks. UI stays sharp on both monitors. |
| Click Clips tab, then F5. | Clip list refreshes from disk. |
| Click a clip row. | Selection highlight moves. (Opening clips externally is not yet implemented — note as expected for v0.1.0.) |

## 8. Memory under sustained load

| Step | Expected |
|---|---|
| Record for 30 min at 1080p60 Performance preset. | Working set stays ≤ 300 MB. No upward drift in private bytes after the first 60 s. |
| Save a clip every 30 s for the same run. | Working set returns to baseline after each save (transient bump while the muxer thread holds bytes). |

## 9. Shutdown

| Step | Expected |
|---|---|
| Tray → Quit while a save is in flight. | App waits for the muxer to finalize, then exits. The `.part` file becomes `.mp4`; no leftover `.part` files in the directory. |
| Kill the process with Task Manager mid-record. | Worst case: one orphan `.part` file. Next launch's startup prune leaves it (it's not a `.mp4`). User can delete manually. |
| `WM_CLOSE` (alt-F4 the window). | Hides to tray. Does NOT exit. |
