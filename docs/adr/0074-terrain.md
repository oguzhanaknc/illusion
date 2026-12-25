# 0074. Terrain: heightmap tiles drawn by CDLOD through terrain material shaders, Jolt height fields, painted layers, vegetation, GPU grass and impostors

- Status: Proposed
- Date: 2026-12-05
- Amends: [0063](0063-material-shaders.md)

## Context

Every level so far is built from meshes: the tech demo's island and the shooter's outpost (ADR 0069) stand on
modelled ground pieces with triangle-mesh colliders. Open levels need ground that is large (a 2 x 2 km
world, more with streaming), cheap to draw at every distance, sculpted and painted in the editor by people and
by agents, walked on by characters, covered with grass and trees, and queried by game code ("what is the height
and the material under this point?"). Meshes do none of that well: a 4 km² ground mesh at 1 m spacing is 8
million triangles with no level of detail across it, its collider is a triangle soup, and painting it means a
round trip through a modelling tool.

What exists and shapes the design:

- **A GPU-driven forward renderer** (ADR 0013, 0072): instances become `DrawItem`s in the culling Jobs, opaque
  batches (mesh, submesh, material, level) are occlusion-culled on the GPU (two-phase Hi-Z, `GpuCulling`) and
  drawn with multi-draw indirect; the same items go to the cascaded shadow maps, the depth prepass, motion
  vectors, Entity ids, decals (ADR 0066), probes (ADR 0073) and the debug views.
- **Material shaders** (ADR 0063): a `.shader` file implements `surface()` (and optionally `worldOffset()`)
  against the surface API and is compiled once per pass and alpha mode against `illusion/MaterialPass.slang`;
  an attribute on `Parameters` already selects another pass family (`[Decal(...)]` compiles against
  `illusion/DecalPass.slang`). Materials are `.material` files; the bindless path indexes their parameters and
  textures per instance.
- **Assets** are referenced by `AssetRef` from saved Components (ADR 0035), loaded by the `AssetStreamer` with a
  named decoder (`loadFile<T>()`), cooked by the asset cooker and `illusion_pack`, and resolved into runtime
  Components by the `RenderAssetResolver` and the `PhysicsAssetResolver`. Baked binary data already works this
  way (`.navmesh`, ADR 0062; `.probes`, ADR 0073).
- **Jolt** has a height field shape (`HeightFieldShapeSettings`: a square of `sampleCount²` samples, compressed
  per block, with a "no collision" value for holes).
- **Wind** (ADR 0048) moves foliage in `worldOffset()`; levels of detail with dithered cross-fades (ADR 0052)
  exist for meshes.

### Options for the level of detail

1. **Geometry clipmaps** (Losasso and Hoppe 2004): nested rings around the camera, updated toroidally.
   Excellent for one huge heightmap, awkward with tiles that stream in and out, with holes, and with shadow
   cascades that need the same geometry behind the camera.
2. **Hardware tessellation.** Not portable to every target we ship (MoltenVK limits, poor performance on some
   drivers), and the brief asks for tessellation-free LOD.
3. **CDLOD** (Strugar 2009): a quadtree per tile; every selected node is the same grid patch, scaled; vertices
   morph continuously towards the next coarser level by their distance to the camera, so there are no cracks
   and no popping, and no stitching meshes. Selection is a short recursive walk over a min/max height tree.
4. **Per-tile meshes with mesh LODs** (the existing ADR 0052 path). Cracks between tiles at different levels
   need skirts or stitching, and cross-fades double the drawn geometry.

CDLOD (option 3). Its nodes are plain instances of one patch mesh, which is exactly what the culling, batching,
shadows and every pass already handle.

### Options for drawing the nodes

1. **A dedicated terrain renderer** with its own pipelines in every pass. Every pass the scene renderer has or
   gains (decals, probes, debug views, wireframe, Entity ids, contact shadows) would need a terrain copy.
2. **Terrain nodes as instances of material shaders.** The nodes become `DrawItem`s of a shared patch mesh with
   a terrain material; a `[Terrain]` attribute on a shader's `Parameters` (like `[Decal]`) compiles its pass
   variants with a terrain vertex stage that places the vertex on the heightmap and morphs it. Everything else
   in the frame treats terrain like any opaque surface.

Option 2. It extends ADR 0063 with one more pass family instead of adding a renderer.

## Decision

### Data model (saved Components, GPU-free, `engine/terrain`)

A new library `illusion::terrain` (core and assets only; no GPU or physics code) holds the Components, the
CDLOD selection, height sampling and later the brushes and `TerrainService`.

- `Terrain` (`illusion.Terrain`, on an Entity with a Transform): the settings shared by its tiles.
  `tileSize` (metres along X and Z of every tile, default 256), `resolution` (height samples along a tile's
  edge, `2^k + 1` for k in 5 to 12, default 257; neighbouring tiles share their edge samples), `material` (an
  `AssetRef` to a `.material` file whose shader is a `[Terrain]` shader; empty draws with
  `builtin:/shader/terrain` and its defaults), `lodDistance` (metres covered by the finest level, default 160;
  each coarser level covers twice the distance of the previous one; raised to at least
  `3 * finest node size / (1 - morphRatio)`, below which a node's parent could reach into the next level's
  morph zone and open cracks), `morphRatio` (the part of each level's range over which its vertices morph to the next level,
  0.05 to 0.5, default 0.35), `castShadows`, `layers` (render layer bits, as `MeshRenderer::layers`) and
  `decalLayers`. Later packages add `surfaceLayers` (TERRAIN-2), `streamingDistance` (TERRAIN-4),
  `vegetation` (TERRAIN-5) and `grass` (TERRAIN-6).
- `TerrainTile` (`illusion.TerrainTile`, on a child Entity of the Terrain): `data`, an `AssetRef` to its
  `.terrain` file. The tile's world-space Transform position is its corner with the smallest X and Z (its
  rotation and scale are ignored; the editor keeps them identity and places tiles on the `tileSize` grid).
  A tile Entity is also the Entity of its physics body (below), its picking id and, with the hierarchy,
  what the editor selects.
