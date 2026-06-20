// ---------------------------------------------------------------------------
// ReplayBufferTest — single-threaded unit tests.
//
// The buffer's hot path is push/snapshot; the interesting behaviours are:
//   * IDR alignment in snapshotLast (no decodable clip without a leading IDR)
//   * Time-based eviction at the configured span
//   * Size-based eviction under sustained over-bitrate
//   * Wrap-around padding (kept invisible to the visitor)
//   * Stats / dropped counters
//
// All tests construct synthetic packets via PacketPool — no encoder needed.
// ---------------------------------------------------------------------------

#include <doctest/doctest.h>

#include "buffer/ReplayBuffer.h"
#include "encode/EncodedPacket.h"
#include "encode/PacketPool.h"

#include <chrono>
#include <cstring>
#include <vector>

using namespace steiger;

namespace
{

// Helper: synthesize one pooled packet at (ptsUsec, isKey) with `bytes` of
// payload. Caller is expected to push() it into the buffer immediately —
// the move-from leaves the local object empty.
EncodedPacket makePacket(PacketPool& pool, std::int64_t ptsUsec,
                          bool isKey, std::uint32_t bytes)
{
    auto opt = pool.acquire();
    REQUIRE(opt.has_value());
    auto pkt = std::move(*opt);
    pkt.size         = std::min(bytes, pkt.capacity);
    pkt.ptsUsec      = ptsUsec;
    pkt.dtsUsec      = ptsUsec;
    pkt.durationUsec = 16'666; // ~60 fps
    pkt.isKeyframe   = isKey;
    std::memset(pkt.data, 0x55, pkt.size);
    return pkt;
}

} // namespace

TEST_CASE("ReplayBuffer rejects zero / negative init")
{
    ReplayBuffer buf;
    auto r = buf.initialize(std::chrono::seconds(0), 1000);
    CHECK(r.isErr());
    r = buf.initialize(std::chrono::seconds(10), 0);
    CHECK(r.isErr());
}

TEST_CASE("ReplayBuffer push + snapshot returns IDR-aligned range")
{
    PacketPool pool;
    REQUIRE(pool.initialize(/*slotBytes=*/64 * 1024, /*slotCount=*/64));

    ReplayBuffer buf;
    REQUIRE(buf.initialize(std::chrono::seconds(10), /*peakKbps=*/8000).isOk());

    // 5 seconds of "60 fps" packets, IDR every 60 frames.
    constexpr int kFrames = 60 * 5;
    constexpr std::int64_t kStep = 16'666;
    for (int i = 0; i < kFrames; ++i)
    {
        const bool key = (i % 60 == 0);
        buf.push(makePacket(pool, i * kStep, key, 4 * 1024));
    }

    auto stats = buf.stats();
    CHECK(stats.storedPackets == kFrames);
    CHECK(stats.keyframesStored == 5); // frames 0,60,120,180,240

    // Snapshot the last 2 seconds — should start with the IDR that covers
    // the requested span (frame 180).
    std::vector<std::int64_t> seenPts;
    std::int64_t firstPts = -1;
    bool firstWasKey = false;
    auto r = buf.snapshotLast(std::chrono::seconds(2),
        [&](const EncodedPacket& p) {
            if (firstPts < 0) { firstPts = p.ptsUsec; firstWasKey = p.isKeyframe; }
            seenPts.push_back(p.ptsUsec);
            return true;
        });
    CHECK(r.isOk());
    CHECK(firstWasKey);
    CHECK_FALSE(seenPts.empty());

    // Strictly monotonic PTS.
    for (std::size_t i = 1; i < seenPts.size(); ++i)
        CHECK(seenPts[i] > seenPts[i - 1]);
}

