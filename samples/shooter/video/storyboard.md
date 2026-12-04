# Shooter tutorial video: storyboard

Length: 2:50 at most. Both narrations (`script.en.md`, `script.tr.md`) follow these shots and timings; each
shot's text is written to be read in its time at a calm pace (about 140 words a minute in English, 110 in
Turkish). Footage comes from the engine itself: fixed-step player runs (`--fixed-step --frames --screenshot`
per frame, then encoded) and editor transcripts (`tools/editor/illusion_rpc.py`), so every shot can be taken
again after a change.

| # | Time | Shot | Footage | Source |
| --- | --- | --- | --- | --- |
| 1 | 0:00–0:12 | Cold open: the outpost at sunset, the camera follows the operator through the gate, a burst at a soldier | Player, outpost, autoplay track | `TestShooter` owner autopilot |
| 2 | 0:12–0:25 | Title card over the facility at night: "illusion — building a shooter" | Player, facility, slow dolly | camera dolly path |
| 3 | 0:25–0:45 | An empty project; the agent replays `build.jsonl` and the scene fills command by command | Editor, Scene view, sped up 4x | `editor.batch` of `build.jsonl` |
| 4 | 0:45–1:05 | Importing a Mixamo FBX: the character appears, the rig maps as humanoid, a clip plays on it | Editor, Assets panel, Animator Inspector | `animation.rig`, Play |
| 5 | 1:05–1:25 | Soldiers: the behaviour tree in the Inspector, the navmesh overlay, a soldier flanking | Editor overlay, then Play | `nav.*`, behaviour tree view |
| 6 | 1:25–1:45 | Weapons and hit volumes: slow motion hit on a capsule, damage numbers, decals and sparks | Player, range, fixed step at 1/4 speed | range burst golden scene |
| 7 | 1:45–2:05 | UI: main menu, rebinding a key with "press a key", a save slot with its picture | Player, menu | UI tests' click path |
| 8 | 2:05–2:25 | Look and speed: fog, light shafts, the frame-time overlay above 120 fps | Player, outpost then facility, `--frame-stats` | SHOOTER-7b benchmark |
| 9 | 2:25–2:40 | Export: `export.build`, the packed game starts on its own | Editor Export window, then the exported player | `export.build` |
| 10 | 2:40–2:50 | Outro over the outpost: repository and documentation addresses | Player, wide shot | — |

Music: the game's own `explore` section under shots 1–3 and 9–10, `combat` under 5–6, low under the voice.
