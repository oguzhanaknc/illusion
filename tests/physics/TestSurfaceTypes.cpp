// Surface types (ADR 0068): named on Colliders and on the `.material` file of an Entity's MeshRenderer,
// reported by raycasts, shape casts, contacts and the ground of characters.

#include "assets/AssetTestProject.hpp"
#include "physics/PhysicsTestSupport.hpp"

#include <illusion/assets/AssetReflection.hpp>
#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/assets/MaterialAsset.hpp>
#include <illusion/core/SurfaceType.hpp>
#include <illusion/physics/PhysicsAssetResolver.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/SceneComponents.hpp>

#include <doctest/doctest.h>

#include <array>
#include <string>

using namespace illusion;
using namespace illusion::test;

namespace
{

Collider surfaced(Collider collider, std::string surface)
{
    collider.surface = std::move(surface);
    return collider;
}

void writeMaterial(VirtualFileSystem& files, std::string_view path, std::string_view surface)
{
    MaterialAsset material;
    material.surface = std::string(surface);
    const Expected<std::string, std::string> text = writeMaterialAsset(material);
    REQUIRE(text.hasValue());
    REQUIRE(files.writeText(path, *text) == FileError::None);
}

} // namespace

TEST_CASE("a surface type is the hash of its name, none for an empty name, and finds its name in a list")
{
    constexpr SurfaceType metal = SurfaceType::fromName("metal");
    static_assert(metal.valid());
    static_assert(!SurfaceType::fromName("").valid());
    static_assert(metal == SurfaceType::fromName("metal"));
    static_assert(metal != SurfaceType::fromName("Metal"));
    const std::array<std::string, 3> names{"dirt", "metal", "wood"};
    CHECK(surfaceTypeName(names, metal) == "metal");
    CHECK(surfaceTypeName(names, SurfaceType::fromName("glass")).empty());
    CHECK(surfaceTypeName(names, SurfaceType{}).empty());
}

TEST_CASE("raycasts, shape casts and the ground of characters report the surface type of the Collider")
{
    reflectCoreComponents();
    reflectPhysicsComponents();
    PhysicsFixture f;
    const Entity ground = f.world.create(at(Vec3(0.0f, -0.5f, 0.0f)), body(MotionType::Static),
                                         surfaced(box(Vec3(50.0f, 0.5f, 50.0f)), "grass"));
    const Entity crate =
        f.world.create(at(Vec3(5.0f, 0.5f, 0.0f)), body(MotionType::Static), box(Vec3(0.5f)));
    const Entity character = f.world.create(at(Vec3(0.0f, 0.5f, 0.0f)), CharacterController{});
    simulate(f.physics, 0.5);

    const std::optional<RaycastHit> down =
        f.physics.raycast(Vec3(-3.0f, 2.0f, 0.0f), Vec3(0.0f, -1.0f, 0.0f), 5.0f);
    REQUIRE(down.has_value());
    CHECK(down->entity == ground);
    CHECK(down->surface == SurfaceType::fromName("grass"));
    const std::optional<RaycastHit> side =
        f.physics.raycast(Vec3(5.0f, 0.5f, 3.0f), Vec3(0.0f, 0.0f, -1.0f), 5.0f);
    REQUIRE(side.has_value());
    CHECK(side->entity == crate);
    CHECK_FALSE(side->surface.valid());
    const std::optional<ShapeCastHit> cast = f.physics.shapeCast(
        sphere(0.2f), Vec3(-3.0f, 2.0f, 0.0f), Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(0.0f, -1.0f, 0.0f), 5.0f);
    REQUIRE(cast.has_value());
    CHECK(cast->surface == SurfaceType::fromName("grass"));

    const CharacterBody& standing = f.world.get<CharacterBody>(character);
    REQUIRE(standing.grounded);
    CHECK(standing.ground == ground);
    CHECK(standing.groundSurface == SurfaceType::fromName("grass"));
    CHECK(f.physics.surfaceOf(ground) == SurfaceType::fromName("grass"));
    CHECK_FALSE(f.physics.surfaceOf(character).valid());
    CHECK_FALSE(f.physics.surfaceOf(kNullEntity).valid());

    // Jumping off the ground leaves no ground surface.
    f.physics.setCharacterVelocity(character, Vec3(0.0f, 5.0f, 0.0f));
    simulate(f.physics, 0.1);
    CHECK_FALSE(f.world.get<CharacterBody>(character).groundSurface.valid());
}