TEST_CASE("ReplayBuffer evicts by configured time span")
{
    PacketPool pool;
    REQUIRE(pool.initialize(64 * 1024, 64));

    ReplayBuffer buf;
    REQUIRE(buf.initialize(std::chrono::seconds(1), /*peakKbps=*/8000).isOk());

    // Push 3 seconds of data → only ~1 second should remain.
    constexpr std::int64_t kStep = 16'666;
    for (int i = 0; i < 180; ++i)
    {
        const bool key = (i % 30 == 0);
        buf.push(makePacket(pool, i * kStep, key, 4 * 1024));
    }
    const auto stats = buf.stats();
    // Span should be near 1 second; allow ±2 frames of slack.
    CHECK(stats.spanUsec <= 1'050'000);
    CHECK(stats.storedPackets >= 30);
    CHECK(stats.storedPackets <= 70);
}

TEST_CASE("ReplayBuffer evicts by size under sustained over-bitrate")
{
    PacketPool pool;
    // Big packets, tight slab.
    REQUIRE(pool.initialize(/*slotBytes=*/256 * 1024, /*slotCount=*/32));

    ReplayBuffer buf;
    // 10 s × 1000 kbps = 1.25 MB slab + 8 MB slack ≈ 9.25 MB. We'll push
    // ~32 MB worth of packets and confirm size-based eviction keeps state
    // consistent (no infinite growth, no crash).
    REQUIRE(buf.initialize(std::chrono::seconds(10), 1000).isOk());

    constexpr std::int64_t kStep = 16'666;
    for (int i = 0; i < 256; ++i)
        buf.push(makePacket(pool, i * kStep, (i % 30 == 0), 128 * 1024));

    const auto stats = buf.stats();
    CHECK(stats.storedBytes <= buf.slabCapacity());
    CHECK(stats.storedPackets > 0);
    // We pushed huge packets so we expect a healthy eviction count too.
    CHECK(stats.storedPackets < 256);
}

TEST_CASE("ReplayBuffer snapshot fails on empty buffer")
{
    PacketPool pool;
    REQUIRE(pool.initialize(64 * 1024, 8));

    ReplayBuffer buf;
    REQUIRE(buf.initialize(std::chrono::seconds(10), 1000).isOk());

    auto r = buf.snapshotLast(std::chrono::seconds(1), [](auto&) { return true; });
    CHECK(r.isErr());
}

TEST_CASE("ReplayBuffer clear resets stats but preserves slab capacity")
{
    PacketPool pool;
    REQUIRE(pool.initialize(64 * 1024, 16));

    ReplayBuffer buf;
    REQUIRE(buf.initialize(std::chrono::seconds(5), 4000).isOk());

    const auto cap = buf.slabCapacity();
    for (int i = 0; i < 10; ++i)
        buf.push(makePacket(pool, i * 16'666, i == 0, 4 * 1024));
    CHECK(buf.stats().storedPackets == 10);

    buf.clear();
    CHECK(buf.stats().storedPackets == 0);
    CHECK(buf.stats().storedBytes  == 0);
    CHECK(buf.slabCapacity() == cap);
}

TEST_CASE("ReplayBuffer drops packets larger than slab")
{
    PacketPool pool;
    // Slot capacity dwarfs the buffer's slab.
    REQUIRE(pool.initialize(/*slotBytes=*/16 * 1024 * 1024, /*slotCount=*/4));

    ReplayBuffer buf;
    REQUIRE(buf.initialize(std::chrono::seconds(1), 100).isOk()); // tiny slab
    const auto cap = buf.slabCapacity();

    // Build a packet bigger than the slab.
    auto opt = pool.acquire();
    REQUIRE(opt.has_value());
    auto pkt = std::move(*opt);
    pkt.size       = static_cast<std::uint32_t>(cap + 1024);
    pkt.ptsUsec    = 0;
    pkt.isKeyframe = true;
    std::memset(pkt.data, 0x55, pkt.size);

    buf.push(std::move(pkt));
    CHECK(buf.totalDropped() == 1);
    CHECK(buf.stats().storedPackets == 0);
}
