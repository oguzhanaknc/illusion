#include "ShadowCache.hpp"

#include <algorithm>
#include <cmath>

namespace illusion
{

namespace
{

// A cascade further behind its light than this many steps follows at once.
constexpr f32 kMaxDirectionSteps = 4.0f;

[[nodiscard]] i64 floorDivide(i64 value, i64 divisor) noexcept
{
    return value >= 0 ? value / divisor : -((-value + divisor - 1) / divisor);
}

// Moves the kept range [begin, end) of one axis to hold [first, first + count), with `margin` texels ahead in
// the direction it moved, and at most `size` texels. The texels that are new are [newBegin, newEnd).
void scroll(i64& begin, i64& end, i64 first, i64 count, i64 margin, i64 size, i64& newBegin,
            i64& newEnd) noexcept
{
    newBegin = 0;
    newEnd = 0;
    if (first + count > end)
    {
        newBegin = end;
        end = first + count + margin;
        newEnd = end;
        begin = std::max(begin, end - size);
    }
    else if (first < begin)
    {
        newEnd = begin;
        begin = first - margin;
        newBegin = begin;
        end = std::min(end, begin + size);
    }
}

} // namespace

ShadowTexelRect ShadowTexelRect::intersection(const ShadowTexelRect& other) const noexcept
{
    const ShadowTexelRect result{std::max(left, other.left), std::max(top, other.top),
                                 std::min(right, other.right), std::min(bottom, other.bottom)};
    return result.empty() ? ShadowTexelRect{} : result;
}

ShadowTexelRect ShadowTexelRect::hull(const ShadowTexelRect& other) const noexcept
{
    return {std::min(left, other.left), std::min(top, other.top), std::max(right, other.right),
            std::max(bottom, other.bottom)};
}

void ShadowCascadeCache::configure(u32 resolution, f32 depthSlack) noexcept
{
    *this = ShadowCascadeCache{};
    m_resolution = resolution;
    m_size = textureSize(resolution);
    m_slack = std::max(depthSlack, 0.0f);
}

u32 ShadowCascadeCache::textureSize(u32 resolution) noexcept
{
    return resolution + std::clamp(resolution / 16u, 8u, 128u);
}

ShadowCascade ShadowCascadeCache::place(const ShadowCascade& cascade, Vec3 lightDirection) noexcept
{
    m_rectCount = 0;
    const i64 resolution = m_resolution;
    const i64 margin = m_size - resolution;
    const f32 radius = 0.5f * cascade.worldSize;
    const f32 texel = cascade.worldSize / static_cast<f32>(m_resolution);
    const f32 nearZ = cascade.centre.z - radius + cascade.depthRange;
    const f32 farZ = cascade.centre.z - radius;
    // The cascade's centre is snapped to whole texels.
    const i64 left = static_cast<i64>(std::llround(cascade.centre.x / texel)) - resolution / 2;
    const i64 top = -static_cast<i64>(std::llround(cascade.centre.y / texel)) - resolution / 2;
    const ShadowTexelRect window{left, top, left + resolution, top + resolution};

    // The depth range keeps some slack on both sides, so that it moves rarely; a move draws everything again.
    const bool keepsDepth = nearZ <= m_near && nearZ >= m_near - 2.0f * m_slack && farZ >= m_far;
    const bool keeps = m_valid && lightDirection == m_direction && texel == m_texel && keepsDepth &&
                       !m_region.intersection(window).empty();
    m_moved = !keeps || window != m_window;
    m_window = window;
    if (!keeps)
    {
        m_valid = true;
        m_direction = lightDirection;
        m_rotation = shadowLightRotation(lightDirection);
        m_texel = texel;
        m_near = nearZ + m_slack;
        m_far = farZ - m_slack;
        m_region = {left - margin / 2, top - margin / 2, left - margin / 2 + m_size,
                    top - margin / 2 + m_size};
        addRect(m_region);
    }
    else
    {
        ShadowTexelRect columns;
        ShadowTexelRect rows;
        scroll(m_region.left, m_region.right, left, resolution, margin, m_size, columns.left, columns.right);
        scroll(m_region.top, m_region.bottom, top, resolution, margin, m_size, rows.top, rows.bottom);
        columns.top = m_region.top;
        columns.bottom = m_region.bottom;
        rows.left = m_region.left;
        rows.right = m_region.right;
        addRect(columns);
        addRect(rows);
    }

    ShadowCascade result = cascade;
    result.depthRange = m_near - m_far;
    Mat4 box(0.0f);
    box[0][0] = 1.0f / radius;
    box[3][0] = -cascade.centre.x / radius;
    box[1][1] = 1.0f / radius;
    box[3][1] = -cascade.centre.y / radius;
    box[2][2] = -1.0f / result.depthRange;
    box[3][2] = m_near / result.depthRange;
    box[3][3] = 1.0f;
    result.viewProjection = box * m_rotation;
    return result;
}

ShadowTexelRect ShadowCascadeCache::cover(const Sphere& bounds) const noexcept
{
    const Vec3 centre = Vec3(m_rotation * Vec4(bounds.center, 1.0f));
    if (bounds.radius < 0.5f * m_texel || centre.z - bounds.radius > m_near ||
        centre.z + bounds.radius < m_far)
    {
        return {};
    }
    // Clamped before the conversion: a caster may be far larger than the region, or far away. A texel of
    // rounding on each side.
    const auto texels = [this](f32 distance, i64 low, i64 high) {
        const f64 value = std::floor(static_cast<f64>(distance) / static_cast<f64>(m_texel));
        return static_cast<i64>(std::clamp(value, static_cast<f64>(low), static_cast<f64>(high)));
    };
    const ShadowTexelRect rect{
        texels(centre.x - bounds.radius, m_region.left, m_region.right) - 1,
        texels(-centre.y - bounds.radius, m_region.top, m_region.bottom) - 1,
        texels(centre.x + bounds.radius, m_region.left - 2, m_region.right) + 2,
        texels(-centre.y + bounds.radius, m_region.top - 2, m_region.bottom) + 2,
    };
    return rect.intersection(m_region);
}

void ShadowCascadeCache::markDirty(const Sphere& bounds) noexcept
{
    addRect(cover(bounds));
}

void ShadowCascadeCache::addRect(const ShadowTexelRect& rect) noexcept
{
    if (rect.empty())
    {
        return;
    }
    // Joins the rectangle it grows least, when that draws no more texels than both alone or the list is full.
    u32 best = m_rectCount;
    i64 bestGrowth = 0;
    for (u32 i = 0; i < m_rectCount; ++i)
    {
        const i64 growth = m_rects[i].hull(rect).area() - m_rects[i].area();
        if (best == m_rectCount || growth < bestGrowth)
        {
            best = i;
            bestGrowth = growth;
        }
    }
    if (best < m_rectCount && (bestGrowth <= rect.area() || m_rectCount == kMaxRects))
    {
        m_rects[best] = m_rects[best].hull(rect);
        return;
    }
    m_rects[m_rectCount++] = rect;
}

u32 ShadowCascadeCache::split(const ShadowTexelRect& rect,
                              std::span<ShadowCachePiece, kTiles> pieces) const noexcept
{
    const i64 firstColumn = floorDivide(m_region.left, m_size);
    const i64 firstRow = floorDivide(m_region.top, m_size);
    u32 count = 0;
    for (u32 tile = 0; tile < kTiles; ++tile)
    {
        const i64 left = (firstColumn + (tile & 1)) * m_size;
        const i64 top = (firstRow + (tile >> 1)) * m_size;
        const ShadowTexelRect part = rect.intersection({left, top, left + m_size, top + m_size});
        if (!part.empty())
        {
            pieces[count++] = {
                part, {part.left - left, part.top - top, part.right - left, part.bottom - top}, tile};
        }
    }
    return count;
}

Mat4 ShadowCascadeCache::tileMatrix(u32 tile) const noexcept
{
    const i64 column = floorDivide(m_region.left, m_size) + (tile & 1);
    const i64 row = floorDivide(m_region.top, m_size) + (tile >> 1);
    const f32 scale = 2.0f / (m_texel * static_cast<f32>(m_size));
    Mat4 box(0.0f);
    box[0][0] = scale;
    box[3][0] = -static_cast<f32>(2 * column + 1);
    box[1][1] = scale;
    box[3][1] = static_cast<f32>(2 * row + 1);
    box[2][2] = -1.0f / (m_near - m_far);
    box[3][2] = m_near / (m_near - m_far);
    box[3][3] = 1.0f;
    return box * m_rotation;
}

bool ShadowDirectionTracker::follows(Vec3 light, f32 step) noexcept
{
    const f32 turned = glm::length(light - m_last);
    m_turning = light != m_last;
    m_last = light;
    return !m_turning || turned <= kMaxDirectionSteps * step;
}

std::array<Vec3, kMaxShadowCascades>
ShadowDirectionTracker::update(std::span<const ShadowCascadeCache> caches, Vec3 light, f32 step) noexcept
{
    std::array<Vec3, kMaxShadowCascades> directions{};
    directions.fill(light);
    usize next = caches.size();
    f32 farthest = 0.0f;
    for (usize c = 0; c < caches.size() && c < directions.size(); ++c)
    {
        // Between unit vectors this close, the distance is the angle.
        const f32 behind = glm::length(caches[c].direction() - light);
        if (!caches[c].valid() || behind > kMaxDirectionSteps * step)
        {
            continue;
        }
        directions[c] = caches[c].direction();
        if (behind > farthest && (behind > step || !m_turning))
        {
            farthest = behind;
            next = c;
        }
    }
    if (next < caches.size() && next < directions.size())
    {
        directions[next] = light;
    }
    return directions;
}

} // namespace illusion
