# 0077. Irradiance volumes that are lit while the scene runs

- Status: Accepted
- Date: 2026-12-26

## Context

ADR 0073 bakes the diffuse light of an irradiance volume. The probes keep the sun, the lamps and the sky of the moment
of the bake: a lantern carried into a room does not brighten its walls indirectly, and a day that passes leaves the
morning's light indoors. The game that asked for this has both, and hides the gap with constants in its shaders.

Options considered:

- **Several bakes, blended.** One per hour of the day works for the sun alone. A lamp that moves has no finite set.
- **Tracing rays every frame** (DDGI with hardware ray tracing). Follows geometry as well as light. It needs a GPU
  with ray tracing, which the engine does not require, and an acceleration structure of the scene.
- **Screen-space or voxel tracing.** Works everywhere; light depends on what the camera sees, or on a voxel scene kept
  up to date each frame.
- **Relighting what the probes saw.** The bake already looks around from every probe. If it also keeps the surfaces,
  the frame only has to light them again: no ray is traced, and the cost does not depend on the scene.

## Decision

`IrradianceVolume::live` (off by default) lights a volume's probes again while the scene runs.

- **Data.** The last bounce of the bake renders each view three more times (base colour plus emission, emission
  alone, normals; `RenderDebugView::Emission` is new, and counts the colour of unlit materials as light) and stores a 12 x 12 octahedral *surface map* per probe: `ProbeSurface`, 16 bytes a texel with the base
  colour, the share of the texel a surface covers (the rest is sky), normal, distance and emission; 2,304 bytes a
  probe. `.probes` files become version 3; version 2 is still read, and a volume that is not live writes no maps. A
  live volume with data that has none shows its bake.
- **Relight pass.** Once a frame, before the forward passes, a compute pass lights every surface texel with the
  frame's directional lights, up to 64 point and spot lights that reach the volume, on screen or not, and the
  irradiance of the volumes after the last frame, which adds a bounce per frame. Texels without a surface take the
  sky's environment, or without a sky the background colour the bake saw. The result is projected into SH in a buffer, then a second pass blends it into the SH atlas the
  forward passes already read, so they did not change.
  When the atlas is packed again, live volumes that stay keep their light.
- **Shadows.** The maps hold their own visibility: a surface sees the sun or a lamp as much as the probes around it do,
  weighted as in the forward pass, by looking up the direction in their surface maps. Shadow maps are not read,
  because they hold only the casters the camera's view needs (ADR 0075): the light would change with the camera.
- **Cost.** `IrradianceVolumeSettings::liveProbesPerFrame` (512) bounds the work; with more probes resident every n-th
  takes its turn. `liveSmoothing` (0.15 s) is the time constant of the blend. Frames without elapsed time change
  nothing, so a paused scene stands still.
- **Without the pass.** Captures of reflection probes and bakes show the light of the data. The average irradiance that
  normalises reflection probes also stays the baked one, so a reflection grows brighter with the light at the pixel.

## Consequences

- Indirect light follows lamps, the time of day and the sky on every GPU the engine supports, and costs the same in a
  small and in a large scene.
- Geometry is that of the bake: a door that opens or an object that moves does not change what the probes see. A base
  colour that changes is not followed either.
- A surface map's texel spans about 15 degrees. A lamp behind a post narrower than that is dimmed, not hidden, and the
  edge of a patch of sunlight is soft; both are blurred by the cosine lobe afterwards.
- A bake of a live volume renders its last pass four times. The surface maps take 19 MB at the limit of 8,192 probes.
- The surface maps are what a volume with two states of the same place (a second set of surfaces) can build on.
