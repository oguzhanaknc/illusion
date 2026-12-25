# 0073. Reflection and irradiance probes: box-projected cube map arrays captured with the scene renderer, L2 SH irradiance volumes with visibility, contact shadows

- Status: Accepted
- Date: 2026-12-05
- Amends: [0072](0072-clustered-lights-reflections-and-sky-lighting.md)

## Context

Indirect light comes from one place today: the scene's environment (a `SkyLight` or the `SkyAtmosphere`,
ADR 0072), as nine SH coefficients for diffuse light and one prefiltered cube map for specular light, the same
for every pixel. Indoors and in shadow this is wrong in both directions: a room lit by its lamps reflects the
open sky on its glossy floor, the inside of a corridor gets the sky's blue fill light through its walls, and
the shooter's facility (ADR 0069) looks flat wherever the sun does not reach. Screen-space reflections
(ADR 0072) fix glossy reflections of what is on screen, and fall back to that same sky everywhere else, which
is most of the time for rough surfaces, near the screen's edges and for reflections of things behind the
camera. Small-scale shadowing of local lights (a cup on a table, the gap under a door) is missing because
shadow maps are too coarse and only four point lights cast them.

Ray tracing (M10) will solve this for hardware that has it; until then and on the rest, games need probes.

What exists and shapes the design:

- **A forward renderer** (ADR 0013, 0072) whose opaque pass already evaluates image-based light per pixel in
  `ForwardLighting.slang` (`environmentLighting()`: split-sum specular from a cube map with roughness in its
  mips, SH irradiance, the specular-occlusion fit of Lagarde and de Rousiers), and whose screen-space
  reflections replace the cube map's radiance by their confidence.
- **Environment baking on the GPU** (`EnvironmentBaker`): a cube map's mip chain and its GGX prefilter into
  six specular mips (`kMaxSpecularMips`), as compute passes; the `SkyAtmosphere` redraws its cube map at run
  time with them.
- **The `SceneRenderer`** draws any `RenderView` of a World into a target, keeps its linear HDR colour
  (`RenderViewTargets::hdr`) and is self-contained per instance: it reads the World and writes nothing to it.
- **Baked data as assets**: `.navmesh` files (ADR 0062) written by an editor command, referenced from the
  saved Component by an `AssetRef` and streamed by the `AssetStreamer`; BC6H encoding exists for HDR images
  (TEX).

### Options for reflections

1. **One cube map per probe, sampled with its own binding.** Simple, but the forward pass would need a
   binding per probe or a draw per probe set; neither fits instanced, GPU-culled batches.
2. **A cube map array with a probe list.** All probes share one resolution and live in slots of one
   `TextureCubeArray`; the forward pass loops over the view's probe records (an oriented influence box each)
   and samples the slots it is inside of. One binding, every pass and variant, bound and bindless alike.
3. **Clustered probe lists** (probes binned into the light clusters). Cheaper per pixel with hundreds of
   probes, but a level places a few dozen; the plain loop over at most 64 records with an early out once the
   weights sum to one costs a few ALU operations per record, far below the budget.

Option 2, looped per pixel. Probes are box-projected (parallax-corrected along the box) because a level's
probes sit in rooms and corridors, where an infinitely distant cube map slides over the floor as the camera
moves.

### Options for capturing

Probes can be drawn by a special renderer (no post, simplified materials) or by the real one. A second
`SceneRenderer` instance, owned by the first and drawing six 90-degree views, gives reflections that match
the scene exactly (Material Shaders, decals, fog, local lights, shadows) with no second implementation to
keep in step. It stops after shading: its HDR colour is copied into a capture cube map and prefiltered with
the `EnvironmentBaker` passes.

### Options for diffuse light

