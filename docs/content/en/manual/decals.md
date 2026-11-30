# Decals

A decal projects a material onto the surfaces inside a box: a scorch mark on a wall, a puddle on the ground, a
sign on a crate (ADR 0066). A decal changes the base colour, normal, occlusion, roughness and metallic of the
surface it lands on, and may glow. It draws after the depth prepass, so it needs no change to the receiving
mesh, and the forward pass lights the result once.

Headers: `<illusion/render/DecalComponents.hpp>`, `<illusion/render/SceneComponents.hpp>`,
`<illusion/render/DecalService.hpp>`

## The Decal Component

`Decal` is a saved Component, reflected as `illusion.Decal`. The box is the Entity's world `Transform` times
`size`, centred on the Entity. The decal projects along the box's local -z axis (like a Camera looks), local x
is the image's u and local y is up in the image. `decalRotation(normal, twist)` gives the rotation that
projects onto a surface with that normal.

```cpp
world.create(illusion::Transform{.position = {0.0f, 0.0f, 0.0f},
                                 .rotation = illusion::decalRotation(illusion::Vec3(0.0f, 1.0f, 0.0f))},
             illusion::Decal{.material = illusion::AssetRef("game:/decals/puddle.material"),
                             .size = {2.0f, 2.0f, 0.4f}});
```

