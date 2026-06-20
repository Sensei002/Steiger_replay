// ---------------------------------------------------------------------------
// Views — pure paint routines for the three main tabs.
//
// Each view receives a Renderer, a snapshot of pipeline state, and the
// region it should paint into. Views are stateless functions; the MainWindow
// owns the model.
// ---------------------------------------------------------------------------

#pragma once

#include "../buffer/IReplayBuffer.h"
#include "../core/Config.h"
#include "ClipBrowser.h"
#include "Renderer.h"

#include <chrono>
#include <cstdint>
#include <string>

namespace steiger::views
{

// Snapshot view-model passed to the views every paint. Owning all data
// out-of-band lets the views run on the UI thread without locks.
struct ViewModel
{
    bool             recording        = true;
    bool             nvencAvailable   = true;
    bool             captureRunning   = true;

    std::uint32_t    fps              = 0;        // observed capture fps
    BufferStats      bufferStats{};
    std::uint64_t    bufferCapacityBytes = 0;

    std::uint64_t    droppedPackets   = 0;        // since session start
    std::uint64_t    savedClips       = 0;

    // 0..1 fraction of buffer occupancy (storedBytes / slabCapacity).
    // The Recording view tints its buffer card when this crosses ~0.85,
    // and the App stats poller pushes a warning into statusLine.
    float            bufferPressure   = 0.0f;
    bool             deviceLost       = false;    // capture/encoder lost — recovering

    std::wstring     statusLine;                  // bottom-bar message

    Config           config{};
};

void drawRecordingView(Renderer& r, const D2D1_RECT_F& bounds, const ViewModel& vm);
void drawClipsView    (Renderer& r, const D2D1_RECT_F& bounds, const ViewModel& vm,
                       const ClipBrowser& browser);
void drawSettingsView (Renderer& r, const D2D1_RECT_F& bounds, const ViewModel& vm);

} // namespace steiger::views
