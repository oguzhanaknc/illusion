// Terrain tile streaming (docs/adr/0074-terrain.md): a 16 x 16 tile world flown over with a fake clock keeps
// exactly the tiles within the streaming distance resident (plus the ones cooling down), ranks them by
// distance, releases them after the cooldown, and does not allocate in steady state.

#include "TestSupport.hpp"

#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/Tags.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/terrain/TerrainComponents.hpp>
#include <illusion/terrain/TerrainStreaming.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <vector>

using namespace illusion;

namespace
{

constexpr u32 kTiles = 16;
constexpr f32 kTileSize = 64.0f;
constexpr f32 kDistance = 150.0f;
constexpr f64 kCooldown = 2.0;

struct StreamedWorld
{
    World world;
    Entity terrain;
    std::vector<Entity> tiles;

    StreamedWorld()
    {
        reflectCoreComponents();
        registerTerrainComponents();
        terrain = world.create(Transform{}, Terrain{.tileSize = kTileSize, .resolution = 33});
        world.get<Terrain>(terrain).streamingDistance = kDistance;
        for (u32 i = 0; i < kTiles * kTiles; ++i)
        {
            Transform at;
            at.position = Vec3(static_cast<f32>(i % kTiles) * kTileSize, 2.0f,
                               static_cast<f32>(i / kTiles) * kTileSize);
            const Entity tile =
                world.create(at, TerrainTile{AssetRef(std::format("game:/terrain/{}.terrain", i))});
            REQUIRE(setParent(world, tile, terrain).hasValue());
            tiles.push_back(tile);
        }
    }

    [[nodiscard]] const TerrainTileStreaming& state(u32 tile) const
    {
        return world.get<TerrainTileStreaming>(tiles[tile]);
    }
};

} // namespace

TEST_CASE("terrainTileDistance measures horizontally to the tile's rectangle")
{
    const Vec3 corner(10.0f, 50.0f, 20.0f);
    CHECK(terrainTileDistance(Vec3(15.0f, 500.0f, 25.0f), corner, 10.0f) == 0.0f);
    CHECK(terrainTileDistance(Vec3(0.0f, 0.0f, 25.0f), corner, 10.0f) == doctest::Approx(10.0f));
    CHECK(terrainTileDistance(Vec3(23.0f, 0.0f, 34.0f), corner, 10.0f) == doctest::Approx(5.0f));
}

TEST_CASE("a 16 x 16 tile world flown over keeps the tiles within the streaming distance resident")
{
    StreamedWorld scene;
    TerrainStreaming streaming(kCooldown);
    // Construct the views before the counter: steady updates must not allocate.
    std::vector<Vec3> views(1, Vec3(0.0f));
    std::vector<f64> leftAt(kTiles * kTiles, -1.0);
    f64 seconds = 0.0;
    u32 released = 0;
    for (u32 frame = 0; frame < 600; ++frame)
    {
        // A diagonal pass over the world and back at 60 updates per second.
        const f32 t = static_cast<f32>(frame) / 599.0f;
        const f32 along = (t < 0.5f ? t * 2.0f : 2.0f - t * 2.0f) * kTileSize * static_cast<f32>(kTiles);
        views[0] = Vec3(along, 40.0f, along * 0.7f + 100.0f);
        if (frame < 2)
        {
            streaming.update(scene.world, views, seconds);
        }
        else
        {
            test::ScopedAllocationCounter allocations;
            streaming.update(scene.world, views, seconds);
            CHECK(allocations.count() == 0);
        }
        u32 resident = 0;
        u32 inRange = 0;
        f32 lastDistance = 0.0f;
        std::vector<std::pair<u32, f32>> order;
        for (u32 i = 0; i < kTiles * kTiles; ++i)
        {
            const TerrainTileStreaming& state = scene.state(i);
            const Vec3 corner = scene.world.get<Transform>(scene.tiles[i]).position;
            const f32 distance = terrainTileDistance(views[0], corner, kTileSize);
            REQUIRE(state.distance == doctest::Approx(distance));
            CHECK(state.inRange == (distance <= kDistance));
            if (state.inRange)
            {
                leftAt[i] = -1.0;
            }
            else if (leftAt[i] < 0.0 && state.resident)
            {
                leftAt[i] = seconds;
            }
            // Resident: in range, or out of it for less than the cooldown; never resident far away for
            // longer.
            if (state.resident && !state.inRange)
            {
                CHECK(seconds - leftAt[i] < kCooldown);
                // Within what the view travels during the cooldown: about 4.2 m per update, 120 updates.
                CHECK(distance <= kDistance + 4.2f * 120.0f);
            }
            if (!state.resident)
            {
                leftAt[i] = -1.0;
                CHECK(distance > kDistance);
            }
            resident += state.resident ? 1u : 0u;
            inRange += state.inRange ? 1u : 0u;
            if (state.resident)
            {
                order.emplace_back(state.order, distance);
            }
        }
        CHECK(streaming.statistics().tiles == kTiles * kTiles);
        CHECK(streaming.statistics().resident == resident);
        CHECK(streaming.statistics().inRange == inRange);
        // A view over the world sees a disc of radius 150 m: between 9 and 36 tiles of 64 m.
        CHECK(inRange >= 9);
        CHECK(inRange <= 36);
        // Load order: ranks 0 to n - 1 by distance.
        std::sort(order.begin(), order.end());
        for (usize i = 0; i < order.size(); ++i)
        {
            CHECK(order[i].first == i);
            CHECK(order[i].second >= lastDistance);
            lastDistance = order[i].second;
        }
        released = streaming.statistics().released;
        seconds += 1.0 / 60.0;
    }
    CHECK(released > 0);
}

