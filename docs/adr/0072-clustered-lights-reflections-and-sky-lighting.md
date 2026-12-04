# 0072. Clustered local lights, screen-space reflections and sky lighting per scene

- Status: Accepted
- Date: 2026-12-04
- Amends: [0013](0013-forward-pbr-renderer.md)

## Context

The forward renderer looped over at most 16 point lights per view (`SceneRenderer::kMaxPointLights`), kept in
the view constant buffer. The shooter (ADR 0069) ran out of them: SHOOTER-7d removed two of the facility's
chimney lights to keep one free for the muzzle flash, and levels with lamps in every room were out of reach.
Glossy surfaces reflected only the environment cube, so wet ground at night showed the lamps' highlights and
nothing else, and the night scene's image-based light came from the sky model alone, with no way to use an
HDRI instead.

Options considered for lights:

- A bigger array in the constant buffer, looped in full: cost grows with every light on every pixel.
- Tiled deferred shading: the forward passes, Material Shaders (ADR 0052) and translucency would need a
  G-buffer path of their own.
- Clustered forward shading: light lists per screen tile and depth slice, read by the same forward passes.

Options for reflections: planar reflections (one extra scene render per plane, only for flat water), a
separate screen-space reflection pass at half resolution with its own resolve and temporal filter, or a ray
march inside the forward pass that reads the previous frame's colour.

## Decision

- Point lights and the new saved `SpotLight` Component are one list of local lights in a structured buffer,
  up to `SceneRenderer::kMaxLocalLights` (1024) per view after frustum culling. More are dropped and counted
  in `RenderStats::lightsDropped`.
- The CPU assigns the lights to a 32 x 18 x 32 cluster grid every frame (tiles across the screen, exponential
  depth slices from 0.25 m to 400 m, the last slice open-ended), without allocation, and uploads one buffer
  of packed offsets and counts followed by the light indices (at most 262144). Clusters that overflow it
  lose their highest light indices, counted in `RenderStats::clusterLightsDropped`. The forward passes and
  the volumetric fog loop over their cluster's list only.
- The shadow budget is unchanged: up to 4 point lights cast shadows (`kMaxShadowedPointLights`), chosen as
  before; spot lights do not cast shadows.
- Screen-space reflections run in the opaque forward pass: a ray from the shaded point, its direction sampled
  from the GGX lobe of the surface's roughness with noise that changes every frame, marches through a copy
  of this frame's depth prepass and reads the previous frame's HDR colour at the reprojected hit. The result
  replaces the image-based specular radiance by its confidence, which fades with the screen edge, the ray's
  length and the roughness up to a cutoff (`ScreenSpaceReflectionSettings`). Temporal anti-aliasing averages
  the noisy rays into glossy reflections; without it they stay noisy on rough surfaces, so the cutoff
  defaults to 0.45. There is no separate half-resolution pass.
- `SkyAtmosphere::lighting` chooses per scene where image-based light comes from: the atmosphere (`Sky`,
  the default) or the scene's `SkyLight` (`SkyLight`), for example an HDRI; a `SkyLight` with `background`
  set then also replaces the atmosphere's sky in the background, while sun and moon lights stay.
- `PostEffects` grades with lift, gamma and gain per channel after tonemapping, and scales the ambient
  occlusion and the screen-space reflections of its scene (`ambientOcclusionIntensity`,
  `reflectionIntensity`). The project's `RenderSettings` turn temporal anti-aliasing and reflections on or
  off for the player.

## Consequences

- Hundreds of lights cost only where they reach: a pixel loops over its cluster's list. The CPU build is
  measured by the `render/light-clusters-1024` benchmark and the GPU by `render/clustered-lights-512`.
- The view constant buffer is smaller (no light array); Material Shaders read local lights through the
  cluster functions of `LightClusters.slang`.
- Reflections need no extra pass and follow every material, but show only what was on screen in the previous
  frame, lag one frame behind fast motion and are noisy without temporal anti-aliasing. A half-resolution
  pass with its own temporal filter, and shadows for spot lights, are left for later.
- Light lists are built on the main thread; if many views or thousands of lights make this a cost, the build
  can move to a compute pass without changing the shaders' view of the grid.
