# 0077. Point light shadows: draw less geometry every frame instead of keeping maps

- Status: Accepted
- Date: 2026-12-25

## Context

A shadowed `PointLight` draws a cube shadow map every frame (ADR 0051). In the first game made with the engine that
light is a lantern in the player's hand, among merged architecture and trees of tens of thousands of triangles. On a
laptop RTX 4070 the frame's shadows took 18 to 22 ms with the lantern out and 29 to 45 ms with it lit. The
caster volumes of ADR 0075 drop casters whose shadow nobody sees, but at the town's gate the light still drew
4.3 million triangles per frame in 480 draw calls: every caster whose bounding sphere touches a face is drawn into it
whole, at the camera's level of detail.

Options considered:

- **Keeping the map while nothing changes** (ADR 0075 does so for the sun). A light that a character carries sways
  with every breath and step, and the map of a point light depends on its position in every texel. It would help lamps
  that stand still, which was not the problem to solve, and costs a second cube per light for the casters that move.
- **Drawing the faces in turn.** Faces of different age do not fit together: at their edges shadows of a moving light
  break, and shadows lag behind the light by up to six frames. Both are seen at once near the light.
- **Skipping faces outside the view.** The caster volume does this already: such a face has no casters left.
- **A smaller map.** The cost is geometry, not texels.
- **Culling on the GPU** (indirect draws per face, clusters tested in compute): the best end state, with the whole
  engine's shadow views, but a rebuild of the shadow passes.
- **Less geometry per face from the CPU**: tighter bounds, clusters of large Meshes, levels of detail by the light.

## Decision

The map is still drawn every frame, with the geometry that each face needs.

- **Boxes.** A caster is tested as an oriented box (`ShadowCasterBox`: the submesh's bounds under its matrix), not as
  a sphere, against the light's range, the caster volume and every face. The face frusta end at the light's range.
- **Clusters.** `RenderResources::createMesh()` splits every level of a rigid submesh with 512 triangles or more into
  runs of 256 consecutive triangles with their own bounds (`ShadowClusters`, 32 bytes each, no change to the index
  buffer). Per face only the runs that reach into the face and the caster volume are drawn; gaps of up to two
  clusters are drawn along. A caster is split only where every draw call saves at least 512 triangles; the others
  stay whole and instanced, so that many copies of a middle-sized Mesh still share one draw call.
- **Levels of detail.** The light draws the coarser of the camera's level and the coarsest one whose error at the part
  of the caster nearest to the light stays within `ShadowSettings::pointLodTexels` (0.5) texels of the map. Where the
  light surrounds itself with a caster's box that distance is 0 and the camera's level stays. The light's level has no
  hysteresis and no cross-fade: half a texel is below what the filter shows.
- **Materials that move vertices.** Bounds do not hold vertices that `worldOffset()` moves. A shader may state the
  farthest it moves one, `[MaxWorldOffset(metres)]` on `Parameters`; boxes and clusters grow by that. Without the
  attribute such casters keep the bounding sphere and are drawn whole, as before. The statement is the author's,
  like the bounds of any culling volume; the compiler rejects it only without `worldOffset()` or above no distance.
- Skinned casters are drawn whole, tested by the box of their pose.

## Consequences

- The lantern's faces in the game, per frame at 960 x 540 (Mesa lavapipe, so no GPU times; the CPU time to record them
  did not grow on average):

  | Place | Triangles before | after | | Draw calls before | after |
  | --- | --- | --- | --- | --- | --- |
  | Gate | 4,414,057 | 1,205,983 | -73 % | 524 | 303 |
  | Square | 3,566,810 | 616,750 | -83 % | 456 | 316 |
  | Smithy | 3,485,616 | 724,757 | -79 % | 312 | 348 |
  | Mill | 3,480,316 | 1,028,522 | -70 % | 438 | 370 |
  | Cloister | 2,553,578 | 643,341 | -75 % | 396 | 328 |
  | Keep | 2,228,524 | 295,948 | -87 % | 168 | 145 |

  The pictures differ by no more than two pictures taken with the same settings do (except 19 pixels by up to 13 of
  255 in the cloister). Boxes gave about 30 % at the gate, clusters most of the rest, levels of detail a few per
  cent: the errors of the game's levels are centimetres, more than half a texel near the light.
- Boxes and clusters leave out only what no texel or no visible receiver needs, so the image is the same bit for bit
  (GPU tests). Levels of detail may move a few pixels of a soft edge.
- Where a large caster is split it leaves its instanced batch and may take several draw calls.
- Clusters are only as tight as the index order. `generateLods()` and exporters keep neighbours together; a Mesh with
  a random order is drawn whole and costs the tests.
- Shader files have format version 5; older ones load, without a stated offset.
- Cascades still draw whole casters: the caches of ADR 0075 make still ones free. Clusters could serve them too.
- We revisit this when shadow views are culled on the GPU, or when scenes have many shadowed lights that stand still,
  which would justify kept cube maps.
