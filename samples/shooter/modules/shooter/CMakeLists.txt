# The game module of the shooter: the player, its weapons, the enemies, the friendly NPC and the missions
# (ADR 0069).
illusion_add_module(shooter SHARED
    SOURCES shooter.cpp Player.cpp Weapons.cpp Damage.cpp Enemies.cpp Combat.cpp Soldiers.cpp Mechs.cpp
            Creatures.cpp Dialogue.cpp Npc.cpp Missions.cpp MissionRun.cpp Mapping.cpp Ui.cpp UiRules.cpp Effects.cpp
    USES physics animation camera input runtime ai nav ui save render audio particles)
