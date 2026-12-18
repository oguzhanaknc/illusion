#include <illusion/assets/TerrainData.hpp>
#include <illusion/ecs/StructRegistry.hpp>
#include <illusion/terrain/TerrainComponents.hpp>
#include <illusion/terrain/TerrainStreaming.hpp>

namespace illusion
{
namespace
{

constexpr std::string_view kRequiresTransform[] = {"illusion.Transform"};

std::string_view validateResolution(const void* value) noexcept
{
    return isValidTerrainResolution(*static_cast<const u32*>(value)) ? std::string_view()
                                                                     : "must be 2^k + 1 for k in 5 to 12";
}

} // namespace

void registerTerrainComponents(ComponentRegistry& registry)
{
    reflectStruct<TerrainLayer>("illusion.TerrainLayer", 1, registry.structs())
        .meta({.displayName = "Terrain layer", .docsAnchor = "manual/terrain.md#painted-layers"})
        .field("material", &TerrainLayer::material,
               {.description = "A material of the standard shader: textures and factors of the layer.",
                .assetKind = AssetKind::Material})
        .field("tiling", &TerrainLayer::tiling,
               {.description = "Metres covered by one repeat of the textures.",
                .unit = Unit::Meters,
                .min = 0.01})
        .field("triplanarSlope", &TerrainLayer::triplanarSlope,
               {.description = "Steepness above which the layer is projected from the sides as well.",
                .unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .min = 0.0,
                .max = 1.5707964,
                .hint = FieldHint::Angle})
        .field("surface", &TerrainLayer::surface,
               {.description = "Surface type where the layer is the heaviest; empty takes the material's."});
    reflect<Terrain>("illusion.Terrain", 1, registry)
        .meta({.displayName = "Terrain",
               .category = "Terrain",
               .icon = "landscape",
               .description =
                   "Heightmap ground drawn in levels of detail; its tiles are the TerrainTile children.",
               .docsAnchor = "manual/terrain.md#terrain",
               .requiredComponents = kRequiresTransform})
        .field("tileSize", &Terrain::tileSize,
               {.description = "Edge of every tile along X and Z.",
                .unit = Unit::Meters,
                .min = 1.0,
                .max = 8192.0})
        .field(
            "resolution", &Terrain::resolution,
            {.description = "Height samples along a tile's edge: 33, 65, 129, 257, 513, 1025, 2049 or 4097.",
             .min = static_cast<f64>(kMinTerrainResolution),
             .max = static_cast<f64>(kMaxTerrainResolution),
             .validate = validateResolution})
        .field("material", &Terrain::material,
               {.description = "A material of a [Terrain] shader; empty uses the built-in terrain material.",
                .assetKind = AssetKind::Material})
        .field("lodDistance", &Terrain::lodDistance,
               {.displayName = "LOD distance",
                .description = "Distance covered by the finest level of detail; each next level doubles it.",
                .unit = Unit::Meters,
                .min = 1.0})
        .field("morphRatio", &Terrain::morphRatio,
               {.description = "Part of each level's distance over which it blends into the next level.",
                .min = 0.05,
                .max = 0.5,
                .hint = FieldHint::Slider,
                .advanced = true})
        .field("castShadows", &Terrain::castShadows)
        .field("layers", &Terrain::layers, {.advanced = true})
        .field("decalLayers", &Terrain::decalLayers,
               {.description = "Decal layers it receives on (bits 0 to 7); 0 receives no decals.",
                .min = 0.0,
                .max = 255.0,
                .hint = FieldHint::LayerMask,
                .advanced = true})
        .field(
            "surfaceLayers", &Terrain::surfaceLayers,
            {.description =
                 "Painted layers, blended by the weights painted on the tiles; only the first 8 are drawn."})
        .field("streamingDistance", &Terrain::streamingDistance,
               {.description =
                    "Tiles further than this from the camera are not loaded; 0 keeps every tile loaded.",
                .unit = Unit::Meters,
                .min = 0.0});

    reflect<TerrainTile>("illusion.TerrainTile", 1, registry)
        .meta({.displayName = "Terrain tile",
               .category = "Terrain",
               .icon = "grid_on",
               .description = "One heightmap tile of the Terrain of its parent; its position is its corner.",
               .docsAnchor = "manual/terrain.md#tiles",
               .requiredComponents = kRequiresTransform})
        .field("data", &TerrainTile::data,
               {.description = "The tile's .terrain heightmap.", .assetKind = AssetKind::Terrain});
    reflectRuntime<TerrainTileStreaming>("illusion.TerrainTileStreaming",
                                         {.displayName = "Terrain tile streaming"}, registry)
        .field("distance", &TerrainTileStreaming::distance, {.unit = Unit::Meters})
        .field("order", &TerrainTileStreaming::order)
        .field("inRange", &TerrainTileStreaming::inRange)
        .field("resident", &TerrainTileStreaming::resident);
}

} // namespace illusion