- Runtime (`reflectRuntime`): `RenderTerrainTile` (render: the tile's loaded data, its height texture and its
  tile material) written by the `RenderAssetResolver`.

### The `.terrain` file (`AssetKind::Terrain`, decoder `illusion.terrain`)

- Binary, little-endian, in `engine/assets` (`TerrainData.hpp`: `TerrainTileData`, `encodeTerrainData()`,
  `decodeTerrainData()` returning `Expected<TerrainTileData, TerrainDataError>`, never asserting on malformed
  bytes). Header: magic `ILTERRAN`, format version, resolution, minimum and maximum height in metres. Then
  chunks (four-character code, byte size, payload, padded to four bytes): `HGHT` (required: `resolution²`
  unsigned 16-bit heights, row-major from the tile's corner, Z rows of X samples, mapped linearly onto the
  minimum and maximum height); TERRAIN-2 adds `SPLT` (layer weights), TERRAIN-3 `HOLE` (one bit per quad),
  TERRAIN-5 `VEGT` (vegetation instances), TERRAIN-6 `GRAS` (grass density). Unknown chunks are skipped, a
  chunk listed twice or one that runs past the end is an error. The tiles of one terrain are written over one
  height range (`makeTerrainTileData()` with a range; the editor's brushes keep the terrain's range), so the
  samples two tiles share are bit-identical and their border is watertight without skirts.
- Decoding also builds what every user needs once: the min/max height of every CDLOD node (a quadtree of
  `u16` pairs from the finest node of 32 quads up to the whole tile). Normals depend on the sample spacing,
  which is the terrain's (`tileSize`), so the resolver builds them with the height texture.
- The editor writes `assets/terrain/<scene>/<TileGuid>.terrain` (TERRAIN-7); the cooker and `illusion_pack`
  copy the bytes (16-bit heights do not compress well with the BC formats and are small: 130 KB per 257-sample
  tile).

