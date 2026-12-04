// The player's --frame-log writer.

#include "TestSupport.hpp"

#include <doctest/doctest.h>

#include <FrameLog.hpp>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

using namespace illusion;
using namespace illusion::detail;

namespace
{

std::vector<std::string> readLines(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << file.rdbuf();
    std::vector<std::string> lines;
    std::istringstream text(buffer.str());
    for (std::string line; std::getline(text, line);)
    {
        lines.push_back(line);
    }
    return lines;
}

} // namespace

TEST_CASE("the frame log writes a header and one row per frame across its buffer")
{
    const test::TempDirectory directory;
    const std::filesystem::path path = directory.path / "frames.csv";
    FrameLog log;
    REQUIRE(log.open(path));
    const usize frames = FrameLog::kBufferRows * 2 + 3;
    for (usize i = 0; i < frames; ++i)
    {
        FrameLogRow row;
        row.frame = i;
        row.cpuMs = 2.5;
        row.drawCalls = 7;
        row.triangles = 1000 + i;
        if (i == 5)
        {
            row.gpu.valid = true;
            row.gpu.shadows = 1.25f;
            row.gpu.shading = 3.5f;
        }
        log.add(row);
    }
    REQUIRE(log.close());
    CHECK_FALSE(log.isOpen());

    const std::vector<std::string> lines = readLines(path);
    REQUIRE(lines.size() == frames + 1);
    CHECK(lines[0] == FrameLog::header());
    CHECK(lines[1] == "0,2.500,0,0.000,0.000,0.000,0.000,0.000,0.000,0.000,7,1000");
    CHECK(lines[6] == "5,2.500,1,1.250,0.000,0.000,3.500,0.000,0.000,0.000,7,1005");
    CHECK(lines.back().starts_with(std::to_string(frames - 1) + ","));
}

TEST_CASE("a frame log that cannot be opened ignores rows")
{
    const test::TempDirectory directory;
    FrameLog log;
    CHECK_FALSE(log.open(directory.path / "missing" / "frames.csv"));
    log.add(FrameLogRow{});
    CHECK(log.close());
}

TEST_CASE("adding a frame to an open log does not allocate")
{
    const test::TempDirectory directory;
    FrameLog log;
    REQUIRE(log.open(directory.path / "frames.csv"));
    const test::ScopedAllocationCounter allocations;
    for (usize i = 0; i < FrameLog::kBufferRows; ++i)
    {
        log.add(FrameLogRow{.frame = i, .cpuMs = 1.0, .gpu = {}, .drawCalls = 1, .triangles = 1});
    }
    CHECK(allocations.count() == 0);
    REQUIRE(log.close());
}
