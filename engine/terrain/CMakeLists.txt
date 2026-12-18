# illusion::terrain — terrain (ADR 0074): the saved Terrain and TerrainTile Components, CDLOD node selection,
# height sampling and tile streaming over the `.terrain` tiles of illusion::assets. GPU-free and physics-free:
# the renderer draws the nodes, the physics resolver cooks the height fields.

add_library(illusion_terrain STATIC
    src/TerrainComponents.cpp
    src/TerrainLod.cpp
    src/TerrainSampling.cpp
    src/TerrainStreaming.cpp)
add_library(illusion::terrain ALIAS illusion_terrain)

target_include_directories(illusion_terrain PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(illusion_terrain PUBLIC illusion::core illusion::assets)

illusion_configure_target(illusion_terrain)
