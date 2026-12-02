# 0012. Action mapping with a text binding format and stable glyph identifiers

- Status: Accepted
- Date: 2026-10-11

## Context

Games must support keyboard/mouse and several controller families, let players rebind every action,
remember those choices, and show the correct button symbols. Hard-coding device checks in gameplay
code makes all of this impossible to add later.

## Decision

- Gameplay reads named actions (`Button`, `Axis`, `Vector2`) from `InputActions`, never devices.
- A binding is a small value type (`InputBinding`): key, mouse button, gamepad button, gamepad axis with a
  signed scale, a whole stick, or a four-key vector. When several bindings are active, the strongest
  value wins; button actions use a 0.5 threshold for analog inputs and also detect sub-frame taps.
- Actions are defined in code; only bindings are persisted, in a human-readable line format
  (`Jump = Key.Space, Gamepad.South`). Unknown actions and malformed bindings are skipped and
  reported instead of failing.
- Rebinding uses `BindingCapture`, which ignores inputs held when capture starts.
- Glyphs are stable string identifiers (`xbox_a`, `ps_cross`, `switch_b`, `key_space`) plus English
  labels, chosen by the controller family of the last used device. UI art is mapped to these ids by the
  game.
- `InputActions` is per player; local multiplayer uses one instance per player with that player's
  gamepad.

## Consequences

- Binding names in saved files depend on `keyName()`, `gamepadButtonName()` and `gamepadAxisName()`,
  which are therefore part of the stable API.
- Localized labels are a UI concern; the engine only supplies identifiers and English fallbacks.
- Action evaluation is linear in bindings per action; fine for the dozens of actions games use.

## Addendum: SHOOTER-6a, rebinding and saved bindings for game modules

- Modules rebind through `InputService`: `beginCapture(action, slot, devices, cancel)` starts the existing
  `BindingCapture` in the host's adapter (`InputActionsService`), which the host feeds with the raw keyboard,
  mouse and gamepad states after the action update (`updateCapture()`). `pollCapture()` reports `Waiting`,
  then `Bound` (the binding is already in the slot) or `Cancelled` once; `cancelCapture()` drops it. The
  device filter is the capture's (`KeyboardMouse`, `Gamepad` or `Any`); the cancel inputs (keys, mouse and
  gamepad buttons, up to four) are read on every device, so Escape cancels a gamepad capture.
- While a capture waits, and until the input that ended it is released, the session gives no action and no UI
  pointer any input. Otherwise the press that becomes the binding would also submit the focused menu button
  and start the capture again.
- `bindingLabel()` and `bindingGlyph()` copy the localized label and the glyph id of a binding into a caller
  buffer, since the glyph functions are host code a shared module cannot link.
- Bindings persist in the existing text format (`InputActions::serialize()`): `saveBindings()` writes them
  with `VirtualFileSystem::writeFileAtomic()` (a temporary file renamed over the old one), on request only,
  to `user:/input/bindings.txt` in the player and `cache:/input/bindings.txt` in Play mode
  (`GameSessionDesc::bindingsFile`). `GameSession::start()` reads the file once, after the modules' start
  so that the actions they add are defaults the file may name; the bindings of that moment are what
  `resetBindings()` restores. The file applies all or nothing: one that cannot be read, is damaged or names
  an action or binding that does not exist is ignored with a warning, and the defaults stay.