### Level of detail: CDLOD (`TerrainLod.hpp`)

- Every node of a tile's quadtree is drawn with the same patch of 32 x 32 quads (`RenderResources` creates it
  once, 1,089 vertices in the engine's vertex format, X and Z in [0, 1]). The finest node therefore spans 32
  height samples: a tile of `resolution` `2^k + 1` has `k - 4` levels, the coarsest being the whole tile.
- Selection (`selectTerrainNodes()`, pure, deterministic and allocation-free into a caller's buffer): per
  tile, from its root, a node is dropped when its box (the node's area times its min/max height) is outside
  the camera frustum and every shadow view that draws terrain; a node at level `L > 0` nearer to the camera
  than range `L - 1` is split into its four children, otherwise it is drawn at level `L`. Distances are
  measured horizontally to the node's rectangle and combined with the camera's height above (or below) the
  height range of all tiles (`terrainLodDistance()`), not to the 3D point: the shared edge samples of two
  tiles differ by their 16-bit quantisation, and a distance that depended on them would morph the two sides of
  a tile border differently and open cracks. Ranges are `lodDistance * 2^L`, the same for every tile of a terrain, so neighbouring nodes differ by at
  most one level and tile borders need nothing special. Each selected node carries its camera and shadow
  view bits (as a `DrawItem`'s passes) and its morph range: the vertex morphs from its own grid to the next
  coarser one between `range(L) - morphRatio * (range(L) - range(L - 1))` and `range(L)`, by the same distance
  from the camera of the view (shadow passes morph with the camera's position, so the shadows match the
  geometry the camera sees).
- The scene renderer runs the selection in its culling step for each view and appends one `DrawItem` per node:
  the patch mesh, the tile's material, a world matrix placing and scaling the patch (previous matrix equal:
  terrain does not move), the Entity of the tile, and the node's data in the instance's normal matrix, which a
  terrain vertex stage does not need for normals (tile corner and size, height minimum and range, resolution,
  morph range, level). From there on, nodes are ordinary opaque instances: batched (one batch per tile), culled
  against the Hi-Z pyramid on the GPU, drawn into the shadow cascades, the prepass, motion vectors and Entity
  ids. `RenderStats::terrainNodes` counts the drawn nodes.

### Terrain material shaders (amends ADR 0063)

- A `.shader` whose `Parameters` carries `[Terrain]` is a terrain shader: it must declare a texture
  `[Texture("black", "linear")] Texture2DSlot heights;` (the engine sets it per tile), must be opaque (TERRAIN-3
  adds the masked variant for holes) and cannot have `worldOffset()`. The shader compiler includes
  `illusion/Terrain.slang` (terrain helpers) and compiles the forward, forward bindless, depth prepass, shadow
  caster, motion vector and Entity id variants with `ILLUSION_TERRAIN`; `ShaderAsset::terrain` records it (the
  cooked shader format version goes up).
- In those variants `MaterialPass.slang`'s vertex stage morphs the patch vertex (the grid position of an odd
  vertex moves towards its even neighbours by the morph factor), finds its place in the tile, reads the
  height texture with four loads and bilinear weights, and writes the world position, the vertex normal from
  the texture, a tangent along +X and the tile UV (`SurfaceInput::uv`, 0 to 1 over the tile; world position
  for tiling). `surface()` is written like any material's.
- The height texture of a tile is RGBA8, made from the decoded data: red and green the 16-bit height (high and
  low byte), blue and alpha the vertex normal's X and Z (Y rebuilt), one mip; the vertex stage decodes it
  with loads, never filtering the split height.
- Each tile gets a material of its own, made by the `RenderAssetResolver` from the terrain's material (the
  same shader and parameters) with its height texture, so tiles are batched per material and the bindless path
  indexes their textures as any material's. A change of the terrain's material updates every tile material.