Lightmaps need UV2 on every mesh, a CPU or GPU path tracer and minutes of bake time, and do not light dynamic
objects. A grid of SH probes lights static and moving objects alike, is baked with the same capture renderer,
and interpolates per pixel; its weakness is light leaking through walls between probes, which the visibility
term of DDGI (Majercik et al. 2019: a per-probe octahedral map of mean and squared distance, tested with
Chebyshev's inequality) removes for a few more texture reads.

## Decision

### Components (saved, GPU-free, `engine/render/include/illusion/render/ProbeComponents.hpp`)

- `ReflectionProbe` (`illusion.ReflectionProbe`, requires a Transform): `size` (full box size in metres along
  the Transform's local axes, times its scale), `blendDistance` (metres inside the box over which its weight
  falls from one to zero), `boxProjection` (parallax correction against the box), `intensity`, `priority`
  (higher probes are blended over lower ones), `mode` (`ReflectionProbeMode::Baked`: captured once and again
  only on request or when the probe itself changes; `Realtime`: captured again continuously, within the
  per-frame budget), `nearPlane` of its capture views, `captureLayers` (the `RenderMesh::layers` its capture
  draws). PROBE-2 adds `data`, an `AssetRef` to its baked `.probes` file.
- `IrradianceVolume` (`illusion.IrradianceVolume`, PROBE-3): `size`, `probeCounts` (probes per axis, 2 to 32,
  at most 8192 per volume), `blendDistance`, `intensity`, `priority`, `normalBias` and `viewBias` (metres the
  lookup moves along the normal and towards the camera before sampling), `data` (its `.probes` file).
- Lights get `contactShadows` (bool) in PROBE-4; `DirectionalLight` defaults it to on, `PointLight` and
  `SpotLight` to off.

### Reflection probes in the renderer (PROBE-1)

- `SceneRendererDesc::reflectionProbes` (`ReflectionProbeSettings`): `enabled`, `resolution` (face size,
  power of two, 16 to 512, default 128), `slots` (resident probes, 1 to 128, default 32),
  `capturesPerFrame` (default 1). The cube map array (RGBA16F, `resolution`, six mips like
  `kMaxSpecularMips`, `6 * slots` layers; 34 MB at the defaults) is created when the first probe is seen; a
  renderer that never sees a probe allocates nothing.
- Every frame the renderer gathers the active `ReflectionProbe`s with a Transform, assigns each a slot
  (kept per Entity; when all are taken, the slot unseen for longest is reused; probes beyond the slots are
  counted in `RenderStats::reflectionProbesDropped`), and compares a hash of the probe's world box and fields
  with its slot's. A probe is captured when its slot has no capture or its hash changed, when
  `SceneRenderer::refreshReflectionProbes()` (all) or `refreshReflectionProbe(Entity)` asked for it, and, in
  `Realtime` mode, again after every other pending probe had its turn. At most `capturesPerFrame` probes are
  captured per `render()`, nearest to the camera first, ties by Entity index; `RenderStats` counts
  `reflectionProbeCaptures` and `reflectionProbesPending`.
- A capture draws six square 90-degree views from the box centre with a second `SceneRenderer` owned by the
  first, created with it (creating a renderer uploads, which cannot happen while a frame is recorded; its
  targets follow on the first capture) with reflection probes, screen-space reflections, temporal
  anti-aliasing, bloom, occlusion culling and entity ids off, at most one shadowed point light and two
  shadow cascades of 1024 texels, and pipelines built on first use. It reads the same World, hidden entities,
  poses and decal pool as the view and stops after shading; a compute pass copies its HDR colour into the
  face of a capture cube map, mirrored horizontally (cube faces are left-handed), with non-finite values
  replaced by zero. The `EnvironmentBaker`'s downsample and prefilter passes then fill the probe's slot.
  Probes see the sky's light but not other probes (one bounce); PROBE-2's bake runs a second bounce.
- The view's probe records (at most `SceneRenderer::kMaxVisibleReflectionProbes` = 64: captured probes whose
  box is in the frustum) are sorted by priority (highest first), then by box volume (smallest first), then by
  Entity index, and uploaded to a structured buffer: the world-to-box rigid transform, half size and blend
  distance, slot and intensity, box projection.