TEST_CASE("contact events carry the surface types of both bodies")
{
    reflectCoreComponents();
    reflectPhysicsComponents();
    PhysicsFixture f;
    const Entity ground = f.world.create(at(Vec3(0.0f, -0.5f, 0.0f)), body(MotionType::Static),
                                         surfaced(box(Vec3(50.0f, 0.5f, 50.0f)), "concrete"));
    const Entity ball = f.world.create(at(Vec3(0.0f, 1.0f, 0.0f)), body(MotionType::Dynamic),
                                       surfaced(sphere(0.25f), "metal"));
    bool touched = false;
    for (int step = 0; step < 120 && !touched; ++step)
    {
        f.physics.update(kStep);
        for (const ContactEvent& event : f.physics.contactEvents())
        {
            if (event.type != ContactEventType::Begin)
            {
                continue;
            }
            touched = true;
            const bool groundFirst = event.a == ground;
            CHECK((groundFirst ? event.b : event.a) == ball);
            CHECK((groundFirst ? event.surfaceA : event.surfaceB) == SurfaceType::fromName("concrete"));
            CHECK((groundFirst ? event.surfaceB : event.surfaceA) == SurfaceType::fromName("metal"));
        }
    }
    CHECK(touched);
}

TEST_CASE(
    "a Collider without a surface type takes the one of its MeshRenderer's material file, again on reload")
{
    reflectCoreComponents();
    reflectPhysicsComponents();
    reflectRenderComponents();
    reflectAssetStructs();
    AssetProject project;
    writeMaterial(project.files, "game:/stone.material", "stone");
    writeMaterial(project.files, "game:/plain.material", "");
    JobSystem jobs(JobSystemDesc{2, 256});
    AssetStreamer streamer(project.files, jobs);
    World world;
    PhysicsWorld physics(world, jobs);
    PhysicsAssetResolver colliders(physics, streamer);
    MeshRenderer stone;
    stone.material = AssetRef("game:/stone.material");
    MeshRenderer plain;
    plain.material = AssetRef("game:/plain.material");
    const Entity floor = world.create(at(Vec3(0.0f)), body(MotionType::Static), box(Vec3(1.0f)), stone);
    const Entity own = world.create(at(Vec3(5.0f, 0.0f, 0.0f)), body(MotionType::Static),
                                    surfaced(box(Vec3(1.0f)), "wood"), stone);
    const Entity bare =
        world.create(at(Vec3(10.0f, 0.0f, 0.0f)), body(MotionType::Static), box(Vec3(1.0f)), plain);
    const Entity none = world.create(at(Vec3(15.0f, 0.0f, 0.0f)), body(MotionType::Static), box(Vec3(1.0f)));
    colliders.waitIdle();
    CHECK(colliders.statistics().pending == 0);
    CHECK(colliders.statistics().failures == 0);
    CHECK(physics.surfaceOf(floor) == SurfaceType::fromName("stone"));
    CHECK(physics.surfaceOf(own) == SurfaceType::fromName("wood"));
    CHECK_FALSE(physics.surfaceOf(bare).valid());
    CHECK_FALSE(physics.surfaceOf(none).valid());

    writeMaterial(project.files, "game:/stone.material", "gravel");
    CHECK(streamer.reload("game:/stone.material"));
    colliders.waitIdle();
    colliders.update();
    CHECK(physics.surfaceOf(floor) == SurfaceType::fromName("gravel"));

    // A built-in material, or none, gives no surface.
    world.get<MeshRenderer>(floor).material = AssetRef("builtin:/material/default");
    colliders.update();
    CHECK_FALSE(physics.surfaceOf(floor).valid());
}
