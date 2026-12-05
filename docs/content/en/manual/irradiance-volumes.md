# Irradiance volumes

An irradiance volume gives the surfaces inside a box the diffuse light that bounces around them: a room lit
through a window fills with the warm light of its floor, the room behind a wall stays dark, and a character
walking from one to the other takes on the light of each (ADR 0073). The volume is a grid of probes. Each probe
stores the light arriving from every direction as L2 spherical harmonics, and a small octahedral map of the
distance to what it sees, which keeps a probe from lighting points it cannot see.

Header: `<illusion/render/ProbeComponents.hpp>` (included by `<illusion/render/SceneComponents.hpp>`)

## The IrradianceVolume Component

`IrradianceVolume` is a saved Component, reflected as `illusion.IrradianceVolume`. Its box is centred on the
Entity's position, turned by the `Transform`'s rotation, and `size` times its scale. The probes sit at the
corners of the box's cells: `probeCounts` probes along each axis, from one face to the other.

```cpp
world.create(illusion::Transform{.position = {0.0f, 1.5f, 0.0f}},
             illusion::IrradianceVolume{.size = {8.0f, 3.0f, 6.0f}, .probeCounts = {5, 3, 4},
                                        .data = illusion::AssetRef("assets:/probes/hall_volume.probes")});
```

| Field | Default | Meaning |
| --- | --- | --- |
| `size` | 10, 4, 10 | Box size in metres along local x, y and z. |
| `probeCounts` | 4, 2, 4 | Probes along x, y and z, 2 to 32 each, at most 8192 in all. |
| `blendDistance` | 1 | Metres inside the box over which its weight falls from one to zero at the faces. |
| `intensity` | 1 | Multiplier for the baked irradiance. |
| `priority` | 0 | Volumes with a higher priority are blended over lower ones where boxes overlap. |
| `normalBias` | 0.2 | Metres the lookup point moves along the surface normal before the probes are weighted. |
| `viewBias` | 0.1 | Metres the lookup point moves towards the camera. |
| `data` | none | Baked probes (a `.probes` file of kind `Irradiance`); without it the volume lights nothing. |

Fit the box to the space it lights and keep probes on both sides of each wall: a wall thinner than half the
probe spacing can still let light through. Raise the biases when dark blotches appear on flat surfaces near
walls, lower them when light leaks around corners. Outside every box, surfaces take their diffuse light from
the sky.

## Lighting

For each shaded point the renderer finds the eight probes of its cell and weights them by:

- distance, trilinearly;
- direction: a probe behind the surface counts less;
- visibility: a probe whose distance map shows something between it and the point (Chebyshev's inequality over
  the mean and mean squared distance) counts almost nothing.

The weights are renormalised, so a point between a lit probe and one behind a wall takes the lit probe's light
alone. The interpolation runs in every forward variant, bound and bindless, for static and moving objects
alike.

Where boxes overlap, the volume with the higher `priority` is blended over the others; equal priorities put the
smaller box over the larger one. A volume's weight is one deeper inside its box than `blendDistance` and falls
to zero at its faces; what the volumes leave goes to the sky's light.

`SceneRendererDesc::irradianceVolumes` (`IrradianceVolumeSettings`) turns volumes off (`enabled`) and sets how
many stay on the GPU at once (`volumes`, 8). The probes of the resident volumes are packed into two atlases,
which are filled again only when a volume's data changes. `RenderStats` counts `irradianceVolumes` (sampled in
the view), `irradianceVolumeUploads` and `irradianceVolumesDropped`.

## Baking

`bakeIrradianceVolumes()` (`<illusion/render/ProbeBake.hpp>`) renders the six views of every probe of every
active volume of a World, projects them into SH and distance maps and reads each volume back as `ProbeData`. It
goes over the volumes twice by default (`IrradianceVolumeBakeDesc::bounces`): the second pass sees the light
of the first, so light bounces twice. Reflection probes are captured first, so the volumes see their
reflections. It records its own command lists and waits for the GPU, so call it between frames.

```cpp
auto baked = illusion::bakeIrradianceVolumes(device, resources, world);
if (baked)
{
    for (const illusion::BakedIrradianceVolume& volume : *baked)
    {
        const auto bytes = illusion::encodeProbeData(volume.data);
        // write bytes to a .probes file and set the volume's IrradianceVolume::data to its path
    }
}
```

A probe that sees mostly the back faces of one-sided geometry is inside a wall or a closed object: the bake
marks it dead, and the lighting leaves it out. The `.probes` file of a volume holds the SH and the distance maps
of every probe, uncompressed (`ProbeKind::Irradiance`, `<illusion/assets/ProbeData.hpp>`). The
`RenderAssetResolver` loads it into the runtime `RenderIrradianceVolume` Component.

## Specular occlusion and normalised reflections

Two effects make reflections fit the diffuse light:

- **Specular occlusion.** With GTAO on (see [Rendering](rendering.md)), the ambient occlusion pass also finds
  the bent normal, the mean unoccluded direction around each pixel. The forward pass intersects the cone of
  that visible direction with the cone of the reflection's roughness: a reflection that points into a crease
  darkens, one that points into the open does not. Unoccluded surfaces keep their full reflection.
- **Normalised reflection probes.** A [reflection probe](reflection-probes.md) is captured from one point;
  surfaces far from it would show its brightness rather than their own. The renderer scales each probe's
  reflection by the irradiance at the shaded point over the irradiance at the probe's centre (from the volumes
  and the sky), clamped to 0.25 to 4, so a reflection under a dark staircase stays dark.

## In the editor

The [Lighting](editor/lighting.md) window bakes the volumes together with the reflection probes: `probe.bake` with
`"kind": "Irradiance"` bakes only the volumes, writes their `.probes` files and sets each volume's `data`. The
Scene view draws a selected volume's box and a cross at each of its probes, and the debug view **Irradiance
probes** shows the volume light along the surface normal.

Contact shadows follow in a later version (ROADMAP: PROBE).
