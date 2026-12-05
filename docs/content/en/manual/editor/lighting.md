# Lighting: probes and irradiance volumes

The **Lighting** window (menu **Window > Lighting**) lists the [reflection probes](../reflection-probes.md) and
[irradiance volumes](../irradiance-volumes.md) of the scene and bakes them into `.probes` files (ADR 0073). Every
button runs an [Editor command](../../reference/editor-commands.md), so an AI agent bakes with the same API.

## The window

Each row is one `ReflectionProbe` or `IrradianceVolume` Entity, with the state of its baked data:

| State | Meaning |
| --- | --- |
| Not baked | The Component's `data` is empty; the renderer captures a reflection probe itself and a volume lights nothing. |
| Baked | `data` names a `.probes` file that decodes and matches the box and the probe counts. |
| Out of date | The probe or its box changed after the bake. |
| File missing | `data` names a file that does not exist. |
| Invalid file | The file does not decode (damaged, or of the wrong kind). |

Clicking a row selects the Entity; the row's button bakes only that probe. **Bake all probes** bakes every active
probe and volume, **Capture reflection probes again** (`probe.refresh`) makes the viewports capture the reflection
probes again after you changed the scene, and **Clear** empties the baked data of every probe and deletes its
file. Baking needs the editor window's GPU and a project, and is refused while a Play session runs.

## Gizmos and debug views

A selected probe draws its box in the Scene view, with a dimmer box inside it where the blend distance begins; a
selected volume also draws a cross at each of its probes. The **Probes** item of the Visualisers menu hides them.
The Shading menu has two debug views: **Reflection probes** shows how many probes cover each pixel (grey for none,
green for one, yellow for two, red for more), and **Irradiance probes** shows the volume light along the surface
normal (magenta where no volume covers it).

## Baking with commands

`probe.list` reports every probe with its state. `probe.bake` is an async command: the editor captures the scene
in its viewport (the reflection probes first, then the volumes, `bounces` passes each), then writes the files and
sets the Components' `data`; baking is not undoable. Without a `path`, a probe keeps its current file or gets
`assets:/probes/<scene>/<entity id>.probes`.

```json
{"method": "probe.bake", "params": {"entity": "/Hall", "kind": "Reflection", "bounces": 2, "path": "assets:/probes/hall.probes"}}
```

```json
{"method": "probe.list", "params": {"kind": "Irradiance"}}
```

`probe.clear` empties the `data` of a probe (or all of them) and, with `deleteFiles`, deletes the files nothing
else uses. `probe.refresh` takes an optional `entity` and returns how many probes the viewports capture again.