- `ForwardLighting.slang` gets the world position on `Surface`. Its environment radiance for a direction and
  roughness is the probes' weighted sum plus the sky's cube map times the weight left: each probe the point is
  inside of adds its box-projected sample (the reflected ray intersected with the box from the shaded point,
  looked up from the box centre) times `saturate(distance to the nearest face / blendDistance)` times the
  weight not yet taken, and the loop stops at a total of 0.999. The clear coat uses the same radiance.
  Screen-space reflections replace this radiance by their confidence, so off screen they fall back to the
  probes instead of the sky. Every forward variant (bound and bindless, every shading model and alpha mode)
  does this; diffuse light keeps the sky's SH until PROBE-3.

### Baked probe data (PROBE-2)

- The `.probes` file (`AssetKind::Probes`, decoder `illusion.probes`) is binary and little-endian: magic
  `ILPROBES`, format version, kind (`Reflection` or `Irradiance`), the probe's box and fields at bake time, and
  the payload. Reflection: face size, mip count, then every mip of every face, RGBA16F as the editor writes
  it, BC6H (unsigned) after cooking (`illusion_pack` and the editor's cooker), with RGBA16F kept on devices
  without BC formats. `encodeProbeData()` / `decodeProbeData()` return `Expected<…, ProbeDataError>` and never
  assert on malformed bytes.
- A probe whose `data` is loaded is uploaded into its slot and not captured unless `Realtime` or a refresh
  asks for it. `SceneRenderer::readReflectionProbe(Entity)` reads a captured slot back for the bake.
- The editor bake captures every probe twice (the second pass sees the first pass's probes, a second bounce),
  writes `assets/probes/<scene>/<EntityGuid>.probes` and sets `data` through `WorldEditor` in one undoable
  step.

### Irradiance volumes (PROBE-3)

- Each probe of a volume is baked from a 32-texel capture cube map: GPU passes project its radiance into L2 SH
  (nine RGB coefficients, cosine lobe convolved) and its distances into a 16 x 16 octahedral map of mean and
  squared distance (RG16F, one-texel border). Probes whose capture sees mostly back faces are inside geometry:
  marked dead, weight zero. The file holds the SH as RGBA16F (seven texels a probe) and the distance maps.
- Resident volumes (at most 8 per view, from `IrradianceVolumeSettings`) live in two atlases: a 3D texture of
  SH texels and a 2D texture of distance maps. Per pixel, the highest-priority volume the point is inside of
  (blended over the next one within its `blendDistance`, then over the sky's SH) interpolates its eight
  surrounding probes with trilinear weights times a back-face term (the direction to the probe against the
  normal, wrapped) times Chebyshev visibility from the distance map, renormalised; the lookup point moves by
  `normalBias` along the normal and `viewBias` towards the camera first.
- Reflection probes are normalised by it: a probe's sample is scaled by the ratio of the volume's irradiance at
  the pixel to its irradiance at the probe's centre (clamped to 0.25 to 4), so a reflection darkens in a
  corner the probe's centre did not see.
- Specular occlusion: GTAO writes a bent normal and its cone next to the occlusion; the forward pass occludes
  the specular lobe by the cone-cone intersection of Jimenez et al. 2016, in place of the fit from the
  occlusion alone.

### Contact shadows (PROBE-4)

- In the forward pass, a light with `contactShadows` (the shadowed directional light, and point and spot
  lights within `ContactShadowSettings::maxDistance` of the camera) marches a short ray (`length`, default
  0.3 m, `steps` 8 to 32, default 12) from the shaded point towards the light through the depth copy that the
  screen-space reflections use (made also when they are off), and multiplies its visibility by the result.
  `PostProcessSettings::contactShadows` and the project's `RenderSettings` turn it off.
- `SkyAtmosphere::contactShadows` (on by default, SHADOW-5) does the same for its sun and moon, which are the
  shadowed directional light of the scenes that have one. Surfaces beyond `maxDistance` skip the march of the
  shadowed directional light, and probe captures and bakes draw no contact shadows, whose rays end at a face's edge.

### Editor and scripting (PROBE-5)

- Commands `probe.list`, `probe.bake` (async, never undoable: it writes the files, then sets each `data`),
  `probe.clear` (undoable), `probe.refresh` (recapture in the viewports), each validating every param. The bake is
  captured by the editor's viewport service behind the `ProbeHost` interface (reflection probes first, then the
  volumes, on later frames), so the command layer stays GPU-free.
- A **Lighting** window (Window menu) lists the probes and volumes with their state (not baked, baked, out of
  date, file missing, invalid) and bakes, refreshes and clears them; selected probes and volumes draw their boxes
  in the Scene view, a volume also a cross at each probe; the debug views `ReflectionProbes` (probe coverage
  colours) and `IrradianceProbes` (the volume's irradiance along the surface normal; the probes themselves are
  the gizmo's crosses, not spheres in the view).
- `ProbeService` (`USES render`): `refreshReflectionProbe(Entity)` and `refreshReflectionProbes()`. The adapter
  `ProbeRefreshService` fills a `ProbeRefreshQueue` of the `GameSession`, which the host (the player, the editor's
  viewports) applies to its `SceneRenderer`s before each render; `kModuleApiVersion` is 26.
- The shooter's facility has three reflection probes and one irradiance volume, baked by
  `samples/shooter/bake.jsonl` (a GPU replay after `build.jsonl`).

### Budgets

- On an RTX 4070 SUPER at 1080p: probe sampling (reflection probes and irradiance volumes together, against
  the same frame without probes) at most 0.3 ms of GPU time; one reflection probe capture (six 128-texel views
  and its prefilter, CPU recording included) at most 2 ms of frame time; contact shadows at most 0.2 ms. The
  shooter demo keeps at least 120 fps with its probes, measured as in SHOOTER-7.
- Benchmarks: `render/reflection-probes-32` (32 overlapping probes over a lit scene, 1080p, per frame),
  `render/reflection-probe-capture`, later `render/irradiance-volume-1080p` and `render/contact-shadows-1080p`,
  budgets 5 to 10 times the measurement.
- Measured (PROBE-3, Release, RTX 4070 SUPER, 1080p, `render/irradiance-volume-1080p`: 2,000 cubes inside 32
  reflection probes and four overlapping irradiance volumes of 1,024 probes each): probe sampling 0.23 to 0.26
  ms of GPU time in the shading pass (0.33 to 0.37 ms with probes against 0.10 ms without), within the 0.3 ms
  target; the whole frame 1.2 ms (budget 8 ms).
- Measured (PROBE-4, Release, RTX 4070 SUPER, 1080p, `render/contact-shadows-1080p`: 2,000 cubes on a ground
  plane, the shadowed sun and 16 point lights with contact shadows, 12 steps of 0.3 m): the march 0.15 to 0.18
  ms of GPU time in the shading pass (0.45 to 0.47 ms with contact shadows against 0.30 ms without), within the
  0.2 ms target; the whole frame 1.7 to 1.8 ms (budget 12 ms).

### Work packages

PROBE-1 to PROBE-5 as written in ROADMAP.md, one PR each.

## Consequences

- Indoor scenes get local reflections and fill light without lightmaps or ray tracing, for static and moving
  objects alike, from the renderer that draws the frame; a probe is a Component and a box, like a decal.
- Captures cost six scene renders: refreshes are spread one probe per frame, and a `Realtime` probe is only as
  fresh as the number of pending probes allows. Each `SceneRenderer` (each editor viewport) captures its own
  probes until PROBE-2's baked data is shared through assets.
- One resolution for all reflection probes (one array); a game that needs a sharp mirror uses screen-space
  reflections or a later planar reflection.
- Box projection is exact only for box-shaped rooms; irregular spaces need several overlapping probes.
  Irradiance volumes leak less than plain SH grids but still need probes on both sides of thin walls (walls
  thinner than the probe spacing over two may leak).
- The capture renderer holds its own targets (a few MB at 128 texels) and shadow maps; it is destroyed with
  its owner.
- M10's ray tracing replaces capture and bake (not the formats): the same Components then feed ray-traced
  probes or are ignored.
