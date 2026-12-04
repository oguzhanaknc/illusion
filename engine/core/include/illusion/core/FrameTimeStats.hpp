#pragma once

/// @file
/// Frame-time statistics of a whole run in fixed storage, for finding hitches: the median, percentiles, the
/// worst frame and the frames over a multiple of the median. Adding a frame never allocates.
///
/// ```cpp
/// FrameTimeStats stats;
/// while (running)
/// {
///     const f64 start = monotonicSeconds();
///     frame();
///     stats.add((monotonicSeconds() - start) * 1000.0);
/// }
/// ILL_LOG_INFO("Game", "median {} ms, worst {} ms, {} hitches", stats.medianMs(), stats.worstMs(),
///              stats.countAbove(2.0 * stats.medianMs()));
/// ```

#include <illusion/core/Base.hpp>

#include <array>

namespace illusion
{

/// Counts frame times in a histogram of FrameTimeStats::kBucketMs wide buckets up to kRangeMs (longer frames
/// share one bucket); the mean, the worst frame and its number are exact.
class FrameTimeStats
{
public:
    static constexpr f64 kBucketMs = 0.05; ///< Width of a bucket in milliseconds.
    static constexpr u32 kBuckets = 5000;  ///< Buckets below kRangeMs.
    static constexpr f64 kRangeMs =
        kBucketMs * kBuckets; ///< Frames this long or longer share the last bucket.

    /// Adds a frame of @p milliseconds (negative times count as 0).
    void add(f64 milliseconds) noexcept;

    /// Forgets every frame.
    void clear() noexcept;

    /// Frames added.
    [[nodiscard]] u64 count() const noexcept { return m_count; }

    /// Mean frame time in milliseconds (0 without frames).
    [[nodiscard]] f64 meanMs() const noexcept;

    /// The frame time that @p fraction (0 to 1) of the frames do not exceed, to a bucket's width (the middle
    /// of its bucket; worstMs() for the last one); 0 without frames.
    [[nodiscard]] f64 percentileMs(f64 fraction) const noexcept;

    /// The median frame time, percentileMs(0.5).
    [[nodiscard]] f64 medianMs() const noexcept { return percentileMs(0.5); }

    /// The longest frame in milliseconds (0 without frames).
    [[nodiscard]] f64 worstMs() const noexcept { return m_worst; }

    /// Number of the longest frame, counted from 0 in the order frames were added.
    [[nodiscard]] u64 worstFrame() const noexcept { return m_worstFrame; }

    /// Frames longer than @p milliseconds, to a bucket's width (frames in the bucket of @p milliseconds do
    /// not count).
    [[nodiscard]] u64 countAbove(f64 milliseconds) const noexcept;

private:
    std::array<u32, kBuckets + 1> m_buckets{};
    u64 m_count = 0;
    f64 m_sum = 0.0;
    f64 m_worst = 0.0;
    u64 m_worstFrame = 0;
};

} // namespace illusion
