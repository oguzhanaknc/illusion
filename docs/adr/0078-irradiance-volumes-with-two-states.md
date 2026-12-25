# 0078. Irradiance volumes with two states of a place

- Status: Accepted
- Date: 2026-12-26

## Context

In the game that uses live volumes (ADR 0077) a lantern shows the past inside its light: a ruin stands again within
some metres of it, and the edge moves with the player. Direct light and shadows follow, because the meshes of both
times are drawn on their side of the edge. The surfaces the probes saw are those of one time, so a rebuilt roof let
the sky's light in, and a fire of the past lit walls that no longer stood.

Options considered:

- **Two volumes, blended by the region in the forward pass.** Twice the lookups for every pixel, and each volume would
  light its whole box as if its time were everywhere: the present's sky would never reach into the past's room.
- **Baking for several places of the lantern.** Grows with the size of the level and knows no moving edge.
- **Choosing per surface.** The surface maps of both times are at hand; the relight pass can decide for every
  direction of every probe which surface shows.

## Decision

- `IrradianceVolume::alternateData` names a second `.probes` file, baked like the first with the scene in its other
  state (`probe.bake` with `alternate`). The Component `AlternateLightRegion` is a sphere around its Entity; the
  renderer uses the first active one. Both are general: the engine knows a second state, not a past.
- The relight pass looks up both surface maps. A surface of the first state shows outside the sphere, one of the
  second inside; the nearer of those that show counts, and where neither does, the farther one, which the hidden
  surface of the other state covered. This holds for the lit surfaces and for the visibility of lamps and of the
  sun, so a wall of the past holds back light, and one that is gone does not.
- A probe takes the distance map and the live flag of the state around its own position. A small pass copies them
  into the atlas before the probe is lit; the forward passes stay as they are.
- A volume without `live`, or whose second file does not fit its probe counts or has no surface maps, shows one state.

## Consequences

- Light crosses the edge both ways: daylight of today falls through the edge into the past's room.
- One region at a time. The edge is a sphere; its smoke or noise stays with the material shaders, whose finer edge
  the probes could not show.
- A second state doubles the surface maps (2,304 bytes a probe) and adds about 1 KB a probe and state for the distance
  maps that are swapped. The relight pass reads two surfaces for each one; volumes with one state cost what they did.
- What a surface of one state hid in both bakes is unknown. Where the nearer surface is gone, the renderer assumes that
  the other state's farther surface stood in both.
