# 0078. Shade water as a blended surface that reads the frame behind it

- Status: Accepted
- Date: 2026-12-26

## Context

Water needs what no surface of the engine had: the bed seen through it, bent by the ripples and coloured by the depth it
is seen through, an edge that fades out where it meets the shore, and a mirror image of what stands around it. A
material shader (ADR 0063) knows only its own surface, blended surfaces are laid over the frame with one opacity, and
screen-space reflections (ADR 0072) are traced for opaque surfaces from the colour of the last frame. A game had to
paint an opaque bed.

Options considered:

- **A water Component with a renderer of its own**, as many engines have. It can do most (its own mesh, wave simulation,
  a pre-pass), and it repeats every light, shadow, probe and fog path in another pipeline. Games could not change its
  look with a shader. An ocean (FFT waves on a grid of levels) will need such a Component for its *mesh*; its *shading*
  should be the same as a pond's.
- **Give blended material shaders the frame behind them** and let each shader do the rest. Flexible, but every game would
  write refraction, absorption and total reflection anew, and the lights' part (light scattered in the water) is out of
  reach of `surface()`, which runs before the lights.
- **Planar reflections and a second view of the bed.** Exact, and they draw the scene again for every water level.
- **A shading model.** The surface describes the water, the engine lights it.

## Decision

Water is the shading model **`Water`** of material shaders, and `builtin:/shader/water` is a shader of it with ripples
and currents. It works on any mesh, with every light, shadow, probe and fog the forward pass has.

- **Order.** Materials of the model are always blended, whatever `alphaMode` they name: they are drawn after the opaque
  surfaces and the sky. Right before the first of them in a view, the HDR colour is copied. The depth copy of the
  screen-space effects holds what lies behind.
- **No cost without water.** The colour goes into the texture that keeps the last frame for opaque reflections, which have
  read it by then; no binding and no texture were added. Both copies are made only in frames where a water surface
  passed culling. The code is compiled into the `Water` forward shaders alone.
- **Refraction** is looked up on the screen: the view is bent (index 1.333), followed to the depth that the pixel's own bed
  has, and projected back. Where that shows something in front of the surface or above it, the view is bent less, in three
  attempts. Towards the edge of the screen it straightens.
- **Depth colour** is absorption and single scattering, per metre and colour (`absorption`, `scattering`), over the way of the
  light down and the view up. Every light of the frame adds its scattered part with its own shadow, so a lantern lights
  murky water around it. The sky counts as one light at its mean height.
- **Reflection** follows the screen's depth in the colour of this frame, with steps that grow with the distance. What stands
  farther away than the ray goes is looked up in the ray's direction. Where a ray passes behind something, its front stands
  for what the screen does not show, or trees would be mirrored as dots. Probes and the sky fill in the rest.
- **Caustics** are computed where the bed is found: the light of the sun is followed back from the bed to the surface, and a
  small field of waves there (`waterCaustics()`) tells by the determinant of its lens how narrow the bundle gets. They
  change the sun's share of the bed's light and keep its mean. The field is not that of the drawn ripples, whose shape is
  up to the shader; nobody can see that they differ. No texture and no pass are needed.
- **Foam** is a procedural lace in the built-in shader, by depth (`waterDepth` also finds the edges of stones and posts) and by a
  map.
- **From below**, the world shows within the critical angle and the water is mirrored beyond it.
- `SurfaceInput::waterDepth` gives the water behind the pixel, for soft shores (`opacity`) and for foam (`foam`, the share
  that a diffuse `baseColor` covers).

## Consequences

- Games get water by naming a shader in a `.material` file, or write their own in the same model with the ripples of
  `illusion/Water.slang`.
- What is outside the screen or hidden behind something cannot be bent into view or mirrored. Probes placed near the water
  hide the most of it.
- Water writes no depth and no motion vectors: temporal anti-aliasing, motion blur and depth of field follow the bed
  seen through it, contact shadows and reflections of other surfaces do not see it.
- One copy per view: of two waters behind each other, the nearer one does not show the farther one's surface, and blended
  surfaces show through water only when they were drawn before the first of it, that is, farther away. Particles are
  drawn after all of them and cover the water, also from below its surface.
- The water between a camera under the surface and what it sees is not part of the model; `VolumetricFog` fills it.
- On tile-based GPUs, the copies end a render pass. If that matters one day, the bed can be read as an input attachment
  at the cost of refraction.
- An ocean adds a mesh and waves (`worldOffset()`, a slope map) under the same model.
