# Play Mode

Play mode runs the game inside the editor. **Play** copies the edited scene into a separate play World and
runs a [GameSession](../runtime.md) on it: game modules, input, physics and audio. **Stop** throws the play
World away, so the edited scene is exactly as it was before Play, whatever the game did (ADR 0042). Every part
of it is an [Editor command](../../reference/editor-commands.md), so an AI agent starts, steps and inspects
the game with the same API.

![Play mode paused after 90 fixed steps: the Game view and the orange play tint](../../images/editor/play-mode.png)

## Starting and stopping

| Key | Command | What it does |
| --- | --- | --- |
| **F5** | `play.start` | Copies the scene and starts the game. |
| **Shift+F5** | `play.start` with `"mode": "simulate"` | Physics only: bodies fall and collide, no game code or input runs. |
| **F6** | `play.pause` | Pauses; a paused game advances only through steps. |
| **F7** | `play.step` | Advances by fixed physics steps (default one). |
| | `play.stop` | Destroys the play World and returns to editing. |
| | `play.status` | Says whether a session runs: `stopped`, `playing` or `paused`, with its steps and game time. |

The copy is made in memory, without saving the scene, and keeps the entity ids. The game reads the project
settings (`settings:/physics.json`, `settings:/input.json`, ...) when it starts; edit them with
`project.settings_set`. `play.set_time_scale` slows the game down (0.5) or freezes it (0); it stays set for
later sessions and does not change `play.step`.

Pass `"fixedStep": true` to `play.start` for repeatable runs: every frame then advances exactly one physics
step, and entities that the game creates get ids from `seed`, so the same scene, input and seed always give
the same World. Audio clips and the models of mesh colliders load in the background; with `fixedStep`, and for every
`play.step`, the game waits for them, so they arrive at the same step on every run.

```json
{"method": "play.start", "params": {"mode": "play", "fixedStep": true, "seed": 7}}
```

The toolbar's Play controls follow the session: while it runs, **Play** turns into **Stop** (F5 and Shift+F5
stop it too), **Pause** stays pressed while paused and resumes on the next click, and **Pause** and **Step**
are off while nothing plays. The status bar says **Playing** or **Paused**, and the panels take the theme's
play tint (the `playModeTint` preference) so a running game is never mistaken for the edited scene; changes
made now disappear with Stop.

Before the copy, `play.start` writes an [autosave](projects.md) of an unsaved scene (when autosave is on), so
game code that crashes the editor loses nothing.

## The Game view

While a session runs, every viewport shows the play World: the Game view through the scene's main Camera, the
Scene views through their editor cameras. `viewport.pick`, `viewport.sample`, `viewport.screenshot` and the
other viewport commands read what the game shows, and the entities they report are the play World's (a
viewport command with `"world": "edit"` fails while playing).

The Game view also draws the scene's game UI outside Play mode, so you see a UI while you build it; in Play
mode the UI takes the pointer and the keyboard (see [Game UI](../ui.md)).

