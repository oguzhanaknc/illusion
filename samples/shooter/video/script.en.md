# Shooter tutorial video: English narration

One paragraph per shot of `storyboard.md`; read each within its time.

**1 (0:00–0:12)** This is a third-person shooter made with illusion, a C++ game engine, from an empty project
to the game you see.

**2 (0:12–0:25)** In under three minutes: how the levels, characters, soldiers, interface and export were
built.

**3 (0:25–0:45)** Every scene is a list of editor commands. The same commands that people use in the editor
are open to AI agents, so the whole level is rebuilt from one file, one command at a time, and it comes out
the same every time.

**4 (0:45–1:05)** Characters come straight from Mixamo. Drop in the FBX file; illusion converts its units and
axes, maps the skeleton as a humanoid, and plays any Mixamo animation on it, even on a different character.

**5 (1:05–1:25)** Soldiers think with behaviour trees. They see and hear the player, move on a navigation mesh
baked from the level, take cover and flank.

**6 (1:25–1:45)** Every shot is a ray against the skeleton's own hit volumes, so a hit to the head counts as a
hit to the head. Sparks, smoke and bullet holes come from the particle and decal systems.

**7 (1:45–2:05)** The interface is built with the engine's game UI: menus, settings, rebinding any key or
button, and save slots with a picture of the moment you saved.

**8 (2:05–2:25)** Fog, light shafts, auto exposure and colour grading set each level's mood, and the game stays
above a hundred and twenty frames per second.

**9 (2:25–2:40)** One command exports the game: packed assets, no editor code, ready for Windows, macOS and
Linux.

**10 (2:40–2:50)** The full walkthrough is in the documentation. Thanks for watching.
