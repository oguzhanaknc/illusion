# 0076. Grass scattered by the GPU over any ground mesh

- Status: Accepted
- Date: 2026-12-25

## Context

The game that asked for the shadow work (ADR 0075) stands on a ground Mesh, not on a `Terrain`. Its meadows are merged
models of 35 to 48 MB each: every blade is stored and drawn at full density at any distance, culling and levels of
detail see a whole meadow as one object, and more grass means more memory.

ADR 0074 planned GPU grass as a part of `Terrain` (TERRAIN-6): blades built in a vertex shader from a colour ramp,
placed from a density chunk of the tile file, in a pipeline of their own. That grass would not grow on a mesh, and it
could not look like anything but the built-in blade.

Options considered:

- **TERRAIN-6 as planned.** The least data per blade. It needs its own copy of every pass (prepass, motion, Entity IDs,
  forward with all its lighting) and a material model of its own, and it serves terrains only.
- **Scattering on the CPU into instances** (as TERRAIN-5 plans for vegetation). Fits trees. A meadow has a hundred
  thousand tufts around the camera; storing or writing them each frame is the cost we want to lose.
- **Mesh shaders.** Not on every GPU the engine supports, nor in MoltenVK's current feature set.
- **Compute placement of ordinary instances.** A compute pass decides where tufts stand and writes the same
  `InstanceData` records and draw-list entries that the camera's other instances use.

## Decision

Tufts are **instances of an ordinary Mesh with an ordinary material**, placed by a compute pass per view. The saved
Component is `Grass` (`illusion.Grass`): the tuft, its material, the ground, density, reach, size range, slope limit
and an optional vertex colour channel of the ground that thins it. It describes; nothing is stored per tuft.

- **Ground.** The Meshes of one Entity and its descendants, so that a ground cut into cells works like a whole one.
  They are drawn once from straight above into a height map (R32F) and a surface map (RGBA8: normal X and Z, density,
  covered), 0.125 m per texel and at most 2048 texels wide, and again only when a Mesh or its placement changes. The
  placement interpolates between four texels; it leaves a tuft out when one of them is not covered or when they
  differ by more than the slope limit allows, so nothing hangs in the air beside a wall or an edge. Only the uppermost
  surface carries grass.
- **Placement.** The world is a grid of cells with one tuft each. The cell's number and the seed alone give the
  tuft's place, size, turn and rank (PCG hash), so tufts stand still whatever the camera does and no history is
  needed. The CPU cuts the grid to the ground rectangle the view can see; the shader rejects per tuft by frustum
  and by Hi-Z.
- **Thinning.** Up to `fullDistance` every tuft is drawn; beyond, the fraction kept falls with the inverse of the
  distance, so that the number of tufts on a pixel stays bounded. Tufts leave by rank, each shrinking to nothing over
  a band of distances, and those that stay grow wider by the root of what is missing (at most twice): the ground
  stays covered and nothing pops. The last tufts shrink at the end of the reach.
- **Levels of detail.** The tuft's own (`Submesh::lods`), by the same pixel error as every other Mesh, with one
  indirect draw per level. A level starts up to 15 % later than the error allows, spread by the hash, so that no
  line shows; there is no cross-fade, which would need state per tuft.
- **Occlusion.** Placement runs after the first culling phase of the prepass, against the Hi-Z of the current frame's
  depth. It therefore needs no second phase, and a tuft is never missing for a frame.
- **Drawing.** The instances go behind the CPU's in the instance buffer and the draw list, and the material's own
  pipelines draw them: masks, wind, `worldOffset()`, motion vectors, Entity IDs (the `Grass` Entity), shadows received,
  probes, fog and debug views need no code of their own. `SurfaceInput::customData.x` is a random number per tuft.
- **Room.** `SceneRendererDesc::maxGrassInstances` (131,072; 208 bytes each) bounds the buffer. When the grass around
  the camera would need more, all of it is thinned by one factor, computed from the camera's position and not from
  what it looks at, so that turning the camera does not change the density: half of the grass around it, and all of
  it as far behind as a view from its height can see. At most 64 `Grass` are drawn per view, the nearest ones.

It casts no shadows into shadow maps (contact shadows are screen-space and see it), and probe captures and bakes leave
it out.

## Consequences

- Grass costs what is seen of it: no memory per tuft, and a larger meadow costs its ground maps only (8 bytes per
  texel, 32 MB for the largest). An 8 x 8 thread group that leaves the ground or the view ends after a few
  instructions.
- Artists make tufts as Meshes and shade them with material shaders; a tuft of several blades keeps the count low.
- 208 bytes per tuft is more than a blade buffer would need. The pass that writes them and the vertex shader that reads
  them are the price for sharing every pipeline.
- Grass on `Terrain` is not part of this: TERRAIN-6 now means drawing the tile's heights and a painted density into
  the same maps, plus interaction (tufts pushed aside by characters).
- A ground that moves every frame draws its maps every frame. Caves and floors under a roof on the same ground Entity
  get no grass; give the lower floor its own `Grass`.
