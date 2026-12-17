#pragma once

/// @file
/// Packing of a terrain's painted layers into texture arrays (docs/adr/0074-terrain.md): the textures and
/// factors of each layer's standard material become one layer of three arrays at one size, base colour,
/// normal, and occlusion-roughness-metallic with the layer's height in alpha, ready for
/// RenderResources::createTextureArray(). CPU only; the renderer runs it as a background Job.
///
/// @code
/// const illusion::TerrainLayerSource grass{.baseColor = &grassImage, .normal = &grassNormals};
/// const illusion::TerrainLayerArrays arrays = illusion::packTerrainLayers(std::span(&grass, 1));
/// @endcode

#include <illusion/assets/Image.hpp>
#include <illusion/assets/TextureCompression.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>

#include <span>
#include <vector>

namespace illusion
{

class JobSystem;

/// Largest side of the arrays packTerrainLayers() makes by default.
inline constexpr u32 kTerrainLayerMaxSize = 2048;

/// The images and factors of one painted layer, as its material gives them. Images may be RGBA8, RGBA8Srgb,
/// RGBA32F or block-compressed; only their first level is read. A missing image reads as white (as a flat
/// normal for the normal map).
struct TerrainLayerSource
{
    const Image* baseColor = nullptr;         ///< Base colour (sRGB); its luminance is the layer's height.
    const Image* normal = nullptr;            ///< Tangent-space normal map: X in red, Y in green.
    const Image* metallicRoughness = nullptr; ///< Roughness in green, metalness in blue.
    const Image* occlusion = nullptr;         ///< Occlusion in red.
    Vec4 baseColorFactor{1.0f};               ///< Multiplies the base colour (linear).
    f32 metallicFactor = 1.0f;                ///< Multiplies the metalness.
    f32 roughnessFactor = 1.0f;               ///< Multiplies the roughness.
    f32 occlusionStrength = 1.0f;             ///< 0 removes the occlusion, 1 keeps it.
};

/// The three texture arrays of a terrain's layers: one image per layer each, all of one size with full mip
/// chains.
struct TerrainLayerArrays
{
    std::vector<Image> baseColor; ///< Base colour times its factor: BC7 sRGB (RGBA8Srgb uncompressed).
    std::vector<Image> normal;    ///< Normal map: BC5 (RGBA8 uncompressed).
    /// Occlusion, roughness and metallic with their factors in red, green and blue, the height (base colour
    /// luminance, 0.5 without a base colour image) in alpha: BC7 (RGBA8 uncompressed).
    std::vector<Image> orm;
    u32 size = 0; ///< Width and height of every level 0.
};

/// The size packTerrainLayers() gives the arrays of @p layers: the largest side of any of their images
/// rounded up to a power of two, between 4 and @p maxSize (a power of two, at least 4).
[[nodiscard]] u32 terrainLayerArraySize(std::span<const TerrainLayerSource> layers,
                                        u32 maxSize = kTerrainLayerMaxSize) noexcept;

/// Packs @p layers (at most kMaxTerrainLayers are used) into texture arrays of terrainLayerArraySize(): every
/// image resampled to that size, factors applied, mips generated and, with @p compress, block-compressed
/// (rows of blocks in parallel with @p jobs; the same bytes with any worker count). Empty arrays for no
/// layers.
[[nodiscard]] TerrainLayerArrays packTerrainLayers(std::span<const TerrainLayerSource> layers,
                                                   u32 maxSize = kTerrainLayerMaxSize, bool compress = true,
                                                   JobSystem* jobs = nullptr);

} // namespace illusion