The Game view renders at the game's render scale and draws its quality and post effects, which a module may
change through `SettingsService`; the window settings a module changes are recorded but do not resize the
editor, and nothing is saved (see [Runtime settings](../runtime.md#runtime-settings)).

Click the Game view to give the game the keyboard and mouse: the cursor hides and moves without bounds, keys
and buttons reach the game's input actions, and editor shortcuts wait. **Shift+F1** takes them back (the game
sees every held key released); Pause and Stop do too. Agents send input with `input.inject` whether or not
the window has captured it.

A game that gives the cursor back (`InputService::setCursorCaptured(false)` in its menus) gets a visible
cursor in the Game view while the view still has the keyboard; when it asks again, the next click captures it
([Cursor capture](../runtime.md#cursor-capture)).

With **Maximize on Play** (the button in the Game view's toolbar, or the `maximizeOnPlay` preference) the Game
view fills the window while playing and the other panels come back with Stop.

## Editing while playing

While a session runs, the entity, component, transform, hierarchy and clipboard commands act on the play
World. Their changes apply at once (a changed `RigidBody` or `Collider` rebuilds the body, a new `AudioSource`
clip restarts the sound) but they are not undoable and disappear with Stop. Add `"world": "edit"` to the params
to change the edited scene instead, as an undoable step:

```json
{"method": "entity.rename", "params": {"entity": "/Light", "name": "Sun", "world": "edit"}}
```

Commands that only make sense on the edited scene (`scene.save`, `history.undo`, asset and material commands)
always act on it. The selection holds entity ids, so it names the same entities in both Worlds.

To keep values found while playing, copy them to the edited scene with `play.keep_changes` before Stop. It
copies the saved Components of the named entities (or only the listed ones) as one undo step; entities that
the game created are skipped with a warning.

```json
{"method": "play.keep_changes", "params": {"entities": ["/Player"], "components": ["illusion.Transform"]}}
```

## The game's clock, scenes and settings

Three commands of the category Game act on the running game itself, as its modules would through the scripting
API, and need a session in mode `play`: `game.clock` pauses and slows the game's clock (the pause menu's pause,
not `play.pause`), `game.load_scene` changes the running scene and waits until the new one is ready, and
`game.settings` reads and changes the runtime settings (quality, render scale, volumes, window values). None is
undoable or saved; they end with Stop. A game that pauses itself shows in `game.clock`, and the Inspector shows
what the game's Components put on screen (see [Scene editing](scene-editing.md#custom-drawers-and-inline-validation)).

## Testing a game from an agent

An agent drives the running game with three commands:

| Command | What it does |
| --- | --- |
| `input.inject` | Presses or releases keys and mouse buttons, or moves the cursor, as the player would. The game sees it on its next update. |
| `input.read` | Returns the state of the game's input actions: held, pressed, released and value. |
| `play.run_until` | Steps the game until an entity exists, is gone, or a Component value equals a given value, or until `maxSteps`. |

```json
{"method": "input.inject", "params": {"keys": [{"key": "Space", "down": true}]}}
{"method": "play.step", "params": {"steps": 1}}
{"method": "play.run_until", "params": {"maxSteps": 600, "entity": "Board", "component": "game.Score", "field": "/lines", "equals": 1}}
```

## Physics and audio

Two windows of the Window menu look into the running game:

- **Physics** counts its bodies, characters and joints, the contacts of the last physics step and the steps
  so far. **Show collision shapes** draws the colliders, characters and joints of every entity in the Scene
  view, also while stopped.
- **Audio Mixer** sets the master volume and each bus's volume, and pauses buses, for this session only:
  the project's [audio settings](projects.md#the-project-settings-panel) keep theirs, and the next session
  starts from them. Below the mixer it counts active, dropped and stolen voices and the loaded clips.

`play.diagnostics` returns the same numbers (`running` is false when stopped); `play.set_mix` changes the
mixer of the running session:

```json
{"bus": "music", "volume": 0.5, "paused": false}
```

## Saved games

A game that uses `SaveService` saves into `cache:/saves` of the project while it runs in Play mode; the slots stay
there across sessions and are not part of an export. `saves.list`, `saves.write`, `saves.load` and
`saves.remove` work on them from the editor or an agent (see [Saved games](../saved-games.md#editor-commands)).
A load changes the play World only, so stopping the session leaves the edited scene as it was.

## Input actions

The input actions asset (a `.input` file, see [Input actions](../actions.md)) lists the game's actions and
their default bindings. The `input.*` asset commands edit it as undoable file changes:

| Command | What it does |
| --- | --- |
| `input.actions` | Lists the actions with their types and bindings. |
| `input.action_define` | Adds an action (creating the file) or replaces its type and bindings. |
| `input.action_remove` | Removes an action. |
| `input.action_rename` | Renames an action. |
| `input.bind`, `input.unbind` | Adds or removes one binding. |

Point the project at the asset with `project.settings_set` on `illusion.InputSettings` (`actions`).

The **Input Actions** window (Window → Input Actions) edits an asset in the editor. It opens the project's
first `.input` asset (or `assets:/input/game.input`, created with the first action) and lists its actions
with their types and bindings:

- **Add binding** captures the next key press as `Key.<name>`, or takes a typed binding such as
  `Gamepad.South`, `Axis.LeftX` or `Stick.Left`; Esc cancels.
- Clicking a binding removes it, and the bin removes the action.
- The row at the bottom adds an action with a name and a type (Button, Axis, Vector2 or Delta).

Every change is one of the commands above and one undo step.

## Gamepads

The editor reads the connected gamepads (Xbox, DualSense, DualShock 4 and others) over USB or Bluetooth, and
Play mode gives the game the same ones. The **Gamepad Tester** window (Window → Gamepad Tester) shows one live:

- On the left, what the gamepad reads: held buttons, both sticks, the triggers, touchpad fingers and, while
  they are on, the gyroscope and accelerometer.
- On the right, what it can be sent: two-motor rumble (and the trigger motors on Xbox One / Series), the light
  colour, DualSense adaptive trigger effects (resistance, weapon, vibration) and the motion sensors on or off.

Only the controls the gamepad supports appear. Every output is a command, so an agent can test a gamepad too:

| Command | What it does |
| --- | --- |
| `gamepad.list` | Lists the connected gamepads with their model, features, held buttons, axes, touchpad and motion sensors. |
| `gamepad.rumble` | Rumbles the motors (`low`, `high`) and/or the trigger motors (`left`, `right`) for `durationMs`. |
| `gamepad.set_led` | Sets the light colour (each channel 0 to 1). |
| `gamepad.set_trigger_effect` | Applies a DualSense effect to the left or right trigger. |
| `gamepad.set_motion` | Turns the gyroscope and accelerometer on or off. |

Without `gamepad`, the commands use the first connected gamepad. A command that asks for a feature the gamepad
lacks fails with `unsupported`. A headless editor reads no gamepads.

```json
{"method": "gamepad.set_trigger_effect", "params": {"trigger": "right", "mode": "weapon", "start": 0.3, "end": 0.6}}
```

## Game modules

`module.load` loads a game module from its shared library and starts it on a running session, `module.unload`
stops and unloads it, and `module.list` lists the loaded modules. A module that cannot load fails with code
1302 and the loader's reason (see [Modules](../modules.md)). [Project Modules](project-modules.md) builds
the project's own modules and loads them.
