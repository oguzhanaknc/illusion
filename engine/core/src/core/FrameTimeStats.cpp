#include <illusion/core/FrameTimeStats.hpp>

#include <algorithm>
#include <cmath>

namespace illusion
{

void FrameTimeStats::add(f64 milliseconds) noexcept
{
    milliseconds = std::max(milliseconds, 0.0);
    const u32 bucket = milliseconds >= kRangeMs
                           ? kBuckets
                           : std::min(static_cast<u32>(milliseconds / kBucketMs), kBuckets - 1);
    ++m_buckets[bucket];
    if (m_count == 0 || milliseconds > m_worst)
    {
        m_worst = milliseconds;
        m_worstFrame = m_count;
    }
    ++m_count;
    m_sum += milliseconds;
}

void FrameTimeStats::clear() noexcept
{
    *this = FrameTimeStats{};
}

f64 FrameTimeStats::meanMs() const noexcept
{
    return m_count == 0 ? 0.0 : m_sum / static_cast<f64>(m_count);
}

f64 FrameTimeStats::percentileMs(f64 fraction) const noexcept
{
    if (m_count == 0)
    {
        return 0.0;
    }
    const f64 clamped = std::clamp(fraction, 0.0, 1.0);
    const u64 rank = std::max<u64>(1, static_cast<u64>(std::ceil(clamped * static_cast<f64>(m_count))));
    u64 seen = 0;
    for (u32 bucket = 0; bucket < kBuckets; ++bucket)
    {
        seen += m_buckets[bucket];
        if (seen >= rank)
        {
            return std::min((static_cast<f64>(bucket) + 0.5) * kBucketMs, m_worst);
        }
    }
    return m_worst;
}

u64 FrameTimeStats::countAbove(f64 milliseconds) const noexcept
{
    if (milliseconds < 0.0)
    {
        return m_count;
    }
    if (milliseconds >= kRangeMs)
    {
        return milliseconds < m_worst ? m_buckets[kBuckets] : 0;
    }
    u64 above = 0;
    for (u32 bucket = static_cast<u32>(milliseconds / kBucketMs) + 1; bucket <= kBuckets; ++bucket)
    {
        above += m_buckets[bucket];
    }
    return above;
}

} // namespace illusion
