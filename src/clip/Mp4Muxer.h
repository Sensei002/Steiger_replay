// ---------------------------------------------------------------------------
// Mp4Muxer — concrete IClipWriter backed by FFmpeg libavformat.
//
// We *mux* only: NVENC has already produced compressed H.264/HEVC packets,
// and we copy them into an MP4 container with the moov atom rewritten to the
// front so any player can scrub the clip immediately.
//
// Threading:
//   * The writer thread is launched in the constructor and lives until
//     destruction.
//   * saveLast() enqueues a job; the writer thread serializes them. Queue
//     depth is small (4) so a misfiring hotkey can't unbounded-allocate.
//   * The completion handler runs on the writer thread.
//
// File-system safety:
//   * The clip is written to "<name>.part", fully closed, then renamed to
//     "<name>.mp4". A power-cut leaves a .part fragment, not a malformed MP4.
//
// Stream parameters (codec / resolution / fps) are fixed at construction.
// Changing recording settings rebuilds the whole pipeline (capture → encode
// → buffer → writer); this is intentional, since codec switches require new
// NVENC sessions anyway.
// ---------------------------------------------------------------------------

#pragma once

#include "IClipWriter.h"
#include "../encode/EncoderConfig.h"

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

namespace steiger
{

class Mp4Muxer final : public IClipWriter
{
public:
    struct StreamConfig
    {
        EncoderCodec  codec       = EncoderCodec::H264;
        std::uint32_t width       = 1920;
        std::uint32_t height      = 1080;
        std::uint32_t fps         = 60;
        std::uint32_t bitrateKbps = 12000; // used for ClipMetadata only
    };

    explicit Mp4Muxer(StreamConfig cfg);
    ~Mp4Muxer() override;

    Mp4Muxer(const Mp4Muxer&)            = delete;
    Mp4Muxer& operator=(const Mp4Muxer&) = delete;

    void saveLast(std::chrono::seconds      span,
                  IReplayBuffer&            source,
                  std::filesystem::path     outDirectory,
                  std::wstring              suggestedName,
                  CompletionHandler         done) override;

    [[nodiscard]] bool isBusy() const noexcept override;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace steiger
