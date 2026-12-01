# 0069. The shooter demo: game code in its module, placeholder assets in the repository, real packs fetched, verified by scripted play

- Status: Proposed
- Date: 2026-12-01

## Context

SHOOTER (ROADMAP) is a playable third-person shooter in `samples/shooter`, built only from engine features
and game-module code and exported with `export.build`. It is the first sample large enough to show whether
the engine holds up: two missions, a player with weapons, three kinds of enemies, a full menu flow, effects
and audio. It must also stay testable in CI like everything else, and it must not put third-party art into
the repository.

What exists and shapes the design: every engine milestone up to PLAY (animation graphs, IK, ragdolls,
navigation and behaviour trees, virtual cameras, decals, cinematic post, game clock, loading, settings,
character movement, footsteps, world-space UI, music); the tech demo's pattern of a generated scene
(`make_scene.py` replayed through the editor), generated placeholder assets (`make_assets.py`) and real CC0
assets fetched by the shared `tools/fetch_assets.py` from a pinned manifest into a cache outside the
repository, with a local override folder; `TestTechDemo.cpp`, which runs the module on the scene with fixed
steps and checks what happens.

## Decision

- **Where code lives.** Gameplay is game-module code in `samples/shooter/modules/shooter`, split by system
  (player, weapons, damage, enemies, missions, UI flow, effects); it uses only the scripting API. Anything a
  second game would need again (a feature the engine lacks, not a rule of this game) is not written in the
  module: it becomes a ROADMAP item and an engine package first, then the module uses it. Data that
  designers tune (weapons, enemy stats, missions, objectives, dialogue) lives in JSON files under
  `assets/data/` read by the module, so agents can edit it without recompiling.
- **Assets.** The repository holds generated placeholder assets (`tools/make_assets.py`: rigged block
  characters with the clips the graphs need, weapons, props, a greybox of both levels, sounds), so the game
  is complete and testable without any download. Real art comes from CC0 packs listed in
  `assets/manifest.json` (URL, size, SHA-256, licence) and fetched by `tools/fetch_assets.py` on the owner's
  machine, or from the owner's own packs in the override folder; a mapping file names which fetched asset
  replaces which placeholder. Nothing fetched is ever committed, and CI uses the placeholders.
- **Levels** are built like the tech demo: `tools/make_scene.py` writes a build transcript replayed through
  the editor, so every scene is reproducible and diffable; navmeshes are baked by `nav.bake` in the
  transcript.
- **Verification.** `TestShooter.cpp` runs each mission headless with fixed steps and a scripted input
  track (`assets/data/autoplay/*.json`: move, aim, fire, at frames) and checks outcomes: objectives
  complete, enemies react and die, checkpoints save and load, the mission ends; the same run twice gives the
  same result. A smoke test exports the game and starts the player for a few frames. Screenshots of key
  moments are GPU goldens on lavapipe with the placeholders.
- **Order.** Player and weapons first, then enemies, then missions, then UI flow, then presentation, so
  every package is playable and tested on its own.

## Consequences

- The demo always builds and runs in CI without network access or third-party art; the owner sees the real
  look by fetching packs, and the placeholder path keeps tests deterministic.
- Missing engine features surface as engine packages instead of game hacks; this can pause SHOOTER while an
  engine package lands.
- Tuning data in JSON makes balancing an agent task without C++ changes.
- Choosing and pinning the CC0 packs needs the owner's approval of each source before anything is
  downloaded.