- `builtin:/shader/terrain` (`Terrain.shader`) is the default: TERRAIN-1 shades with a flat and a slope colour
  blended by the normal's steepness and a world-space detail texture; TERRAIN-2 replaces its body with painted
  layers.

### Painted layers (TERRAIN-2)

- `Terrain::surfaceLayers`: up to eight `TerrainLayer`s, each a `.material` of the standard shader (base
  colour, normal and occlusion-roughness-metallic textures and their factors) with `tiling` (metres per texture
  repeat), `triplanarSlope` (steepness above which it is sampled triplanar) and a physics `surface` type
  (ADR 0068). The `SPLT` chunk holds two RGBA8 weight maps per tile (eight weights per texel, at the height
  resolution), normalised on write.
- ADR 0063 gains texture array parameters: `[TextureArray("...")] Texture2DArraySlot`, bound at `t8..t11` of
  space 1 on bound passes and from a second descriptor array (`Texture2DArray g_textureArrays[]`) on bindless
  ones. The resolver packs the layers' textures into three arrays per terrain (base colour BC7 sRGB, normal
  BC5, ORM BC7, all at the largest layer size up to 2048, resampled on the loader thread); the terrain shader
  blends the four heaviest layers per pixel with height-based blending, triplanar above each layer's slope.
- `TerrainService::materialAt()` and the character's footsteps read the heaviest layer's surface type.

### Holes (TERRAIN-3)

- The `HOLE` chunk's bits mark quads without ground. Tiles with holes draw through the masked variant of their
  terrain shader (the hole mask sampled per pixel at quad resolution, discarded), tiles without them keep the
  opaque pipelines and early depth. The height field collider gets Jolt's no-collision value at hole samples
  (a sample is a hole when every quad around it is).

### Physics: height field colliders

- `ColliderShape::HeightField`: the height field of the Entity's `TerrainTile`, cooked by the
  `PhysicsAssetResolver` from the same `.terrain` file (`PhysicsWorld::createHeightField()`: heights in metres,
  sample spacing `tileSize / (resolution - 1)`, Jolt block size 4, 8 bits per sample) and shared by every
  collider of that file; static bodies only. The editor gives every tile a static `RigidBody` and this
  collider. A tile whose data changes is rebuilt like a reloaded mesh collider.

### Streaming (TERRAIN-4)

- `Terrain::streamingDistance` (metres, default 0: everything resident): tiles whose rectangle is further from
  every streaming view (the cameras the resolvers are given, as for mip streaming) are not loaded, and are
  released after a cooldown when they leave it; their Entities stay. Loads are ordered by distance through the
  `AssetStreamer`; a tile draws and collides once its data is resident, its neighbours already loaded keep
  their nodes, and coarse levels of far tiles come from a per-terrain 65-sample overview baked into the
  first tile's file. Budget: a tile loads and uploads within 2 ms of frame time, spread over frames.

### Vegetation (TERRAIN-5)

- `Terrain::vegetation`: up to 32 `TerrainVegetationLayer`s (mesh, material, density per 100 m², scale and
  rotation ranges, alignment to the slope, cull distance, shadow casting, a collider radius for trunks).
  Painted instances are stored per tile in the `VEGT` chunk (position relative to the tile, scale, yaw, layer)
  and drawn as `DrawItem`s without Entities, batched and GPU-culled like meshes with their mesh LODs and
  cross-fades (ADR 0052); trunks get static capsule bodies through the physics resolver.
- Impostors: a layer may name an impostor, an octahedral atlas (8 x 8 views of base colour with opacity and of
  normal with depth, 2048² BC7) baked in the editor and the cooker from the mesh; beyond the layer's
  `impostorDistance` an instance draws as one camera-facing quad that blends the three nearest views and
  writes depth, cross-faded with the mesh.

### GPU grass (TERRAIN-6)

Superseded by [ADR 0076](0076-gpu-grass.md): grass is scattered over any ground mesh as instances of ordinary Meshes;
TERRAIN-6 feeds the terrain into it. The original plan:

