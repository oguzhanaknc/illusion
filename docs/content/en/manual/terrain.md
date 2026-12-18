# Terrain

A terrain is ground made from heightmaps: hills, valleys and plains of any size, drawn with fewer triangles
far from the camera and walkable through a height field collider (ADR 0074). A terrain is split into square
tiles of the same size; each tile is a `.terrain` file and a child Entity of the terrain.

Headers: `<illusion/terrain/TerrainComponents.hpp>`, `<illusion/terrain/TerrainLod.hpp>`,
`<illusion/terrain/TerrainSampling.hpp>`, `<illusion/assets/TerrainData.hpp>`

## The Terrain Component

`Terrain` is a saved Component, reflected as `illusion.Terrain`. It holds the settings every tile of the
terrain shares. The terrain's own `Transform` is not used for drawing: each tile is placed by its own
`Transform`.

```cpp
const illusion::Entity terrain =
    world.create(illusion::Transform{}, illusion::Terrain{.tileSize = 256.0f, .resolution = 257});
const illusion::Entity tile = world.create(
    illusion::Transform{.position = {-256.0f, 0.0f, -256.0f}},
    illusion::TerrainTile{.data = illusion::AssetRef("game:/terrain/valley_0_0.terrain")});
(void)illusion::setParent(world, tile, terrain);
```

