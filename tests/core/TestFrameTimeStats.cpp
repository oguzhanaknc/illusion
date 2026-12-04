#include "TestSupport.hpp"

#include <illusion/core/FrameTimeStats.hpp>

#include <doctest/doctest.h>

using namespace illusion;

TEST_CASE("frame-time stats without frames are all zero")
{
    const FrameTimeStats stats;
    CHECK(stats.count() == 0);
    CHECK(stats.meanMs() == 0.0);
    CHECK(stats.medianMs() == 0.0);
    CHECK(stats.worstMs() == 0.0);
    CHECK(stats.countAbove(1.0) == 0);
}

TEST_CASE("frame-time stats give the median, percentiles and the frames over twice the median")
{
    FrameTimeStats stats;
    for (int i = 0; i < 97; ++i)
    {
        stats.add(8.0);
    }
    stats.add(17.0);
    stats.add(40.0);
    stats.add(9.0);
    CHECK(stats.count() == 100);
    CHECK(stats.medianMs() == doctest::Approx(8.0).epsilon(0.01));
    CHECK(stats.percentileMs(0.98) == doctest::Approx(9.0).epsilon(0.01));
    CHECK(stats.percentileMs(1.0) == doctest::Approx(40.0).epsilon(0.01));
    CHECK(stats.worstMs() == 40.0);
    CHECK(stats.worstFrame() == 98);
    CHECK(stats.meanMs() == doctest::Approx((97.0 * 8.0 + 17.0 + 40.0 + 9.0) / 100.0));
    CHECK(stats.countAbove(2.0 * stats.medianMs()) == 2);
    CHECK(stats.countAbove(-1.0) == 100);
}

TEST_CASE("frames past the histogram's range count in its last bucket with the exact worst time")
{
    FrameTimeStats stats;
    stats.add(1.0);
    stats.add(7900.0);
    stats.add(-3.0);
    CHECK(stats.worstMs() == 7900.0);
    CHECK(stats.worstFrame() == 1);
    CHECK(stats.percentileMs(1.0) == 7900.0);
    CHECK(stats.countAbove(2.0) == 1);
    CHECK(stats.countAbove(FrameTimeStats::kRangeMs + 1.0) == 1);
    CHECK(stats.countAbove(8000.0) == 0);
    stats.clear();
    CHECK(stats.count() == 0);
}

TEST_CASE("adding a frame time does not allocate")
{
    FrameTimeStats stats;
    test::ScopedAllocationCounter allocations;
    for (int i = 0; i < 1000; ++i)
    {
        stats.add(static_cast<f64>(i) * 0.1);
    }
    CHECK(allocations.count() == 0);
}
