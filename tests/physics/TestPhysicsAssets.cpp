#include "assets/AssetTestProject.hpp"
#include "physics/PhysicsTestSupport.hpp"

#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/assets/TerrainData.hpp>
#include <illusion/core/AssetRef.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/physics/PhysicsAssetResolver.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/terrain/TerrainComponents.hpp>
#include <illusion/terrain/TerrainStreaming.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <numbers>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace illusion;
using namespace illusion::test;

namespace
{

Collider meshCollider(ColliderShape shape, std::string_view asset)
{
    Collider collider;
    collider.shape = shape;
    collider.mesh = AssetRef(asset);
    return collider;
}

} // namespace

TEST_CASE("mesh and hull colliders from assets collide after a scene reload")
{
    reflectCoreComponents();
    reflectPhysicsComponents();
    AssetProject project;
    JobSystem jobs(JobSystemDesc{2, 256});
    AssetStreamer streamer(project.files, jobs);

    std::string json;
    {
        World source;
        // Ground: the glTF quad (2 x 2, facing +z) turned to face up and scaled to 20 x 20.
        Transform ground;
        ground.rotation = glm::angleAxis(-std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        ground.scale = Vec3(10.0f);
        source.create(ground, body(MotionType::Static),
                      meshCollider(ColliderShape::Mesh, "game:/binary.glb#mesh/0"));
        // A falling box: the convex hull of the built-in cube (1 x 1 x 1).
        source.create(at(Vec3(0.0f, 3.0f, 0.0f)), body(MotionType::Dynamic),
                      meshCollider(ColliderShape::ConvexHull, "builtin:/mesh/cube"));
        assignMissingGuids(source);
        const SceneSaveResult saved = saveScene(source);
        REQUIRE(saved.ok());
        CHECK(saved.json.find("\"mesh\": \"game:/binary.glb#mesh/0\"") != std::string::npos);
        json = saved.json;
    }

    World world;
    const SceneLoadResult loaded = loadScene(world, json);
    REQUIRE(loaded.ok());
    Entity box;
    world.query<const RigidBody>().each([&](Entity entity, const RigidBody& rigidBody) {
        if (rigidBody.motionType == MotionType::Dynamic)
        {
            box = entity;
        }
    });
    REQUIRE_FALSE(box.isNull());

    PhysicsWorld physics(world, jobs);
    PhysicsAssetResolver colliders(physics, streamer);
    physics.update(kStep);
    CHECK(physics.bodyCount() == 0); // waiting for the cooked geometry

    colliders.waitIdle();
    CHECK(colliders.statistics().geometries == 2);
    CHECK(colliders.statistics().pending == 0);
    CHECK(colliders.statistics().failures == 0);
    for (int step = 0; step < 180; ++step)
    {
        colliders.update();
        physics.update(kStep);
    }
    CHECK(physics.bodyCount() == 2);
    CHECK(world.get<Transform>(box).position.y == doctest::Approx(0.5).epsilon(0.02));
}

TEST_CASE("mesh colliders of a model with levels of detail use its full-detail triangles only")
{
    reflectCoreComponents();
    reflectPhysicsComponents();
    AssetProject project;
    writeSphereGltf(project.files, "game:/sphere.gltf"); // 4096 triangles: imports with levels of detail
    JobSystem jobs(JobSystemDesc{2, 256});
    AssetStreamer streamer(project.files, jobs);

    World world;
    world.create(Transform{}, body(MotionType::Static),
                 meshCollider(ColliderShape::Mesh, "game:/sphere.gltf#mesh/0"));
    PhysicsWorld physics(world, jobs);
    PhysicsAssetResolver colliders(physics, streamer);
    physics.update(kStep);
    colliders.waitIdle();
    colliders.update();
    CHECK(colliders.statistics().geometries == 1);
    CHECK(colliders.statistics().failures == 0);
    CHECK(colliders.statistics().triangles == makeSphere(1.0f, 64, 32).indices.size() / 3);
}

TEST_CASE("colliders share cooked geometry and rebuild when their asset changes")
{
    reflectPhysicsComponents();
    AssetProject project;
    JobSystem jobs(JobSystemDesc{2, 256});
    AssetStreamer streamer(project.files, jobs);
    World world;
    PhysicsWorld physics(world, jobs);
    PhysicsAssetResolver colliders(physics, streamer);
    createGround(world);
    const Entity first = world.create(at(Vec3(-2.0f, 1.0f, 0.0f)), body(MotionType::Dynamic),
                                      meshCollider(ColliderShape::ConvexHull, "builtin:/mesh/sphere"));
    world.create(at(Vec3(2.0f, 1.0f, 0.0f)), body(MotionType::Dynamic),
                 meshCollider(ColliderShape::ConvexHull, "builtin:/mesh/sphere"));
    const Entity missing = world.create(at(Vec3(0.0f, 1.0f, 4.0f)), body(MotionType::Static),
                                        meshCollider(ColliderShape::Mesh, "game:/missing.glb#mesh/0"));
    colliders.waitIdle();
    physics.update(kStep);
    CHECK(colliders.statistics().geometries == 1); // shared by both spheres
    CHECK(colliders.statistics().failures == 1);
    CHECK(physics.bodyCount() == 3); // the missing mesh gets no body
    CHECK_FALSE(world.get<Collider>(missing).geometry.valid());

    // A new asset is cooked and the body rebuilt with it.
    const PhysicsMeshHandle sphere = world.get<Collider>(first).geometry;
    world.get<Collider>(first).mesh = AssetRef("builtin:/mesh/cylinder");
    colliders.waitIdle();
    physics.update(kStep);
    CHECK(colliders.statistics().geometries == 2);
    CHECK(world.get<Collider>(first).geometry != sphere);
    CHECK(physics.bodyCount() == 3);
}

TEST_CASE("collision geometry is cooked again when its model file is reloaded")
{
    reflectPhysicsComponents();
    AssetProject project;
    JobSystem jobs(JobSystemDesc{2, 256});
    AssetStreamer streamer(project.files, jobs);
    World world;
    PhysicsWorld physics(world, jobs);
    PhysicsAssetResolver colliders(physics, streamer);
    const Entity ground = world.create(Transform{}, body(MotionType::Static),
                                       meshCollider(ColliderShape::Mesh, "game:/binary.glb#mesh/0"));
    const Entity box = world.create(at(Vec3(0.0f, 3.0f, 0.0f)), body(MotionType::Dynamic),
                                    meshCollider(ColliderShape::ConvexHull, "builtin:/mesh/cube"));
    colliders.waitIdle();
    physics.update(kStep);
    REQUIRE(physics.bodyCount() == 2);
    const PhysicsMeshHandle before = world.get<Collider>(ground).geometry;
    const PhysicsMeshHandle cube = world.get<Collider>(box).geometry;
    REQUIRE(before.valid());

    // Another file, or a built-in mesh's mount, reloads nothing.
    CHECK(streamer.reload("game:/embedded.gltf"));
    colliders.waitIdle();
    CHECK(colliders.statistics().reloads == 0);

    CHECK(streamer.reload("game:/binary.glb"));
    colliders.update(); // starts the reload; the Collider keeps its geometry meanwhile
    CHECK(world.get<Collider>(ground).geometry == before);
    colliders.waitIdle();
    physics.update(kStep);
    CHECK(colliders.statistics().reloads == 1);
    CHECK(colliders.statistics().geometries == 2); // replaced, not added
    CHECK(world.get<Collider>(ground).geometry.valid());
    CHECK(world.get<Collider>(ground).geometry != before);
    CHECK(world.get<Collider>(box).geometry == cube);
    CHECK(physics.bodyCount() == 2);

    // A reload that fails keeps the geometry.
    const PhysicsMeshHandle reloaded = world.get<Collider>(ground).geometry;
    const std::string_view garbage = "not a model";
    REQUIRE(project.files.writeFile("game:/binary.glb", std::as_bytes(std::span(garbage))) ==
            FileError::None);
    CHECK(streamer.reload("game:/binary.glb"));
    colliders.waitIdle();
    physics.update(kStep);
    CHECK(colliders.statistics().reloads == 2);
    CHECK(colliders.statistics().failures == 1);
    CHECK(world.get<Collider>(ground).geometry == reloaded);
    CHECK(physics.bodyCount() == 2);
}

TEST_CASE("a height field holds bodies on its triangles with its first sample at the body's origin")
{
    PhysicsFixture fixture;
    // 9 x 9 samples 2 m apart rising 0.25 m per metre along +X.
    std::vector<f32> heights(81);
    for (u32 z = 0; z < 9; ++z)
    {
        for (u32 x = 0; x < 9; ++x)
        {
            heights[z * 9u + x] = 0.5f * static_cast<f32>(x);
        }
    }
    const PhysicsMeshHandle field = fixture.physics.createHeightField(heights, 9, 2.0f);
    REQUIRE(field.valid());
    Collider collider;
    collider.shape = ColliderShape::HeightField;
    collider.geometry = field;
    fixture.world.create(at(Vec3(-8.0f, 1.0f, -8.0f)), body(MotionType::Static), collider);
    const Entity crate =
        fixture.world.create(at(Vec3(2.0f, 6.0f, 0.0f)), body(MotionType::Dynamic), box(Vec3(0.5f)));
    simulate(fixture.physics, 2.0);
    // The ground is 1 + 0.25 (x + 8) m high wherever the crate came to rest on the slope.
    const Vec3 position = fixture.world.get<Transform>(crate).position;
    const f32 ground = 1.0f + 0.25f * (position.x + 8.0f);
    CHECK(position.x > -6.0f);
    CHECK(position.x < 2.5f);
    CHECK(position.y > ground);
    CHECK(position.y < ground + 0.5f / std::cos(std::atan(0.25f)) + 0.2f);

    CHECK_FALSE(fixture.physics.createHeightField(heights, 1, 2.0f).valid());
    CHECK_FALSE(fixture.physics.createHeightField(heights, 8, 2.0f).valid());
    CHECK_FALSE(fixture.physics.createHeightField(heights, 9, 0.0f).valid());
}

TEST_CASE("height field colliders of terrain tiles are cooked from their .terrain file")
{
    reflectCoreComponents();
    reflectPhysicsComponents();
    AssetProject project;
    JobSystem jobs(JobSystemDesc{2, 256});
    AssetStreamer streamer(project.files, jobs);
    std::vector<f32> samples(33u * 33u);
    for (u32 z = 0; z < 33; ++z)
    {
        for (u32 x = 0; x < 33; ++x)
        {
            samples[z * 33u + x] = 2.0f + 0.1f * static_cast<f32>(z);
        }
    }
    const TerrainTileData tile = makeTerrainTileData(33, samples);
    REQUIRE(project.files.writeFile("game:/terrain/a.terrain", *encodeTerrainData(tile)) == FileError::None);

    World world;
    const Entity terrain = world.create(Transform{}, Terrain{.tileSize = 32.0f, .resolution = 33});
    Collider collider;
    collider.shape = ColliderShape::HeightField;
    const Entity tileEntity = world.create(at(Vec3(-16.0f, 0.0f, -16.0f)), body(MotionType::Static), collider,
                                           TerrainTile{AssetRef("game:/terrain/a.terrain")});
    REQUIRE(setParent(world, tileEntity, terrain).hasValue());
    const Entity box =
        world.create(at(Vec3(0.0f, 8.0f, 0.0f)), body(MotionType::Dynamic), illusion::test::box(Vec3(0.5f)));

    PhysicsWorld physics(world, jobs);
    PhysicsAssetResolver colliders(physics, streamer);
    colliders.update();
    physics.update(kStep);
    colliders.waitIdle();
    for (int step = 0; step < 180; ++step)
    {
        colliders.update();
        physics.update(kStep);
    }
    CHECK(colliders.statistics().failures == 0);
    CHECK(physics.bodyCount() == 2);
    // At the centre the ground is 2 + 0.1 * 16 = 3.6 m high.
    CHECK(world.get<Transform>(box).position.y == doctest::Approx(4.1f).epsilon(0.02));

    // A tile whose resolution differs from its Terrain's fails and leaves the body without geometry.
    world.get<Terrain>(terrain).resolution = 65;
    for (int step = 0; step < 4; ++step)
    {
        colliders.update();
        physics.update(kStep);
        colliders.waitIdle();
    }
    CHECK(colliders.statistics().failures == 1);
}

TEST_CASE("a character falls through a terrain hole and walks around its edge")
{
    reflectCoreComponents();
    reflectPhysicsComponents();
    AssetProject project;
    JobSystem jobs(JobSystemDesc{2, 256});
    AssetStreamer streamer(project.files, jobs);
    // A flat tile of 1 m quads at y = 0 from (-16, -16) to (16, 16) with a hole of 8 x 8 quads in its middle:
    // x and z from -4 to 4.
    TerrainTileData tile = makeTerrainTileData(33, std::vector<f32>(33u * 33u, 0.0f), -1.0f, 1.0f);
    for (u32 z = 12; z < 20; ++z)
    {
        for (u32 x = 12; x < 20; ++x)
        {
            setTerrainHole(tile, x, z, true);
        }
    }
    REQUIRE(project.files.writeFile("game:/terrain/hole.terrain", *encodeTerrainData(tile)) ==
            FileError::None);

    World world;
    const Entity terrain = world.create(Transform{}, Terrain{.tileSize = 32.0f, .resolution = 33});
    Collider collider;
    collider.shape = ColliderShape::HeightField;
    const Entity tileEntity = world.create(at(Vec3(-16.0f, 0.0f, -16.0f)), body(MotionType::Static), collider,
                                           TerrainTile{AssetRef("game:/terrain/hole.terrain")});
    REQUIRE(setParent(world, tileEntity, terrain).hasValue());
    CharacterController controller;
    controller.radius = 0.3f;
    controller.height = 1.8f;
    const Entity faller = world.create(at(Vec3(0.5f, 1.0f, -0.5f)), controller);
    // Half a metre outside the hole's south-west corner.
    const Entity walker = world.create(at(Vec3(-4.5f, 0.05f, -4.5f)), controller);

    PhysicsWorld physics(world, jobs);
    PhysicsAssetResolver colliders(physics, streamer);
    colliders.update();
    physics.update(kStep);
    colliders.waitIdle();
    colliders.update();
    physics.update(kStep);
    REQUIRE(colliders.statistics().failures == 0);
    simulate(physics, 0.5);
    REQUIRE(physics.isCharacterGrounded(walker));

    // Around the hole, half a metre from its edges: north, east, south, west, 2 m/s for 4.5 s each.
    const std::array<Vec3, 4> legs{Vec3(0.0f, 0.0f, 2.0f), Vec3(2.0f, 0.0f, 0.0f), Vec3(0.0f, 0.0f, -2.0f),
                                   Vec3(-2.0f, 0.0f, 0.0f)};
    f32 lowest = 1.0f;
    u32 airborne = 0;
    for (const Vec3& velocity : legs)
    {
        for (int step = 0; step < 270; ++step)
        {
            physics.setCharacterVelocity(walker, velocity);
            physics.update(kStep);
            lowest = std::min(lowest, world.get<Transform>(walker).position.y);
            airborne += physics.isCharacterGrounded(walker) ? 0u : 1u;
        }
    }
    CHECK(airborne == 0u);
    CHECK(lowest > -0.05f);
    const Vec3 end = world.get<Transform>(walker).position;
    CHECK(end.x == doctest::Approx(-4.5f).epsilon(0.05));
    CHECK(end.z == doctest::Approx(-4.5f).epsilon(0.05));
    // The other character fell through the hole: no ground under it for 18 s.
    CHECK_FALSE(physics.isCharacterGrounded(faller));
    CHECK(world.get<Transform>(faller).position.y < -100.0f);
}

TEST_CASE("height field colliders of a streamed terrain exist only while their tile is resident")
{
    reflectCoreComponents();
    reflectPhysicsComponents();
    AssetProject project;
    JobSystem jobs(JobSystemDesc{2, 256});
    AssetStreamer streamer(project.files, jobs);
    const TerrainTileData flat = makeTerrainTileData(33, std::vector<f32>(33u * 33u, 0.0f), -1.0f, 1.0f);
    World world;
    const Entity terrain = world.create(Transform{}, Terrain{.tileSize = 32.0f, .resolution = 33});
    world.get<Terrain>(terrain).streamingDistance = 10.0f;
    std::vector<Entity> tiles;
    for (u32 i = 0; i < 3; ++i)
    {
        const std::string path = std::format("game:/terrain/s{}.terrain", i);
        REQUIRE(project.files.writeFile(path, *encodeTerrainData(flat)) == FileError::None);
        Collider collider;
        collider.shape = ColliderShape::HeightField;
        tiles.push_back(world.create(at(Vec3(32.0f * static_cast<f32>(i), 0.0f, 0.0f)),
                                     body(MotionType::Static), collider, TerrainTile{AssetRef(path)}));
        REQUIRE(setParent(world, tiles.back(), terrain).hasValue());
    }
    PhysicsWorld physics(world, jobs);
    PhysicsAssetResolver colliders(physics, streamer);
    TerrainStreaming streaming(1.0);
    f64 seconds = 0.0;
    const auto run = [&](Vec3 view, u32 steps) {
        for (u32 step = 0; step < steps; ++step)
        {
            streaming.update(world, std::span(&view, 1), seconds);
            colliders.update();
            physics.update(kStep);
            streamer.waitIdle();
            seconds += kStep;
        }
    };
    const auto drop = [&](f32 x) {
        return world.create(at(Vec3(x, 2.0f, 16.0f)), body(MotionType::Dynamic),
                            illusion::test::box(Vec3(0.5f)));
    };

    // Over the first tile only it collides; a box over the third falls through.
    run(Vec3(16.0f, 30.0f, 16.0f), 10);
    CHECK(world.get<Collider>(tiles[0]).geometry.valid());
    CHECK_FALSE(world.get<Collider>(tiles[1]).geometry.valid());
    CHECK_FALSE(world.get<Collider>(tiles[2]).geometry.valid());
    const Entity resting = drop(16.0f);
    const Entity falling = drop(80.0f);
    run(Vec3(16.0f, 30.0f, 16.0f), 120);
    CHECK(world.get<Transform>(resting).position.y == doctest::Approx(0.5f).epsilon(0.05));
    CHECK(world.get<Transform>(falling).position.y < -5.0f);

    // Over the third tile, after the cooldown, the first one no longer collides and the third does.
    run(Vec3(80.0f, 30.0f, 16.0f), 90);
    CHECK_FALSE(world.get<Collider>(tiles[0]).geometry.valid());
    CHECK(world.get<Collider>(tiles[2]).geometry.valid());
    const Entity fallsNow = drop(16.0f);
    const Entity restsNow = drop(80.0f);
    run(Vec3(80.0f, 30.0f, 16.0f), 120);
    CHECK(world.get<Transform>(fallsNow).position.y < -5.0f);
    CHECK(world.get<Transform>(restsNow).position.y == doctest::Approx(0.5f).epsilon(0.05));
    CHECK(colliders.statistics().failures == 0);
}
