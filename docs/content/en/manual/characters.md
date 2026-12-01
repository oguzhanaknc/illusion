# Characters

A character is an Entity with a `CharacterController` ([Physics](physics.md#characters)): an upright capsule
that walks up steps and slopes and slides along walls. Three saved helpers turn it into something a player or
an AI walks around ([ADR 0068](../architecture/decisions.md)):

- `CharacterMovement` walks, runs, crouches, jumps and turns the character from input actions, with an
  optional first-person head bob.
- Surface types name what the ground is made of, on Colliders and materials.
- `Footsteps` plays a sound per surface type for each step and makes a noise the AI hears.

`GameSession` runs them in its Characters step, after the modules and before the AI
([Game Runtime](runtime.md)), on the game clock: they stand still while the game is paused and while a scene is
loading.

## Character movement

`CharacterMovement` (in `illusion/physics/CharacterMovement.hpp`) sits on the Entity of the
`CharacterController`.

| Field | Default | Meaning |
| --- | --- | --- |
| `walkSpeed` | 3 | Speed in m/s at full input |
| `runSpeed` | 6 | Speed in m/s while sprinting |
| `crouchSpeed` | 1.5 | Speed in m/s while crouching; crouching wins over sprinting |
| `acceleration` | 40 | Change of the horizontal velocity on the ground in m/s²; 0 changes it at once |
| `airControl` | 0.3 | Share of the acceleration available in the air: 0 keeps the take-off velocity |
| `jumpSpeed` | 5 | Upward speed in m/s of a jump from the ground; 0 cannot jump |
| `turnRate` | 2.6 | Turn in rad/s for the turn action at full tilt |
| `head` | none | A child Entity that bobs (the point a first-person camera follows) |
| `headHeight` | 1.65 | Height of the head above the feet in m |
| `crouchHeadHeight` | 1 | Height of the head while crouching in m |
| `bobAmplitude` | 0.035 | Height of the head bob in m; 0 for none |
| `bobStride` | 1.428 | Distance walked per bob cycle in m |
| `moveAction` | empty | Vector2 action: x strafes right, y walks forward |
| `lookAction` | empty | Delta action: x turns right, in radians (the mouse) |
| `turnAction` | empty | Vector2 or Axis action: x turns right at `turnRate` (a stick) |
| `jumpAction` | empty | Button action that jumps |
| `sprintAction` | empty | Button action held to run |
| `crouchAction` | empty | Button action held to crouch |

The character turns about +y: its yaw is the Transform's rotation (0 faces -z), and game code may write that
rotation to face it somewhere. Walking is relative to the yaw. Gravity, slopes and steps are the controller's:
the character walks up slopes up to `CharacterController::maxSlope` and steps up to `stepHeight`, slides down
steeper ones and is stopped by higher steps.

### Input

Each update, in Play mode, the session reads the actions named by the `...Action` fields
([Input Actions](actions.md)) and writes the runtime `CharacterMovementInput` of the Entity. An empty name
leaves that part to game code, so an AI-driven character names no actions and its module writes the input:

```cpp
illusion::CharacterMovementInput& input = world.get<illusion::CharacterMovementInput>(guard);
input.move = illusion::Vec2(0.0f, 1.0f); // walk forward
input.sprint = chasing;
input.jump = shouldJump; // cleared once used
```

`CharacterMovementInput` appears with the runtime `CharacterMovementState` (yaw, bob, head height, the last
velocity, grounded, crouching, running) in the first update after the Component is added.

### Head bob

`head` names a child of the character. While the character walks on the ground, its `LocalTransform`'s height
is set to `headHeight` (or `crouchHeadHeight` while crouching, moving there at 4 m/s) plus a sine of
`bobAmplitude` that completes a cycle every `bobStride` metres. Its rotation is left alone, so a module can tilt
the head to look up and down while the character's yaw turns it.

## Surface types

A surface type names what a surface is made of: `"concrete"`, `"grass"`, `"metal"`. Games pick sounds, decals
and effects by it.

- `Collider::surface` names the type of a collider.
- A Collider without one takes the `"surface"` of the `.material` file of the same Entity's `MeshRenderer`,
  read by the physics asset resolver (again when the file changes):

```json
{"format": "illusion.material", "version": 2, "material": {"name": "Ground"}, "surface": "grass"}
```

- Physics reports the type of what it hits: `RaycastHit::surface`, `ShapeCastHit::surface`,
  `ContactEvent::surfaceA` and `surfaceB`, `CharacterBody::groundSurface`, and
  `PhysicsWorld::surfaceOf(entity)`.

A `SurfaceType` (`illusion/core/SurfaceType.hpp`) is the hash of its name, so comparing two is cheap:

```cpp
if (hit->surface == illusion::SurfaceType::fromName("metal"))
{
    // sparks
}
```

The project lists its types in `PhysicsSettings::surfaceTypes` (`settings:/physics.json`) for editors, and
`surfaceTypeName()` finds a name there. Names are case-sensitive; the list does not limit them.

## Footsteps

`Footsteps` (in `illusion/runtime/Footsteps.hpp`) sits on the Entity of a `CharacterController`. Each step:

- plays the clip of `sounds` whose `surface` is the ground's surface type (`CharacterBody::groundSurface`), or
  the one whose `surface` is empty, as a spatial sound at the feet on the Sfx bus;
- reports an AI noise ([AI](ai.md)) at the feet, heard `walkNoise` metres away, or `runNoise` metres away when
  the character's horizontal speed is above `runSpeed`. The noise has the team of the Entity's `AiStimulus`.

| Field | Default | Meaning |
| --- | --- | --- |
| `source` | Stride | `Stride`: a step every `stride` metres walked on the ground; `AnimationEvents`: a step for each animation event named `event` |
| `stride` | 0.8 | Metres walked per step |
| `event` | footstep | The event of the animation graphs of the Entity or its children ([Animation](animation.md)) |
| `sounds` | none | Clips by surface type (at most 8); an empty `surface` is for every other surface |
| `volume` | 1 | Linear gain of the sounds |
| `walkNoise` | 7 | Distance in m at which an AI with hearing 1 hears a step; 0 is silent |
| `runNoise` | 15 | The same for a running step |
| `runSpeed` | 4.85 | Horizontal speed in m/s from which a step counts as running |

Clips are requested when the Component is first seen; a step whose clip is still loading is silent. Steps from
animation events come from the events of the last update. The runtime `FootstepsState` counts the steps and
keeps the surface of the last one.

## In the editor

The Inspector card of a `CharacterMovement` has a **Character** section with the three speeds, the capsule of the
Entity's `CharacterController` (the movement needs one) and the head's heights; the Scene view's character
overlay draws a cross at the standing and the crouching head height beside the
capsule. Tune the values with `component.set_field` while a session runs and the character follows. The
`surface` of a Collider and the `"surface"` of a material are plain fields and need no command of their own: set
them with `component.set_field` or `material.set`. The [Game clock](runtime.md#the-game-clock) pauses the
character like everything else; `game.clock` does it from an agent.

## How it works

`updateCharacterMovement()` and `updateFootsteps()` are plain functions over the World; `GameSession` calls them
once per update with the game step. Neither allocates once every Entity has its runtime state, and with
`GameSessionDesc::fixedStep` the same input gives the same motion and steps every run. The Benchmarks
`runtime/characters-move-100` and `runtime/characters-walk-100` time 100 walking characters without and with the
physics step.
