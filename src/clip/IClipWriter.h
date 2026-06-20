// ---------------------------------------------------------------------------
// IClipWriter — saves a span of encoded packets to disk as an MP4.
//
// Phase 5 implementation: Mp4Muxer (FFmpeg libavformat, mov/mp4 muxer).
//
// Saving a clip is a *copy*, not a re-encode:
//   1. Snapshot the buffer's last N seconds via IReplayBuffer::snapshotLast.
//   2. Skip to the first IDR.
//   3. Hand each packet to libavformat as an AVPacket (no decode/encode).
//   4. Write moov atom up front for instant seek in players.
//
// The whole operation runs on a dedicated background thread so the user's
// game frame is never delayed by file I/O.
// ---------------------------------------------------------------------------

#pragma once

#include "ClipMetadata.h"
#include "../buffer/IReplayBuffer.h"
#include "../core/Result.h"

#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>

namespace steiger
{

enum class ClipWriterError : std::uint8_t
{
    None,
    DirectoryNotWritable,
    InsufficientHistory,
    MuxerInitFailed,
    WriteFailed,
    OutOfDiskSpace,
    Cancelled,
};

class IClipWriter
{
public:
    virtual ~IClipWriter() = default;

    // Asynchronously saves the last `span` seconds of buffered video into
    // `outDirectory`. The callback runs on the writer thread when the
    // operation completes (success or failure).
    using CompletionHandler = std::function<void(Result<ClipMetadata, ClipWriterError>)>;

    virtual void saveLast(std::chrono::seconds      span,
                          IReplayBuffer&            source,
                          std::filesystem::path     outDirectory,
                          std::wstring              suggestedName,
                          CompletionHandler         done) = 0;

    [[nodiscard]] virtual bool isBusy() const noexcept = 0;
};

} // namespace steiger
