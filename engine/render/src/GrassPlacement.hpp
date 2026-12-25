#pragma once

// The CPU's part of placing grass (ADR 0076): how many tufts a distance keeps, how dense all grass of a view
// may be, and which cells of the world-wide placement grid a view has to look at. No GPU code; the formulas
// that Grass.slang repeats say so.

#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>

#include <array>

namespace illusion
{

/// Tufts leave one after the other as grassKeep() falls: each shrinks to nothing while its rank is within
/// this much of the kept fraction. Must match kRankFade in Grass.slang.
inline constexpr f32 kGrassRankFade = 0.15f;
/// Edge of the dispatched part of the placement grid at most; the reach of very dense grass ends there.
inline constexpr u32 kMaxGrassGridEdge = 2048;

/// The fraction of tufts kept at @p distance: 1 up to @p fullDistance, then falling with its inverse, so that
/// the tufts on a pixel stay the same in number while each covers less of it. Must match grassKeep() in
/// Grass.slang.
[[nodiscard]] f32 grassKeep(f32 distance, f32 fullDistance) noexcept;

/// How far grass of @p density per square metre reaches when asked for @p distance (kMaxGrassGridEdge).
[[nodiscard]] f32 grassReach(f32 density, f32 distance) noexcept;

/// An upper bound of the tufts a view draws whichever way it turns: on open ground, or on a ground of @p area
/// square metres whose nearest point is @p nearest metres away. The view sees @p behind metres of ground on
/// the other side of the camera at most (grassBehind()). It scales with the kept fraction: at a tenth of the
/// density a tenth of it is drawn at most.
[[nodiscard]] f32 grassInView(f32 density, f32 fullDistance, f32 reach, f32 area, f32 nearest,
                              f32 behind) noexcept;

/// How far behind the camera a view can see the ground when it is @p height metres above it: a camera that
/// looks ahead sees nothing there, one that looks down sees all around its foot. Infinite for orthographic
/// views.
[[nodiscard]] f32 grassBehind(const Mat4& projection, f32 height) noexcept;

/// The fraction of all grass that is drawn when @p expected tufts (grassInView()) share @p room. Which cells
/// keep their tuft is chance, so a little room is left for more than expected.
[[nodiscard]] f32 grassRoomFactor(f32 expected, u32 room) noexcept;

/// Corners of what a view sees up to a distance, from above: a rectangle in X and Z.
struct GrassArea
{
    Vec2 min{0.0f};
    Vec2 max{0.0f};

    [[nodiscard]] bool empty() const noexcept { return !(max.x > min.x && max.y > min.y); }
    [[nodiscard]] GrassArea intersection(const GrassArea& other) const noexcept;
    /// Distance of @p point to the rectangle (0 inside).
    [[nodiscard]] f32 distance(Vec2 point) const noexcept;
    [[nodiscard]] f32 area() const noexcept { return empty() ? 0.0f : (max.x - min.x) * (max.y - min.y); }
};

/// The ground a perspective or orthographic view sees within @p reach of @p position; @p margin is added on
/// every side for tufts whose root is outside the view.
[[nodiscard]] GrassArea grassViewArea(const Mat4& view, const Mat4& projection, Vec3 position, f32 reach,
                                      f32 margin) noexcept;

/// Cells of the placement grid: one tuft each, at a place the cell's number alone decides.
struct GrassGrid
{
    IVec2 first{0};
    UVec2 count{0};
};

/// The cells that reach into @p area, for cells of @p cellSize metres.
[[nodiscard]] GrassGrid grassGrid(const GrassArea& area, f32 cellSize) noexcept;

} // namespace illusion
