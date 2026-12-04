#pragma once

// Clustered light lists of the SceneRenderer
// (docs/adr/0072-clustered-lights-reflections-and-sky-lighting.md): the view frustum is cut into
// kClusterTilesX x kClusterTilesY screen tiles and kClusterSlices depth slices, spaced exponentially between
// kClusterNear and kClusterFar along the camera's forward axis (the last slice reaches to infinity). Every
// frame the CPU lists, for each cluster, the local lights whose bounding sphere may reach it; the shaders
// find their cluster from the pixel and its view depth and loop over its list only. Layouts and constants
// must match illusion/LightClusters.slang.

#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>

#include <memory>
#include <span>

namespace illusion
{

inline constexpr u32 kClusterTilesX = 32;
inline constexpr u32 kClusterTilesY = 18;
inline constexpr u32 kClusterSlices = 32;
inline constexpr u32 kClusterCount = kClusterTilesX * kClusterTilesY * kClusterSlices;
inline constexpr f32 kClusterNear = 0.25f; // metres; nearer pixels use slice 0
inline constexpr f32 kClusterFar = 400.0f; // metres; farther pixels use the last slice
// Light indices of all clusters together; clusters beyond it keep a shortened list.
inline constexpr u32 kMaxClusterLightIndices = 1u << 18;
// A cluster's entry: the offset of its list in the low 20 bits, its length in the high 12.
inline constexpr u32 kClusterOffsetBits = 20;
static_assert(kMaxClusterLightIndices <= (1u << kClusterOffsetBits));

// The slice of a surface at @p viewDepth metres along the camera's forward axis.
[[nodiscard]] u32 clusterSlice(f32 viewDepth) noexcept;
// The view depth where slice @p slice begins (0 for slice 0, kClusterNear for slice 1).
[[nodiscard]] f32 clusterSliceStart(u32 slice) noexcept;
// The index of the cluster of tile (@p x, @p y) and @p slice.
[[nodiscard]] constexpr u32 clusterIndex(u32 x, u32 y, u32 slice) noexcept
{
    return (slice * kClusterTilesY + y) * kClusterTilesX + x;
}

// Builds the cluster lists without allocating after construction. Not thread-safe.
class LightClusterBuilder : NonCopyable
{
public:
    // Room for @p maxLights lights per build.
    explicit LightClusterBuilder(u32 maxLights);

    // Lists the lights with world-space bounding spheres @p lights (index i is light i) for the view
    // @p view (world to view, looking along -z) and @p projection (view to clip, y up). Lights beyond the
    // builder's room are ignored.
    void build(const Mat4& view, const Mat4& projection, std::span<const Sphere> lights) noexcept;

    // The grid: kClusterCount entries (offset, length; see kClusterOffsetBits), then the light indices of
    // every list, which the offsets count from. Its first gridSize() words are valid.
    [[nodiscard]] std::span<const u32> grid() const noexcept { return {m_grid.get(), gridSize()}; }
    [[nodiscard]] usize gridSize() const noexcept { return kClusterCount + m_indexCount; }
    // Light indices written by the last build.
    [[nodiscard]] u32 indexCount() const noexcept { return m_indexCount; }
    // Light indices left out of full lists by the last build.
    [[nodiscard]] u32 droppedIndices() const noexcept { return m_dropped; }
    // The lights of cluster @p cluster in the last build.
    [[nodiscard]] std::span<const u32> lightsOf(u32 cluster) const noexcept;

private:
    struct SliceRect
    {
        u8 x0, y0, x1, y1; // inclusive tile range; x0 > x1 when the light misses the slice
    };
    u32 m_maxLights;
    std::unique_ptr<u32[]> m_grid;
    std::unique_ptr<u32[]> m_counts;      // per cluster, then the write cursor of each list
    std::unique_ptr<SliceRect[]> m_rects; // kClusterSlices per light
    u32 m_indexCount = 0;
    u32 m_dropped = 0;
};

} // namespace illusion