TEST_CASE("a tile that leaves the distance stays resident for the cooldown, then is released")
{
    StreamedWorld scene;
    TerrainStreaming streaming(kCooldown);
    const Vec3 near[] = {Vec3(10.0f, 0.0f, 10.0f)};
    const Vec3 far[] = {Vec3(15.0f * kTileSize, 0.0f, 15.0f * kTileSize)};
    streaming.update(scene.world, near, 0.0);
    CHECK(scene.state(0).resident);
    CHECK(scene.state(0).order == 0);
    // Tiles never in range are not resident, however recent.
    CHECK_FALSE(scene.state(kTiles * kTiles - 1).resident);

    streaming.update(scene.world, far, 10.0);
    CHECK_FALSE(scene.state(0).inRange);
    CHECK(scene.state(0).resident);
    CHECK(scene.state(kTiles * kTiles - 1).resident);
    streaming.update(scene.world, far, 10.0 + kCooldown - 0.01);
    CHECK(scene.state(0).resident);
    CHECK(terrainTileResident(scene.world, scene.tiles[0]));
    const u32 before = streaming.statistics().released;
    streaming.update(scene.world, far, 10.0 + kCooldown);
    CHECK_FALSE(scene.state(0).resident);
    CHECK_FALSE(terrainTileResident(scene.world, scene.tiles[0]));
    CHECK(streaming.statistics().released > before);
    // Coming back makes it resident at once.
    streaming.update(scene.world, near, 20.0);
    CHECK(scene.state(0).resident);
}

TEST_CASE("terrain streaming needs a view, a streaming distance and active tiles")
{
    StreamedWorld scene;
    TerrainStreaming streaming;
    CHECK(streaming.cooldown() == kTerrainStreamingCooldown);

    // Without views no tile is in range.
    streaming.update(scene.world, {}, 0.0);
    CHECK(streaming.statistics().resident == 0);
    CHECK(scene.state(0).distance == std::numeric_limits<f32>::max());

    // Inactive tiles keep their state and are not counted.
    scene.world.emplace<Inactive>(scene.tiles[1]);
    const Vec3 views[] = {Vec3(0.0f)};
    streaming.update(scene.world, views, 1.0);
    CHECK(streaming.statistics().tiles == kTiles * kTiles - 1);
    CHECK_FALSE(scene.state(1).resident);

    // A Terrain that stops streaming takes the state from its tiles: they are resident again.
    scene.world.get<Terrain>(scene.terrain).streamingDistance = 0.0f;
    streaming.update(scene.world, views, 2.0);
    CHECK_FALSE(scene.world.has<TerrainTileStreaming>(scene.tiles[0]));
    CHECK(terrainTileResident(scene.world, scene.tiles[0]));
    CHECK(streaming.statistics().tiles == 0);

    // A tile without a Terrain parent is never streamed.
    const Entity loose = scene.world.create(Transform{}, TerrainTile{});
    scene.world.get<Terrain>(scene.terrain).streamingDistance = kDistance;
    streaming.update(scene.world, views, 3.0);
    CHECK_FALSE(scene.world.has<TerrainTileStreaming>(loose));
    CHECK(scene.world.has<TerrainTileStreaming>(scene.tiles[0]));
}
