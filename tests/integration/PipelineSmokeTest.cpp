// ---------------------------------------------------------------------------
// PipelineSmokeTest — capture → encoder → buffer.
//
// Wires the stubs from /tests/support against the production ReplayBuffer
// and exercises the same sink contract the App uses in production:
//
//   capture.start(frameSink = lambda { encoder.submitFrame(...) })
//   encoder.initialize(packetSink = lambda { buffer.push(...) })
//   capture.tick(now)  // N times
//   buffer.snapshotLast(...)
//
// The stubs synthesize fixed-size packets at a configurable IDR cadence, so
// the snapshot range is deterministic.
// ---------------------------------------------------------------------------

#include <doctest/doctest.h>

#include "buffer/ReplayBuffer.h"
#include "encode/PacketPool.h"

#include "support/StubCaptureSource.h"
#include "support/StubEncoder.h"

#include <chrono>
#include <vector>

using namespace steiger;
using namespace steiger::testing;

TEST_CASE("Stubbed pipeline delivers frames end-to-end")
{
    // ---- Setup -----------------------------------------------------------
    PacketPool pool;
    REQUIRE(pool.initialize(/*slotBytes=*/64 * 1024, /*slotCount=*/32));

    ReplayBuffer buffer;
    REQUIRE(buffer.initialize(std::chrono::seconds(5), 8000).isOk());

    StubEncoder::StubConfig sc{};
    sc.gopFrames   = 30;
    sc.packetBytes = 4 * 1024;
    sc.fps         = 60;
    StubEncoder encoder(pool, sc);

    auto packetSink = [&](EncodedPacket&& p) { buffer.push(std::move(p)); };
    REQUIRE(encoder.initialize(nullptr, EncoderConfig{}, 1920, 1080, 60,
                                std::move(packetSink)).isOk());

    StubCaptureSource capture;
    auto frameSink = [&](CaptureFrame&& f) {
        (void)encoder.submitFrame(std::move(f));
    };

    CaptureConfig ccfg{};
    ccfg.targetWidth     = 1920;
    ccfg.targetHeight    = 1080;
    ccfg.targetFrameRate = 60;
    REQUIRE(capture.start(ccfg, std::move(frameSink)).isOk());

    // ---- Drive 3 seconds of frames (180 @ 60 fps) ----------------------
    constexpr int kFrames = 180;
    constexpr std::int64_t kStep100ns = 166'666; // 1/60s
    for (int i = 0; i < kFrames; ++i)
        capture.tick(i * kStep100ns);

    CHECK(encoder.framesSubmitted() == kFrames);
    const auto stats = buffer.stats();
    CHECK(stats.storedPackets == kFrames);
    CHECK(stats.keyframesStored == kFrames / sc.gopFrames);

    // ---- Snapshot the last 2 seconds — start must be a keyframe ----------
    std::vector<bool>          keys;
    std::vector<std::int64_t>  pts;
    auto r = buffer.snapshotLast(std::chrono::seconds(2),
        [&](const EncodedPacket& p) {
            keys.push_back(p.isKeyframe);
            pts .push_back(p.ptsUsec);
            return true;
        });
    REQUIRE(r.isOk());
    REQUIRE(!keys.empty());
    CHECK(keys.front() == true);

    for (std::size_t i = 1; i < pts.size(); ++i)
        CHECK(pts[i] > pts[i - 1]);

    encoder.shutdown();
    capture.stop();
}

TEST_CASE("Stubbed pipeline routes capture error to App-style sink")
{
    StubCaptureSource capture;

    bool errorSeen = false;
    CaptureError errorCode = CaptureError::None;
    capture.setErrorSink([&](CaptureError e) {
        errorSeen = true;
        errorCode = e;
    });

    CaptureConfig ccfg{};
    REQUIRE(capture.start(ccfg, [](CaptureFrame&&) {}).isOk());
    CHECK(capture.isRunning());

    capture.simulateDeviceLost();

    CHECK(errorSeen);
    CHECK(errorCode == CaptureError::DeviceLost);
    CHECK_FALSE(capture.isRunning());
}
