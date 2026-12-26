# 0079. Values that the game gives to every material shader

- Status: Accepted
- Date: 2026-12-26

## Context

A game can hide or change much of its world in its material shaders: a lantern whose light shows another world, a wave
of sound that runs over snow, stone and trees. Such an effect needs a few numbers that change every frame and are the
same for every material of the scene: a centre, a radius, a strength.

The engine has material parameters, which belong to one material each. Writing them for several hundred materials in
every frame costs an upload each and makes the effect depend on a list of materials that somebody must keep. The first
game made with the engine went another way: it hid one number in the near plane of its lantern's shadow map, because
that is part of the view constants. A second and a third number have no such place.

Options considered:

- **Parameters of each material**, written by the game or by a helper. No change to the renderer, but the costs above,
  and shared materials of the editor would be written while the game plays.
- **A buffer that the game fills**, of any size, bound to every pass. More than asked for: it needs a binding in every
  pass, and its layout would have to be described.
- **A fixed number of values in the view constants**, which every pass of the material shaders has already.

## Decision

- `ShaderGlobals` is a runtime Component with eight `Vec4`. The renderer copies those of the first active one into the
  view constants, as it does with `Wind`; without one they are zero. It is 128 bytes per view.
- `shaderGlobal(index)` of `illusion/Surface.slang` reads them in `surface()` and `worldOffset()`, in every pass, shadow
  casters included.
- The values have no names. What each means is an agreement between the game module and its shaders.
- `worldOffset()` sees this frame's values for the previous frame, too: keeping a second set would double them for a
  case that a wave or a light does not need. The manual says so.
- The Component is not saved. A scene has no use for numbers that the next frame overwrites.

## Consequences

- An effect over the whole scene costs one write per frame.
- A shape that the values change must not be declared as standing still (`ShadowMobility::Still`).
- More than eight values need a new decision; the buffer above would then be the way.
