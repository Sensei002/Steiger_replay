// ---------------------------------------------------------------------------
// RetentionPrunerTest — fs-based unit tests.
//
// Fixtures create per-test directories under temp_directory_path() so tests
// run concurrently. Each test cleans up after itself in a RAII guard so a
// failed assert doesn't leak files.
// ---------------------------------------------------------------------------

#include <doctest/doctest.h>

#include "clip/RetentionPruner.h"

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

using namespace steiger;

namespace
{

struct TempDir
{
    std::filesystem::path path;

    TempDir()
    {
        auto base = std::filesystem::temp_directory_path();
        char name[64];
        std::snprintf(name, sizeof(name), "steiger-retention-%llu-%p",
                      static_cast<unsigned long long>(
                          std::chrono::steady_clock::now().time_since_epoch().count()),
                      static_cast<const void*>(this));
        path = base / name;
        std::filesystem::create_directories(path);
    }

    ~TempDir()
    {
        std::error_code ec;
        std::filesystem::remove_all(path, ec);
    }

    std::filesystem::path makeFile(const std::wstring& name, std::size_t bytes,
                                    int mtimeOffsetSec = 0) const
    {
        auto p = path / name;
        std::ofstream f(p, std::ios::binary);
        f.write(std::string(bytes, '\0').data(),
                static_cast<std::streamsize>(bytes));
        f.close();
        if (mtimeOffsetSec != 0)
        {
            const auto base = std::filesystem::last_write_time(p);
            std::filesystem::last_write_time(
                p, base + std::chrono::seconds(mtimeOffsetSec));
        }
        return p;
    }
};

} // namespace

TEST_CASE("RetentionPruner is a no-op when both limits are disabled")
{
    TempDir dir;
    dir.makeFile(L"a.mp4", 1024);
    dir.makeFile(L"b.mp4", 1024);

    RetentionPolicy policy{ /*maxCount=*/UINT32_MAX, /*maxBytes=*/0 };
    auto rep = RetentionPruner::prune(dir.path, policy);
    CHECK(rep.filesDeleted == 0);
    CHECK(rep.bytesReclaimed == 0);
}

TEST_CASE("RetentionPruner is a no-op on missing directory")
{
    auto p = std::filesystem::temp_directory_path() / L"steiger-no-such-dir-xyz";
    RetentionPolicy policy{ 1, 1 };
    auto rep = RetentionPruner::prune(p, policy);
    CHECK(rep.filesDeleted == 0);
    CHECK(rep.scanned      == 0);
}

TEST_CASE("RetentionPruner removes oldest by count")
{
    TempDir dir;
    // Older clip first; mtimeOffsetSec is relative to "now".
    dir.makeFile(L"oldest.mp4", 1024, -200);
    dir.makeFile(L"middle.mp4", 1024, -100);
    dir.makeFile(L"newest.mp4", 1024,    0);

    RetentionPolicy policy{ /*maxCount=*/1, /*maxBytes=*/0 };
    auto rep = RetentionPruner::prune(dir.path, policy);
    CHECK(rep.filesDeleted == 2);
    CHECK(std::filesystem::exists(dir.path / L"newest.mp4"));
    CHECK_FALSE(std::filesystem::exists(dir.path / L"oldest.mp4"));
    CHECK_FALSE(std::filesystem::exists(dir.path / L"middle.mp4"));
}

TEST_CASE("RetentionPruner removes oldest until under byte budget")
{
    TempDir dir;
    dir.makeFile(L"a.mp4", 4 * 1024, -300);
    dir.makeFile(L"b.mp4", 4 * 1024, -200);
    dir.makeFile(L"c.mp4", 4 * 1024, -100);
    dir.makeFile(L"d.mp4", 4 * 1024,    0);

    // 16 KB total; cap at 9 KB → drop two oldest, keep two newest.
    RetentionPolicy policy{ /*maxCount=*/UINT32_MAX, /*maxBytes=*/9 * 1024 };
    auto rep = RetentionPruner::prune(dir.path, policy);
    CHECK(rep.filesDeleted == 2);
    CHECK(std::filesystem::exists(dir.path / L"c.mp4"));
    CHECK(std::filesystem::exists(dir.path / L"d.mp4"));
    CHECK_FALSE(std::filesystem::exists(dir.path / L"a.mp4"));
    CHECK_FALSE(std::filesystem::exists(dir.path / L"b.mp4"));
}

TEST_CASE("RetentionPruner ignores .part and other extensions")
{
    TempDir dir;
    dir.makeFile(L"clip.mp4",      1024, -100);
    dir.makeFile(L"clip.mp4.part", 1024, -200); // in-progress save
    dir.makeFile(L"notes.txt",     1024, -200);

    // maxCount=0 means "keep zero clips" — the .mp4 must go and the other
    // extensions must survive.
    auto rep = RetentionPruner::prune(dir.path,
        RetentionPolicy{ /*maxCount=*/0, /*maxBytes=*/0 });
    CHECK(rep.filesDeleted == 1);
    CHECK_FALSE(std::filesystem::exists(dir.path / L"clip.mp4"));
    CHECK(std::filesystem::exists(dir.path / L"clip.mp4.part"));
    CHECK(std::filesystem::exists(dir.path / L"notes.txt"));
}

TEST_CASE("RetentionPruner reports scanned count even when nothing deleted")
{
    TempDir dir;
    dir.makeFile(L"a.mp4", 1024);
    dir.makeFile(L"b.mp4", 1024);
    dir.makeFile(L"c.mp4", 1024);

    RetentionPolicy policy{ /*maxCount=*/100, /*maxBytes=*/0 };
    auto rep = RetentionPruner::prune(dir.path, policy);
    CHECK(rep.filesDeleted == 0);
    CHECK(rep.scanned      == 3);
}
