#pragma once

#include <illusion/render/Shadows.hpp>

#include <array>
#include <span>

// Placement of the cached shadow cascades (ADR 0075): which texels of the light's plane a cascade's cache
// holds, which of them must be drawn again after the camera, the light or a caster moved, and where they are
// in the cache's texture. No GPU code; SceneRenderer draws the pieces.
//
// Light space is shadowLightRotation() of the light: x to the right, y up, z towards the light. Light texels
// number it from its origin: column = x / texel, row = -y / texel. The cache is a square of `size` texels in
// which light texel (column, row) lies at (column mod size, row mod size), so scrolling moves no memory.

namespace illusion
{

/// World to light space of a light travelling along @p direction.
[[nodiscard]] Mat4 shadowLightRotation(Vec3 direction) noexcept;

/// A half-open rectangle of light texels, or of texels of the cache's texture.
struct ShadowTexelRect
{
    i64 left = 0;
    i64 top = 0;
    i64 right = 0;
    i64 bottom = 0;

    [[nodiscard]] bool empty() const noexcept { return right <= left || bottom <= top; }
    [[nodiscard]] i64 area() const noexcept { return empty() ? 0 : (right - left) * (bottom - top); }
    [[nodiscard]] bool contains(const ShadowTexelRect& other) const noexcept
    {
        return other.left >= left && other.top >= top && other.right <= right && other.bottom <= bottom;
    }
    [[nodiscard]] ShadowTexelRect intersection(const ShadowTexelRect& other) const noexcept;
    /// The smallest rectangle that holds both (neither may be empty).
    [[nodiscard]] ShadowTexelRect hull(const ShadowTexelRect& other) const noexcept;

    friend bool operator==(const ShadowTexelRect&, const ShadowTexelRect&) = default;
};

/// A part of a rectangle that is in one piece in the cache's texture.
struct ShadowCachePiece
{
    ShadowTexelRect light;  ///< In light texels.
    ShadowTexelRect pixels; ///< In the texture.
    u32 tile = 0;           ///< Which tileMatrix() draws it.
};

/// The cache of one cascade.
class ShadowCascadeCache
{
public:
    /// A region at most as large as the texture lies in at most this many pieces.
    static constexpr u32 kTiles = 4;
    /// Rectangles to draw again in one frame at most; more are merged.
    static constexpr u32 kMaxRects = 6;

    /// Forgets everything; the next place() draws the whole region. @p resolution is the cascade's, even.
    void configure(u32 resolution, f32 depthSlack) noexcept;
    void invalidate() noexcept { m_valid = false; }
    [[nodiscard]] bool valid() const noexcept { return m_valid; }
    [[nodiscard]] Vec3 direction() const noexcept { return m_direction; }
    /// Width and height of the texture for cascades of @p resolution.
    [[nodiscard]] static u32 textureSize(u32 resolution) noexcept;

    /// Moves the cache to hold @p cascade, which computeShadowCascades() fitted for @p lightDirection, and
    /// starts the frame's list of rectangles. Returns the cascade with the depth range of the cache.
    [[nodiscard]] ShadowCascade place(const ShadowCascade& cascade, Vec3 lightDirection) noexcept;

    /// The light texels a caster covers; empty when it does not reach into the cache or is narrower than a
    /// texel.
    [[nodiscard]] ShadowTexelRect cover(const Sphere& bounds) const noexcept;
    /// Draws the texels of a caster that left again.
    void markDirty(const Sphere& bounds) noexcept;

    /// The rectangles to clear and draw this frame.
    [[nodiscard]] std::span<const ShadowTexelRect> rects() const noexcept
    {
        return {m_rects.data(), m_rectCount};
    }
    /// The texels the cache holds.
    [[nodiscard]] const ShadowTexelRect& region() const noexcept { return m_region; }
    /// The texels of the cascade itself.
    [[nodiscard]] const ShadowTexelRect& window() const noexcept { return m_window; }
    /// True when place() moved the window or the depth range.
    [[nodiscard]] bool moved() const noexcept { return m_moved; }
    [[nodiscard]] f32 texel() const noexcept { return m_texel; }

    /// Splits @p rect (inside region()) into pieces; returns how many.
    u32 split(const ShadowTexelRect& rect, std::span<ShadowCachePiece, kTiles> pieces) const noexcept;
    /// World to clip space of the whole texture for the pieces of @p tile.
    [[nodiscard]] Mat4 tileMatrix(u32 tile) const noexcept;

private:
    void addRect(const ShadowTexelRect& rect) noexcept;

    u32 m_resolution = 0;
    i64 m_size = 1;
    f32 m_slack = 0.0f;
    bool m_valid = false;
    bool m_moved = true;
    Vec3 m_direction{0.0f};
    Mat4 m_rotation{1.0f};
    f32 m_texel = 1.0f;
    f32 m_near = 0.0f; // light-space z of depth 0 (towards the light) and of depth 1
    f32 m_far = 0.0f;
    ShadowTexelRect m_region;
    ShadowTexelRect m_window;
    std::array<ShadowTexelRect, kMaxRects> m_rects{};
    u32 m_rectCount = 0;
};

/// Decides when cached cascades follow a light that turns slowly, such as the sun. Redrawing them for every
/// change would cost more than not caching, so one cascade a frame follows once it is @p step radians behind,
/// or when the light has stopped; a cascade that is far behind follows at once.
class ShadowDirectionTracker
{
public:
    /// True when @p light turned little enough since the last call for the caches to follow it; call it once
    /// a frame, before update().
    [[nodiscard]] bool follows(Vec3 light, f32 step) noexcept;
    /// The direction each of @p caches should be placed with, given the light's current one.
    [[nodiscard]] std::array<Vec3, kMaxShadowCascades> update(std::span<const ShadowCascadeCache> caches,
                                                              Vec3 light, f32 step) noexcept;

private:
    Vec3 m_last{0.0f};
    bool m_turning = true;
};

} // namespace illusion
