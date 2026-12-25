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
| `data` | none | Baked cube map (a `.probes` file) shown instead of a capture; see "Baked data". |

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
view), `reflectionProbeCaptures`, `reflectionProbeUploads`, `reflectionProbesPending` and
`reflectionProbesDropped`.

Captures see the sky's light but not the other probes' reflections, unless
`ReflectionProbeSettings::capturesSeeProbes` is set: then they sample the probes captured before them, as a bake
does.

## Baked data

A probe whose `data` names a `.probes` file shows that file's cube map and is never captured, unless it is
`Realtime` or code refreshes it: a level with baked probes renders its first frame without a single capture.
Each `.probes` file holds one probe's cube map with every roughness mip, its box and capture fields, and a
checksum (`<illusion/assets/ProbeData.hpp>`: `encodeProbeData()`, `decodeProbeData()`, which names what is wrong
with a damaged file as a `ProbeDataError`).

`bakeReflectionProbes()` (`<illusion/render/ProbeBake.hpp>`) captures every active probe of a World and reads
each back as `ProbeData`. It goes over the probes twice by default (`ReflectionProbeBakeDesc::bounces`): the
second pass sees the probes of the first, so a mirror in one room shows the reflections of the next. It records
its own command lists and waits for the GPU, so call it between frames.

```cpp
auto baked = illusion::bakeReflectionProbes(device, resources, world);
if (baked)
{
    for (const illusion::BakedReflectionProbe& probe : *baked)
    {
        const auto bytes = illusion::encodeProbeData(probe.data);
        // write bytes to a .probes file and set the probe's ReflectionProbe::data to its path
    }
}
```

`SceneRenderer::readReflectionProbe()` reads one probe's current cube map back in the same way. A bake stores
RGBA16F texels; the asset cooker and `illusion_pack` compress them to BC6H (`compressProbeData()`), which the
renderer uploads on devices with BC formats and decodes on the CPU elsewhere. The `RenderAssetResolver` loads the
file into the runtime `RenderReflectionProbe` Component; a file that fails to load leaves the probe to be
captured. A renderer uploads at most 8 probes per frame, nearest to the camera first; a probe whose cube map has
a different face size is resampled for the renderer's `resolution`.

## In the editor

The [Lighting](editor/lighting.md) window lists the probes and bakes them: `probe.bake` captures them in the
scene viewport, writes the `.probes` files and sets each probe's `data`, `probe.list` says which are out of date,
`probe.clear` empties them and `probe.refresh` captures the unbaked ones again. The Scene view draws a selected
probe's box, and the debug view **Reflection probes** shows how many probes cover each pixel. A running game
asks for a new capture with the [`ProbeService`](../reference/scripting-api.md#probeservice).

Their reflections are scaled by the diffuse light around the shaded point ([irradiance volumes](irradiance-volumes.md)),
and GTAO's bent normals occlude them in creases. Small shadows come from [contact shadows](rendering.md#contact-shadows).
