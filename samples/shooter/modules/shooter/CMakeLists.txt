# The game module of the shooter: the player, its cameras and its weapons (ADR 0069).
illusion_add_module(shooter SHARED
    SOURCES shooter.cpp Player.cpp Weapons.cpp Damage.cpp Enemies.cpp Combat.cpp Soldiers.cpp
    USES physics animation camera input runtime ai nav)