| Field | Default | Meaning |
| --- | --- | --- |
| `material` | none | A `.material` file whose shader is a decal shader. Other materials draw nothing. |
| `size` | 1, 1, 0.5 | Box extents in metres along local x, y and z (the projection depth). |
| `color` | white | Linear colour; the decal shader reads it as `SurfaceInput::color`. |
| `opacity` | 1 | Multiplies the coverage of every channel, 0 to 1. |
| `sortOrder` | 0 | Decals with a lower order draw first and are covered by higher ones. |
| `receiverLayers` | all (`0xFF`) | The [decal layers](#decal-layers) of the surfaces it lands on. |
| `angleFadeStart` | 1.0471976 | Radians. Up to this angle between the surface normal and the box's +z axis the decal is fully applied. |
| `angleFadeEnd` | 1.3962634 | Radians. From this angle the decal is not applied at all; at least `angleFadeStart`, at most pi. |
| `depthFade` | 0.1 | Fraction of the half depth near the box's z faces over which the decal fades out. |
| `drawDistance` | 0 | Metres from the camera beyond which it is not drawn, fading over the last 10 %; 0 draws it at any distance. |
| `variant` | 0 | Atlas frame or other variation the decal shader reads with `decalVariant()`. |
| `visible` | true | Whether it is drawn at all. |

## Decal materials

A decal uses a `.material` file whose `shader` is a decal shader. `builtin:/shader/decal` is the standard one:
base colour, normal map, occlusion-roughness-metallic and emission from textures and factors, with an atlas
frame picked by `variant`. Its fields are listed in the
[rendering manual](rendering.md#decal-shader).

```json
{
  "format": "illusion.material",
  "version": 2,
  "shader": "builtin:/shader/decal",
  "material": {"name": "Scorch"},
  "parameters": {"baseColorFactor": [0.12, 0.1, 0.08, 0.85], "roughnessFactor": 0.9, "atlasColumns": 2, "atlasRows": 2}
}
```

To write your own, mark the `Parameters` struct of a `.shader` with `[Decal("...")]` and list the channels it
writes. See [Decal shaders](assets.md#decal-shaders) in the assets manual for the attribute, the helpers and
the limits. A `Decal` whose material is not a decal shader draws nothing, and a decal shader on a
`MeshRenderer` draws the error material.

## Writing a decal shader

A decal shader is a `.shader` file whose `Parameters` struct carries `[Decal("...")]`. The attribute lists the
channels the shader writes (`BaseColor`, `Normal`, `ORM` and `Emission`); a channel it does not list keeps
whatever the surface or the decals below it have. This complete shader draws a scorch mark: soot with a ragged
edge, and embers that glow and cool as the decal ages.

```slang
// A scorch mark: a ragged patch of soot with embers that glow and cool as the decal ages.
[Decal("BaseColor ORM Emission")]
struct Parameters
{
    [Color(0.05, 0.04, 0.035, 1)] float4 soot;
    [Color(1, 0.35, 0.08, 1)] float3 ember;
    [Default(3)] [Range(0, 10)] float heat;
    [Default(4)] [Range(0.1, 60)] float coolSeconds;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const float2 centered = input.uv * 2.0 - 1.0;
    const float grain = valueNoise(float3(centered * 5.0, float(decalVariant(input))));
    const float body = saturate((1.0 - length(centered)) * 3.0 + (grain - 0.5) * 1.5);
    const float cooling = saturate(1.0 - decalAge(input) / p.coolSeconds);
    SurfaceOutput output = defaultSurface();
    output.baseColor = p.soot.rgb * (0.6 + 0.4 * grain);
    output.occlusion = 1.0 - 0.5 * body;
    output.roughness = 0.85;
    output.emission = p.ember * p.heat * cooling * body * body;
    output.opacity = body * p.soot.a * input.color.a;
    return output;
}
```

- `input.uv` is the decal box's x and y mapped to 0 to 1, so `input.uv * 2.0 - 1.0` is centred on the box.
- `decalAge(input)` is the seconds since the decal was spawned or since the game started, for a decal that is in
  the scene. `decalLife(input)` runs from 0 to 1 over the lifetime of a pooled decal, and `decalVariant(input)`
  is the decal's `variant`; here it moves the noise so that the four variants of a scorch mark differ.
- `opacity` is the coverage that weights every channel. The shader multiplies it by `input.color.a`, so the
  `color` of the `Decal` fades the mark as well as tinting it.
- The shader writes no `Normal`, so the surface keeps its own normal. It has no `[ShadingModel]` and no
  `worldOffset()`; the compiler rejects both in a decal shader.

A material names the shader, and the `Decal` Component names the material:

```json
{
  "format": "illusion.material",
  "version": 2,
  "shader": "assets:/shaders/scorch.shader",
  "material": {"name": "Scorch"},
  "parameters": {"soot": [0.05, 0.04, 0.035, 0.9], "ember": [1, 0.35, 0.08], "heat": 5, "coolSeconds": 6}
}
```

The editor compiles a decal shader like any other, on a background thread, and reports errors with file, line
and column; see [Material shaders](material-shaders.md#decal-shaders) for the workflow and `material.compile`
for agents.

## Decal layers

A decal lands only on surfaces that share a layer with it. A `MeshRenderer` belongs to the layers in
`decalLayers` (bits 0 to 7, default `kDefaultDecalLayers`, layer 0), and a `Decal` lands on the layers in
`receiverLayers`. A mesh with `decalLayers` 0 receives no decals.

A material can opt out for every mesh that uses it: set `"receiveDecals": false` in its `.material` file (see
[Material assets](assets.md#material-assets)). Blended surfaces, particles and UI never receive decals.

Skinned models start with no decal layers, so characters do not receive decals by default: a box projection does
not deform with the skin, so a mark would slide while the mesh bends. Set `decalLayers` on a skinned
`MeshRenderer` to opt in.

## In the editor

Select an Entity with a `Decal` and the Scene view draws its box and an arrow along the projection direction,
from the back of the box to its front: the surface the arrow points at is where the decal lands. The box
follows the Entity's `Transform` and `size`. Selected decals are drawn in a brighter colour than the others
when **All** is on. The **Decals** entry of the Visualisers menu (`viewport.set_overlays` with
`{"visualisers": {"decals": true}}`, on by default) turns the boxes on and off. The Inspector shows the
fields of the table above, and the Asset Browser shows the material with its shader and parameters.

Three `decal.*` [Editor commands](../reference/editor-commands.md) work with decals, for people (the command
palette) and AI agents alike:

| Command | What it does |
| --- | --- |
| `decal.list` | The `Decal`s of the scene (up to 200) with their material, box `size` in metres, `opacity`, `sortOrder`, `receiverLayers`, `variant`, `drawDistance`, `visible` and whether the Entity is `inactive`. In a play session it lists the play World's Decals and adds the counts of the pool. |
| `decal.place` | Creates an Entity with a `Decal` at a surface point: `position` is the centre of the box in metres, `normal` the outward normal of the surface (up by default) and `twist` a turn about it in radians; the rotation comes from `decalRotation()`. `size`, `color`, `opacity`, `sortOrder`, `receiverLayers`, `variant` and `name` are optional. Undoable. |
| `decal.pool` | In a play session, the pool of the decals the game spawned: `alive`, `capacity`, `spawned`, `evicted`, `retired` and the interned `materials`; with `clear` it retires every spawned decal. Runtime state: not undoable, not saved. |

`decal.place` needs the point and the normal. Take them from the Scene view with `viewport.snap` and
`"to": "surface"`, which reads the opaque surface under a pixel, or from your own geometry:

```json
{"call": "viewport.snap", "params": {"x": 640, "y": 360, "to": "surface"}}
{"call": "decal.place", "params": {"material": "assets:/decals/scorch.material", "position": [2.1, 0.0, 1.4], "normal": [0, 1, 0], "size": [1.2, 1.2, 0.5], "twist": 0.6}}
{"call": "decal.list", "params": {}}
{"call": "play.start", "params": {}}
{"call": "decal.pool", "params": {}}
{"call": "decal.pool", "params": {"clear": true}}
```

`decal.place` creates a root Entity: attach it to a moving receiver with `hierarchy.set_parent`, which keeps its
placement. It checks the `material`: a `.material` file that exists, else `NotFound`; a path of another kind is
reported at `/material`. It does not check the shader, so a decal over a surface material draws nothing; look at
`material.get` and the Console. Invalid values are reported at their pointer: `/normal` that is zero,
`/size` with an extent that is not above 0 or beyond 1,000 m, `/color`, `/opacity` outside 0 to 1,
`/receiverLayers` beyond bit 7 and `/name`. `decal.pool` outside a play session fails with
`PreconditionFailed`.

## Drawing order and limits

- Decals draw in ascending `sortOrder`, then scene decals before pooled decals, then by material, then by
  Entity. Two overlapping decals with the same `sortOrder` and different materials therefore compose in
  material order: layer them with `sortOrder`.
- A view draws at most 4096 decals (`SceneRenderer::kMaxVisibleDecals`). Beyond that the nearest are kept and
  `RenderStats::decalsDropped` counts the others.
- A decal is skipped when `visible` is false, its Entity is `Inactive` or hidden by the view, its material is
  not resolved, or it is outside the frustum or beyond `drawDistance`.
- `SceneRendererDesc::decals = false` creates neither the receiver mask nor the decal buffer, for games
  without decals. `Decal` Components are then not drawn.

## Decals spawned by game code

Game code spawns decals at run time (bullet holes, blood, footprints) through
[`DecalService`](../reference/scripting-api.md#decalservice). They live in the `GameSession`'s `DecalPool`
(`<illusion/render/DecalPool.hpp>`), outside the ECS: a fixed number of slots reserved when the session is
created, so spawning never allocates. When every slot is taken, a spawn replaces the oldest live decal
(`DecalPoolStatistics::evicted` counts them). The pool's size is a project setting, `settings:/decals.json`:

| Field | Default | Meaning |
| --- | --- | --- |
| `capacity` | 1024 | Live spawned decals before the oldest is replaced, 1 to 65536 |
| `materialCapacity` | 64 | Distinct decal materials game code may use, 1 to 1024 |

Each update the Decals step of the session (after Cameras) ages the decals, applies their fade-in and
fade-out, retires those that finished, and moves attached decals with this update's Transforms; the render
resolver then loads their materials. A material whose shader is not a decal shader draws nothing and logs a
warning once. Pooled decals draw after the `Decal` Components of the same `sortOrder`, then in spawn order
within a material, and are not saved in saved games. The player and Play mode pass the pool to the renderer as
`RenderView::decals`.

## What decals do not affect

Decals change how a surface is lit and shaded, nothing else:

- Shadows: a decal casts none and does not change what a shadow falls on.
- Depth: the depth prepass, GTAO and the Hi-Z pyramid never see decals.
- Motion vectors: decals write none. A decal parented to its receiver moves with it and the receiver's
  vectors are right. A decal that slides over a surface under TAA is reprojected as the receiver, which can
  ghost.
- Entity ids: a click in the editor selects the receiver, not the decal.

## Performance

The numbers below were measured on the development RTX GPU with the `render/decals-1000` benchmark (1,000
decals of four materials in two sort orders at 1920x1080):

- the two decal passes take about 0.05 ms;
- reading the decal buffer in the forward pass costs about 0.02 ms of shading;
- the receiver mask the depth prepass writes costs under 2 % of `render/10k-instances`.

The decal buffer is 12 bytes per pixel of the render resolution and exists only while a decal writes it.
