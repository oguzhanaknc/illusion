# illusion::runtime — the game runtime around the engine libraries: GameSession (one running game, shared by
# the editor's Play mode and the player; ADR 0042), the game's string tables (loadGameLocalization), the
# project and user settings and the host's SceneService (SceneLoaderService) and SettingsService
# (UserSettingsService). Saved games come from illusion::save.

add_library(illusion_runtime STATIC
    src/Footsteps.cpp
    src/GameLocalization.cpp
    src/GameSession.cpp
    src/PlayerSpawn.cpp
    src/PhysicsCameraCollision.cpp
    src/ProjectSettings.cpp
    src/SceneLoaderService.cpp
    src/UserSettings.cpp)
add_library(illusion::runtime ALIAS illusion_runtime)

target_include_directories(illusion_runtime PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)

target_link_libraries(illusion_runtime
    PUBLIC illusion::core illusion::platform illusion::input illusion::physics illusion::audio illusion::particles
        illusion::ai illusion::animation illusion::camera illusion::nav illusion::render illusion::ui illusion::text
        illusion::modules illusion::store_api illusion::save)

illusion_configure_target(illusion_runtime)

# illusion::runtime_api — the SceneService and SettingsService interfaces, for game modules: no code, so a
# shared module gets no copy of the library (illusion_add_module(... USES runtime), ADR 0041). SettingsService
# names AudioBus and RenderQuality, so it brings the audio and render headers.
add_library(illusion_runtime_api INTERFACE)
add_library(illusion::runtime_api ALIAS illusion_runtime_api)
target_include_directories(illusion_runtime_api INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(illusion_runtime_api INTERFACE illusion::core illusion::audio_api illusion::render_api)
