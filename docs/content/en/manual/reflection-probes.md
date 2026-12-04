# Reflection probes

A reflection probe gives the surfaces inside a box reflections of their own surroundings instead of the sky's:
a glossy floor in a room reflects the room's walls and lamps, a corridor stops reflecting the open sky
(ADR 0073). The renderer captures each probe into a cube map with the same renderer that draws the frame, so
the reflection shows every Material, decal, light and shadow of the scene.

Header: `<illusion/render/ProbeComponents.hpp>` (included by `<illusion/render/SceneComponents.hpp>`)

## The ReflectionProbe Component

`ReflectionProbe` is a saved Component, reflected as `illusion.ReflectionProbe`. The probe captures its
surroundings from the Entity's position; its box is centred there, turned by the `Transform`'s rotation and
`size` times its scale.

```cpp
world.create(illusion::Transform{.position = {0.0f, 1.5f, 0.0f}},
             illusion::ReflectionProbe{.size = {8.0f, 3.0f, 6.0f}, .blendDistance = 0.5f});
```

| Field | Default | Meaning |
| --- | --- | --- |
| `size` | 10, 4, 10 | Box size in metres along local x, y and z. |
| `blendDistance` | 1 | Metres inside the box over which its weight falls from one to zero at the faces. |
| `boxProjection` | true | Correct the reflection's parallax against the box. |
| `intensity` | 1 | Multiplier for the captured radiance. |
| `priority` | 0 | Probes with a higher priority are blended over lower ones where boxes overlap. |
| `mode` | `Baked` | `Baked`: captured once, then only when it moves or is refreshed. `Realtime`: captured again continuously. |
| `nearPlane` | 0.05 | Metres from the centre before which the capture sees nothing. |
| `captureLayers` | all | `RenderMesh` layer bits its capture draws. |

Place a probe in the middle of each room, with its box fitted to the room's walls: box projection then makes
the reflection of a wall meet the wall, wherever the shaded point is. For spaces that are not box-shaped, use
several overlapping probes. Outside every box, surfaces reflect the sky.

## Blending

Where boxes overlap, the probe with the higher `priority` is blended over the others; equal priorities put the
smaller box over the larger one. A probe's weight is one deeper inside its box than `blendDistance` and falls to
zero at its faces; what the probes leave goes to the next probe and finally to the sky. With a `blendDistance` of
0 the box has a hard edge.

Screen-space reflections (see [Rendering](rendering.md)) cover the probes where they find what they reflect on
screen; elsewhere, for example for rough surfaces or near the edges of the screen, the probes take over from the
sky.

## Captures

The renderer captures a probe the first time it sees it, again when its position, `nearPlane` or
`captureLayers` change, and when code asks for it; the box, the weights and `intensity` do not need a new
capture. A capture draws six views with a second renderer (without probes, screen-space reflections or temporal
anti-aliasing) and prefilters them for every roughness. It costs six scene renders, so a `SceneRenderer`
captures at most `ReflectionProbeSettings::capturesPerFrame` probes per frame (one by default), nearest to the
camera first; `Realtime` probes take turns after the probes that wait for their first capture.

```cpp
renderer->refreshReflectionProbe(lampProbe); // the lamp was switched on
renderer->refreshReflectionProbes();         // the level changed
```

`SceneRendererDesc::reflectionProbes` (`ReflectionProbeSettings`) sets the face size of every probe's cube map
(`resolution`, 128 by default), how many probes stay on the GPU at once (`slots`, 32) and the captures per frame.
The cube maps are created when the first probe is seen. `RenderStats` counts `reflectionProbes` (sampled in the
view), `reflectionProbeCaptures`, `reflectionProbesPending` and `reflectionProbesDropped`.

Probes see the sky's light but not the other probes' reflections. Baked probe files written by the editor,
irradiance volumes for diffuse light and contact shadows follow in later versions (ROADMAP: PROBE).
