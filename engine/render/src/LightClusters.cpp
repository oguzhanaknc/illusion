#include "LightClusters.hpp"

#include <illusion/core/Profiler.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace illusion
{
namespace
{

// Slices per unit of log(depth / kClusterNear): slices 1 to kClusterSlices - 1 cover [near, far).
const f32 kSliceScale = static_cast<f32>(kClusterSlices - 1) / std::log(kClusterFar / kClusterNear);

// Depth below which a projected corner is treated as being at the eye: the rectangle covers the screen.
constexpr f32 kMinCornerDepth = 1e-3f;

} // namespace

u32 clusterSlice(f32 viewDepth) noexcept
{
    if (!(viewDepth >= kClusterNear))
    {
        return 0;
    }
    const f32 slice = 1.0f + std::floor(std::log(viewDepth / kClusterNear) * kSliceScale);
    return slice >= static_cast<f32>(kClusterSlices - 1) ? kClusterSlices - 1 : static_cast<u32>(slice);
}

f32 clusterSliceStart(u32 slice) noexcept
{
    if (slice == 0)
    {
        return 0.0f;
    }
    return kClusterNear * std::exp(static_cast<f32>(slice - 1) / kSliceScale);
}

LightClusterBuilder::LightClusterBuilder(u32 maxLights)
    : m_maxLights(maxLights)
    , m_grid(std::make_unique<u32[]>(kClusterCount + kMaxClusterLightIndices))
    , m_counts(std::make_unique<u32[]>(kClusterCount))
    , m_rects(std::make_unique<SliceRect[]>(static_cast<usize>(maxLights) * kClusterSlices))
{
    std::fill_n(m_grid.get(), kClusterCount, 0u);
}

std::span<const u32> LightClusterBuilder::lightsOf(u32 cluster) const noexcept
{
    const u32 entry = m_grid[cluster];
    const u32 offset = entry & ((1u << kClusterOffsetBits) - 1u);
    return {m_grid.get() + kClusterCount + offset, entry >> kClusterOffsetBits};
}

void LightClusterBuilder::build(const Mat4& view, const Mat4& projection,
                                std::span<const Sphere> lights) noexcept
{
    ILL_PROFILE_SCOPE();
    const u32 lightCount = static_cast<u32>(std::min<usize>(lights.size(), m_maxLights));
    std::fill_n(m_counts.get(), kClusterCount, 0u);

    // The tile rectangle covering the view-space box x in [x0, x1], y in [y0, y1], depth in [d0, d1].
    const auto rectOf = [&](Vec2 low, Vec2 high, f32 d0, f32 d1) {
        f32 u0 = std::numeric_limits<f32>::max();
        f32 v0 = u0;
        f32 u1 = -u0;
        f32 v1 = -u0;
        bool eye = false;
        for (u32 corner = 0; corner < 8; ++corner)
        {
            const Vec4 point((corner & 1u) != 0 ? high.x : low.x, (corner & 2u) != 0 ? high.y : low.y,
                             -((corner & 4u) != 0 ? d1 : d0), 1.0f);
            const Vec4 clip = projection * point;
            if (!(clip.w > kMinCornerDepth))
            {
                eye = true;
                break;
            }
            const f32 u = clip.x / clip.w * 0.5f + 0.5f;
            const f32 v = 0.5f - clip.y / clip.w * 0.5f;
            u0 = std::min(u0, u);
            u1 = std::max(u1, u);
            v0 = std::min(v0, v);
            v1 = std::max(v1, v);
        }
        if (eye)
        {
            return SliceRect{0, 0, static_cast<u8>(kClusterTilesX - 1), static_cast<u8>(kClusterTilesY - 1)};
        }
        // A small margin keeps the sub-pixel jitter of TAA from moving a lit pixel out of the rectangle.
        constexpr f32 kMargin = 1e-3f;
        if (u1 < -kMargin || v1 < -kMargin || u0 > 1.0f + kMargin || v0 > 1.0f + kMargin)
        {
            return SliceRect{1, 1, 0, 0};
        }
        const auto tile = [](f32 coordinate, u32 tiles) {
            const f32 scaled = std::floor(coordinate * static_cast<f32>(tiles));
            return static_cast<u8>(std::clamp(scaled, 0.0f, static_cast<f32>(tiles - 1)));
        };
        return SliceRect{tile(u0 - kMargin, kClusterTilesX), tile(v0 - kMargin, kClusterTilesY),
                         tile(u1 + kMargin, kClusterTilesX), tile(v1 + kMargin, kClusterTilesY)};
    };

    for (u32 light = 0; light < lightCount; ++light)
    {
        SliceRect* rects = m_rects.get() + static_cast<usize>(light) * kClusterSlices;
        const Sphere& sphere = lights[light];
        const Vec3 center(view * Vec4(sphere.center, 1.0f));
        const f32 radius = sphere.radius;
        const f32 depth = -center.z;
        const bool valid = radius > 0.0f && std::isfinite(radius) && std::isfinite(depth) &&
                           std::isfinite(center.x) && std::isfinite(center.y) && depth + radius > 0.0f;
        const u32 first = valid ? clusterSlice(depth - radius) : kClusterSlices;
        const u32 last = valid ? clusterSlice(depth + radius) : 0u;
        for (u32 slice = 0; slice < kClusterSlices; ++slice)
        {
            rects[slice] = SliceRect{1, 1, 0, 0};
            if (slice < first || slice > last)
            {
                continue;
            }
            // The part of the sphere within the slice: the disc at the slice depth nearest its centre bounds
            // it across, the sphere and the slice along the axis.
            const f32 start = clusterSliceStart(slice);
            const f32 end =
                std::max(slice + 1 < kClusterSlices ? clusterSliceStart(slice + 1) : depth + radius, start);
            const f32 nearest = std::clamp(depth, start, end);
            const f32 offset = nearest - depth;
            const f32 squared = radius * radius - offset * offset;
            if (squared < 0.0f)
            {
                continue;
            }
            const f32 disc = std::sqrt(squared);
            const f32 d0 = std::max(std::max(start, depth - radius), kMinCornerDepth);
            const f32 d1 = std::max(std::min(end, depth + radius), d0);
            const SliceRect rect = rectOf(Vec2(center.x - disc, center.y - disc),
                                          Vec2(center.x + disc, center.y + disc), d0, d1);
            rects[slice] = rect;
            for (u32 y = rect.y0; y <= rect.y1 && rect.x0 <= rect.x1; ++y)
            {
                for (u32 x = rect.x0; x <= rect.x1; ++x)
                {
                    ++m_counts[clusterIndex(x, y, slice)];
                }
            }
        }
    }

    // Offsets in cluster order; lists that do not fit are shortened (the highest light indices go).
    u32 offset = 0;
    m_dropped = 0;
    for (u32 cluster = 0; cluster < kClusterCount; ++cluster)
    {
        const u32 wanted = m_counts[cluster];
        const u32 count = std::min(wanted, kMaxClusterLightIndices - offset);
        m_dropped += wanted - count;
        m_grid[cluster] = offset | (count << kClusterOffsetBits);
        m_counts[cluster] = 0; // now the number written
        offset += count;
    }
    m_indexCount = offset;

    u32* indices = m_grid.get() + kClusterCount;
    for (u32 light = 0; light < lightCount; ++light)
    {
        const SliceRect* rects = m_rects.get() + static_cast<usize>(light) * kClusterSlices;
        for (u32 slice = 0; slice < kClusterSlices; ++slice)
        {
            const SliceRect rect = rects[slice];
            for (u32 y = rect.y0; y <= rect.y1 && rect.x0 <= rect.x1; ++y)
            {
                for (u32 x = rect.x0; x <= rect.x1; ++x)
                {
                    const u32 cluster = clusterIndex(x, y, slice);
                    const u32 entry = m_grid[cluster];
                    u32& written = m_counts[cluster];
                    if (written < (entry >> kClusterOffsetBits))
                    {
                        indices[(entry & ((1u << kClusterOffsetBits) - 1u)) + written++] = light;
                    }
                }
            }
        }
    }
}

} // namespace illusion
