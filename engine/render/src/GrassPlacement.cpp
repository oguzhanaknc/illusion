#include "GrassPlacement.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace illusion
{

f32 grassKeep(f32 distance, f32 fullDistance) noexcept
{
    return std::min(fullDistance / std::max(distance, 1e-3f), 1.0f);
}

f32 grassReach(f32 density, f32 distance) noexcept
{
    const f32 cell = 1.0f / std::sqrt(density);
    // Two cells less, for the part of a cell at either end.
    return std::min(distance, 0.5f * static_cast<f32>(kMaxGrassGridEdge - 2) * cell);
}

f32 grassAround(f32 density, f32 fullDistance, f32 reach, f32 area, f32 nearest) noexcept
{
    if (nearest >= reach)
    {
        return 0.0f;
    }
    constexpr f32 kPi = std::numbers::pi_v<f32>;
    // The integral of grassKeep() over the disc.
    const f32 full = std::min(fullDistance, reach);
    const f32 disc = kPi * full * full + 2.0f * kPi * full * (reach - full);
    return density * std::min(disc, area * grassKeep(nearest, fullDistance));
}

GrassArea GrassArea::intersection(const GrassArea& other) const noexcept
{
    return GrassArea{glm::max(min, other.min), glm::min(max, other.max)};
}

f32 GrassArea::distance(Vec2 point) const noexcept
{
    return glm::length(glm::max(glm::max(min - point, point - max), Vec2(0.0f)));
}

GrassArea grassViewArea(const Mat4& view, const Mat4& projection, Vec3 position, f32 reach,
                        f32 margin) noexcept
{
    const Vec2 center(position.x, position.z);
    GrassArea area{center - Vec2(reach), center + Vec2(reach)};
    if (projection[3][3] != 1.0f) // perspective
    {
        // The four edges of the frustum, up to the plane at `reach`: everything seen within it is between the
        // camera and their ends.
        const Mat4 toWorld = glm::inverse(view);
        GrassArea seen{center, center};
        for (u32 corner = 0; corner < 4; ++corner)
        {
            const Vec2 ndc((corner & 1u) != 0 ? 1.0f : -1.0f, (corner & 2u) != 0 ? 1.0f : -1.0f);
            // clip.xy = scale * view.xy + offset * view.z and clip.w = -view.z.
            const Vec3 direction((ndc.x + projection[2][0]) / projection[0][0],
                                 (ndc.y + projection[2][1]) / projection[1][1], -1.0f);
            const Vec3 end = Vec3(toWorld * Vec4(direction * reach, 1.0f));
            seen.min = glm::min(seen.min, Vec2(end.x, end.z));
            seen.max = glm::max(seen.max, Vec2(end.x, end.z));
        }
        area = area.intersection(seen);
    }
    area.min -= Vec2(margin);
    area.max += Vec2(margin);
    return area;
}

GrassGrid grassGrid(const GrassArea& area, f32 cellSize) noexcept
{
    GrassGrid grid;
    if (area.empty() || !(cellSize > 0.0f))
    {
        return grid;
    }
    // Cell numbers stay exact in the shader's floats; nobody plants grass a million cells from the origin.
    constexpr f32 kLastCell = 1.0e6f;
    const Vec2 first = glm::clamp(glm::floor(area.min / cellSize), Vec2(-kLastCell), Vec2(kLastCell));
    const Vec2 last = glm::clamp(glm::floor(area.max / cellSize), Vec2(-kLastCell), Vec2(kLastCell));
    grid.first = IVec2(first);
    grid.count = glm::min(UVec2(last - first) + 1u, UVec2(kMaxGrassGridEdge));
    return grid;
}

} // namespace illusion