| Field | Default | Meaning |
| --- | --- | --- |
| `tileSize` | 256 | Edge of every tile along X and Z, in metres. |
| `resolution` | 257 | Height samples along a tile's edge: 33, 65, 129, 257, 513, 1025, 2049 or 4097. Every tile file must have it. |
| `material` | none | A `.material` file of a `[Terrain]` shader; empty draws with `builtin:/shader/terrain`. |
| `lodDistance` | 160 | Distance in metres covered by the finest level of detail; each next level covers twice as far. |
| `morphRatio` | 0.35 | Part of each level's distance over which its vertices blend into the next level, 0.05 to 0.5. |
| `castShadows` | true | Drawn into shadow maps. |
| `layers` | 1 | Render layer bits, as `MeshRenderer::layers`. |
| `decalLayers` | all (`0xFF`) | The decal layers it receives decals on; 0 receives none. |
| `surfaceLayers` | none | Painted layers; the first eight are drawn (see [Painted layers](#painted-layers)). |
| `streamingDistance` | 0 | Tiles further than this many metres from the camera are not loaded; 0 keeps every tile loaded (see [Streaming](#streaming)). |

## Tiles

`TerrainTile` is a saved Component, reflected as `illusion.TerrainTile`, on a child Entity of the terrain. Its
`data` names the tile's `.terrain` file. The tile's world `Transform` position is its corner with the
smallest X and Z; the tile spans `tileSize` metres along +X and +Z from there, and its heights are added to
the corner's Y. Rotation and scale are not used.

Neighbouring tiles share their edge samples: the last column of one tile is the first column of the next, so
the ground is continuous across the border. Quantise all tiles of a terrain over one height range
(`makeTerrainTileData(resolution, heights, minHeight, maxHeight)`) so that those samples are bit-identical;
tiles quantised over their own ranges can leave pixel-wide gaps along their borders. A tile whose file has another resolution than its `Terrain`, or
that fails to load, is not drawn and has no collision; the renderer and the physics log a warning.

## Terrain files

A `.terrain` file holds the heights of one tile as 16-bit samples, `resolution²` of them, rows along +Z, and
the height of sample value 0 and 65535 in metres. `makeTerrainTileData()` quantises heights in metres,
`encodeTerrainData()` writes a file and `decodeTerrainData()` reads one; a malformed file gives a
`TerrainDataError` (`NotTerrain`, `Version`, `Truncated`, `Checksum`, `Invalid`), never a crash.

```cpp
std::vector<illusion::f32> heights(257 * 257, 0.0f);
// ... fill heights in metres, row by row ...
const illusion::TerrainTileData tile = illusion::makeTerrainTileData(257, heights);
const auto bytes = illusion::encodeTerrainData(tile);
```

A file may also hold the painted layer weights of the tile (the `SPLT` chunk): two RGBA8 maps at the height
resolution, layers 0 to 3 in the first and 4 to 7 in the second, in `TerrainTileData::layerWeights`.
`encodeTerrainData()` normalises the eight weights of each sample to sum to 255
(`normalizeTerrainLayerWeights()`; a sample without weight gets the first layer), and
`terrainLayerWeight(tile, x, z, layer)` reads one. A tile without the chunk shows its first layer everywhere.
Files without it, written before, still read.

`terrainHeightAt()` and `terrainNormalAt()` read the ground at a point of a tile on the CPU, on exactly the
triangles the collider uses: each quad is split along its diagonal from (x, z) to (x + 1, z + 1).

Terrain files are assets of kind `Terrain`. `cookAssets()` checks every `.terrain` file and reports malformed
ones as errors, and the export ships them unchanged.

## Terrain materials

A terrain draws with a material whose shader is marked `[Terrain]`. `builtin:/shader/terrain` is the
standard one: with [painted layers](#painted-layers) it blends them; without, it draws a flat colour and a slope
colour blended by the steepness of the ground, times a detail texture repeated over the ground.

| Parameter | Default | Meaning |
| --- | --- | --- |
| `flatColor` | 0.30, 0.38, 0.17 | Colour of level ground. |
| `slopeColor` | 0.40, 0.36, 0.31 | Colour of steep ground. |
| `slopeStart` | 0.12 | Steepness (0 level, 1 vertical) where the slope colour starts. |
| `slopeEnd` | 0.30 | Steepness where only the slope colour remains. |
| `roughness` | 0.9 | Roughness of the ground. |
| `detailSize` | 4 | Metres one repeat of the detail texture covers. |
| `detailTexture` | white | A colour texture projected from above and multiplied with the colour. |
| `heightBlend` | 0.2 | With painted layers: how far below the highest layer (0 to 1 of height) another still blends in. |

```json
{
  "format": "illusion.material",
  "version": 2,
  "shader": "builtin:/shader/terrain",
  "material": {"name": "Meadow"},
  "parameters": {"flatColor": [0.25, 0.42, 0.15], "slopeColor": [0.45, 0.4, 0.33], "slopeEnd": 0.35}
}
```

To write your own, mark the `Parameters` struct of a `.shader` with `[Terrain]`. The struct must declare the
linear texture fields `heights` (`[Texture("black", "linear")]`) and `holes` (`[Texture("white", "linear")]`):
the renderer fills them with the tile's height texture and its [hole](#holes) mask. In the surface
function, `terrainSlope(input)` gives the steepness and `terrainPlanar(input, texture, size)` samples a texture
projected from above; `input.uv` runs from 0 to 1 over the tile. A terrain shader cannot move its vertices
(`worldOffset()`), and it has no blended variant; its masked variant cuts the holes.

A material of a `[Terrain]` shader draws only terrain: on a `MeshRenderer` it draws nothing. A `Terrain`
whose material is not of a `[Terrain]` shader draws with `builtin:/shader/terrain` and logs a warning.

## Painted layers

`Terrain::surfaceLayers` lists the `TerrainLayer`s, of which the first eight are drawn (reflected as `illusion.TerrainLayer`). Each is a
`.material` file of the standard shader whose base colour, normal, occlusion and metallic-roughness textures
and factors are the look of the layer; the tiles' weights say where it shows.

| Field | Default | Meaning |
| --- | --- | --- |
| `material` | none | A `.material` file of the standard shader; empty paints white. |
| `tiling` | 4 | Metres covered by one repeat of the layer's textures. |
| `triplanarSlope` | 45 degrees | Steepness above which the layer is projected from the sides too; 90 degrees never. |
| `surface` | empty | Surface type (footsteps, impacts) where the layer is the heaviest; empty takes the material's. |

```cpp
illusion::Terrain& settings = world.get<illusion::Terrain>(terrain);
settings.surfaceLayers.push_back({.material = illusion::AssetRef("game:/terrain/grass.material"),
                                  .tiling = 3.0f,
                                  .triplanarSlope = 0.79f,
                                  .surface = "grass"});
settings.surfaceLayers.push_back({.material = illusion::AssetRef("game:/terrain/rock.material"),
                                  .tiling = 8.0f,
                                  .triplanarSlope = 0.6f,
                                  .surface = "rock"});
```

The renderer packs the layers' textures into three texture arrays per set of layer materials, one layer per
`TerrainLayer`: base colour times its factor (BC7 sRGB), normal map (BC5), and occlusion, roughness and metallic
with their factors plus the layer's height (BC7). All are resampled to the largest texture of any layer, rounded
up to a power of two and at most 2048, on a background Job; the tiles draw once the arrays are ready. The height
is the luminance of the layer's base colour texture: brighter texels stand higher.

For each pixel `builtin:/shader/terrain` takes the four heaviest layers and blends them by height: where two
weights are close, the higher layer shows through, so stones poke out of the sand instead of fading into it
(`heightBlend`, 0.2, is how far below the highest a layer still blends in). On ground steeper than a layer's
`triplanarSlope` that layer is projected along all three axes instead of only from above, so cliffs keep the
texture's proportions instead of stretching it down the slope; the two projections blend over a narrow band.

Other `[Terrain]` shaders get the layers too by declaring the fields the engine fills: `float resolution;`,
`int layerCount;`, `float4 layer0` to `layer7` (tiling, cosine of the triplanar slope, normal scale), the
textures `layerWeights0` and `layerWeights1` (`[Texture("black", "linear")]`) and the texture arrays
`layerBaseColor`, `layerNormal` and `layerOrm` (`[TextureArray("color")]`, `"normal"`, `"linear"`). The helpers
`terrainSampleUv()`, `terrainProjectionWeights()`, `terrainLayer()`, `terrainHeightBlend()` and
`terrainTangentNormal()` of `illusion/Terrain.slang` do what the built-in shader does.

## Holes

A tile can leave out ground quad by quad, for cave mouths, wells and tunnels. The `HOLE` chunk of its file holds
one bit per quad (`TerrainTileData::holes`, rows along +Z); `setTerrainHole(tile, x, z, true)` cuts quad
(x, z), between samples x and x + 1, z and z + 1, and `terrainQuadIsHole()` reads it back. A tile without holes
writes no chunk, and files written before still read.

```cpp
illusion::TerrainTileData tile = illusion::makeTerrainTileData(257, heights, -20.0f, 80.0f);
for (illusion::u32 z = 100; z < 110; ++z)
{
    for (illusion::u32 x = 40; x < 48; ++x)
    {
        illusion::setTerrainHole(tile, x, z, true); // a cave mouth of 8 x 10 quads
    }
}
const auto bytes = illusion::encodeTerrainData(tile);
```

A tile with holes draws through the masked variant of its terrain shader: every pass (camera, shadow maps, depth
prepass, motion vectors, Entity ids) discards the pixels over a hole quad, whatever opacity `surface()`
returns. Tiles without holes keep the opaque pipelines and their early depth test, so holes cost nothing where
there are none. `RenderStats::terrainMaskedNodes` counts the nodes drawn masked.

The tile's collider has no collision at a sample when every quad of the tile around it is a hole
(`terrainSampleIsHole()`), and leaves out the triangles that touch such a sample. Characters and bodies fall
through a hole wider than they are and stand on the ground at its edge. The collider keeps a triangle in two
corner quads of a hole, and a hole of a single quad is drawn but still collides. Holes at a tile border work
the same way: each tile counts only its own quads.

## Levels of detail

The renderer draws a terrain with continuous distance-dependent levels of detail (CDLOD). Every tile is a
quadtree of nodes; each node is one patch of 32 x 32 quads. A finest node spans 32 samples, and each level
above doubles the node size and halves the detail. Near the camera the tree is split down to the finest
level; far away a whole tile can be a single node.

Level `L` is used up to `lodDistance * 2^L` metres from the camera, measured horizontally and combined with
the camera's height above the highest point of the terrain (`terrainLodDistance()`). Over the last `morphRatio` part of that
distance the vertices of a node slide onto the grid of the next level, so levels change without popping and
neighbouring nodes of different levels meet without cracks. The finest distance is raised to at least
`3 * finest node size / (1 - morphRatio)` so that this always holds.

Nodes are culled against the camera and every shadow view, and drawn as instances of one shared patch, a
batch per tile. `RenderStats::terrainNodes` counts the nodes drawn in a frame. `selectTerrainNodes()` makes
the same selection on the CPU, for tools and tests.

## Collision

A tile collides when its Entity also has a static `RigidBody` and a `Collider` with the shape `HeightField`.
The `PhysicsAssetResolver` loads the tile's file and builds the height field; until then the body is not
created. Characters, ray casts and bodies use the same triangles as the CPU sampling.

```cpp
world.create(illusion::Transform{.position = {-256.0f, 0.0f, -256.0f}},
             illusion::TerrainTile{.data = illusion::AssetRef("game:/terrain/valley_0_0.terrain")},
             illusion::RigidBody{.motionType = illusion::MotionType::Static},
             illusion::Collider{.shape = illusion::ColliderShape::HeightField});
```

`PhysicsWorld::createHeightField()` builds a height field from code, for a `Collider` whose `geometry` is set
directly. Height fields are for static and kinematic bodies only. Navigation does not bake height fields yet.

## Streaming

A terrain larger than what should stay in memory sets `streamingDistance`. Each frame `TerrainStreaming`
measures, for every tile, the horizontal distance from the camera to the tile's rectangle and writes the
runtime Component `TerrainTileStreaming` on it: a tile within the distance is resident; a tile that leaves it
stays resident for a cooldown (5 seconds by default) so that a camera moving back and forth does not load it
again, and is then released. A tile that was never within the distance is never loaded. The tile Entities
stay in the World; only their data comes and goes.

```cpp
illusion::TerrainStreaming streaming; // cooldown kTerrainStreamingCooldown
const illusion::Vec3 views[] = {cameraPosition};
streaming.update(world, views, clockSeconds); // before the asset resolvers
```

`GameSession` does this for you from the main camera on the real-time clock, so a game only sets
`streamingDistance`. The `RenderAssetResolver` and the `PhysicsAssetResolver` read the result:

- Resident tiles load nearest first (`TerrainTileStreaming::order`), at most `kTerrainLoadsInFlight` files at
  a time, and the renderer makes the textures of one tile per frame, so loading never takes a large part of
  a frame.
- A tile draws and collides only once its data is there. A tile that is released frees its height texture,
  its material and its height field; it is no longer drawn and no longer collides.
- Where a tile is not resident, the terrain draws its **overview** instead: 65 x 65 heights of the whole
  terrain, baked into the file of its first tile (the first `TerrainTile` child) as the `OVRV` chunk. Each
  missing tile is one coarse patch of the overview, so the horizon never shows holes. Bake it with
  `makeTerrainOverview()` from the tiles and their grid positions, and store it in the first tile's
  `TerrainTileData::overview` before writing the file. It covers up to 64 x 64 tiles; a terrain without an
  overview draws nothing where its tiles are not loaded.

```cpp
std::vector<illusion::TerrainOverviewSource> sources;
for (const Tile& tile : tiles) // the first entry is the first tile, which holds the overview
{
    sources.push_back({.x = tile.column, .z = tile.row, .data = &tile.data});
}
tiles[0].data.overview = illusion::makeTerrainOverview(sources);
```

`RenderStats::terrainOverviewNodes` counts the overview patches drawn in a frame. Edit mode in the editor
does not stream: every tile stays loaded there.

## Not yet

Vegetation, grass, sculpting and painting brushes and the editor tools follow in later steps of the roadmap
(TERRAIN-5 to TERRAIN-9). Until then the heights, layer weights and holes come
from `.terrain` files written by code or tools.

## Performance

The selection is allocation-free and runs once per view on the render thread: the benchmark
`terrain/select-64-tiles` selects the nodes of 64 tiles of 257 samples for a camera and four shadow
cascades. A tile's height texture holds 4 bytes per sample (a 257-sample tile is 264 KB). Decoding a tile and
building its node bounds is measured by `assets/terrain-decode`. Each tile with painted weights adds two RGBA8
textures of 4 bytes per sample each; the layer arrays take one BC7, one BC5 and one BC7 layer per painted layer
(at 2048, about 16 MB per layer with mips). The benchmark `render/terrain-1080p` draws a four-layer terrain of
2 x 2 tiles at 1080p. `render/terrain-streaming` flies over a streamed world of 16 x 16 tiles of 257 samples
and checks that no frame spends more than 2 ms on loading and uploading tiles.