- `Terrain::grass`: up to four grass types (blade colour ramp, height and width ranges, density per m²,
  stiffness), placed from the `GRAS` chunk's density map (one byte per type at quarter height resolution).
  A compute pass fills a per-view buffer of blades for the cells (8 x 8 m) around the camera within
  `grassDistance` (default 80 m): positions jittered by a hash of the cell (stable across frames), heights and
  normals from the height texture, culled by the frustum and the Hi-Z, density thinned with distance (blades
  fade out by height before they are dropped, no popping); blades are drawn with indirect draws as
  three-segment strips in the `TwoSidedFoliage` model, bent by the scene's wind and pushed down by up to 16
  interaction spheres (`TerrainGrassInteraction` runtime Component on characters). Grass casts no shadow map
  but receives shadows, probes and fog.

### Lighting

- Terrain and vegetation are opaque surfaces of the forward pass: lit by the clustered lights, the sun's
  cascades (CSM with PCSS), irradiance volumes and reflection probes (ADR 0073), contact shadows and GTAO, and
  they receive decals. Nothing is baked into the terrain.

### Editor and scripting (TERRAIN-7, TERRAIN-8)

- Brushes as pure functions over editable tile data (`TerrainBrush.hpp`): raise/lower, smooth, flatten,
  noise, set height, paint layer, paint holes, paint vegetation density, paint grass density; radius, strength
  and falloff; strokes across tile borders write the shared edge samples of both tiles.
- Commands `terrain.create` (a terrain of N x M tiles, flat or from a 16-bit PNG/RAW heightmap),
  `terrain.addTile`, `terrain.removeTile`, `terrain.sculpt`, `terrain.paint`, `terrain.holes`,
  `terrain.vegetation`, `terrain.grass` (each a stroke: a brush, its settings and a list of world points;
  undoable by tile snapshots), `terrain.save` (writes the changed `.terrain` files), `terrain.info`; a
  **Terrain** panel with the brushes, layers, vegetation and grass types, and a brush circle on the ground in
  the Scene view.
- `TerrainService` (`USES terrain`): `heightAt(x, z)`, `normalAt(x, z)`, `materialAt(x, z)` (the heaviest
  layer, its weight and surface type), `raycast()`; answered from the decoded tile data on the CPU, without
  the GPU or physics.

### Budgets

- On an RTX 4070 SUPER at 1080p, a 2 x 2 km terrain (8 x 8 tiles of 256 m at 257 samples, four layers,
  vegetation and grass): terrain and grass together at most 2 ms of GPU time; node selection at most 0.1 ms of
  CPU time per view; the shooter keeps at least 120 fps with terrain in its outpost.
- Benchmarks: `terrain/select-64-tiles` (CPU selection of an 8 x 8 tile world with four shadow cascades),
  `assets/terrain-decode` and later `render/terrain-1080p` and `render/grass-1080p`, budgets 5 to 10 times the
  measurement.

### Work packages

TERRAIN-1 to TERRAIN-9 as written in ROADMAP.md, one PR each.

## Consequences

- Terrain reuses the frame: every pass, debug view, decal and probe applies to it with no terrain code in the
  passes, and new passes get terrain for free. The price is the terrain vertex stage in `MaterialPass.slang`
  and one more shader family to compile.
- Node data rides in the instance's normal matrix; a change of `InstanceData` must keep room for it.
- One tile material per tile: tiles do not share batches. With 64 tiles that is 64 batches, well within what
  multi-draw handles; a world of thousands of resident tiles would need a texture array of heights instead.
- All tiles of a terrain share one resolution and tile size; levels of detail end at the tile (a far tile is
  at least one patch). Far beyond the streaming distance only the overview remains.
- The format is chunked so that later packages add data without breaking files written by earlier ones.
- Revisit when mesh shaders or ray tracing (M10) arrive: the CDLOD selection could move to the GPU, and
  terrain would then need a BLAS per resident node level.
