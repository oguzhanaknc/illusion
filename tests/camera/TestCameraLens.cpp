// Lenses of virtual cameras (docs/adr/0067-cinematic-post-effects.md): blending focus in dioptres and
// aperture in stops, focus targets followed with damping, and the lens CameraWorld writes to the brain's
// Camera. Expected blends are computed by hand: focus 1 / mix(1 / a, 1 / b, t), f-number 2^mix(log2 a, log2
// b, t).

#include "TestSupport.hpp"

#include <illusion/camera/CameraBlend.hpp>
#include <illusion/camera/CameraComponents.hpp>
#include <illusion/camera/CameraDamping.hpp>
#include <illusion/camera/CameraLens.hpp>
#include <illusion/camera/CameraWorld.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/Components.hpp>

#include <doctest/doctest.h>

#include <cmath>
#include <cstring>
#include <numbers>
#include <string>
#include <vector>

using namespace illusion;

namespace
{

constexpr f32 kDt = 1.0f / 60.0f;
constexpr f32 kPi = std::numbers::pi_v<f32>;

[[nodiscard]] Transform at(Vec3 position)
{
    return Transform{position, Quat(1.0f, 0.0f, 0.0f, 0.0f), Vec3(1.0f)};
}

[[nodiscard]] CameraLens lensOf(f32 focusDistance, f32 fStop, f32 shutterAngle)
{
    return CameraLens{.focusDistance = focusDistance, .fStop = fStop, .shutterAngle = shutterAngle};
}

[[nodiscard]] VirtualCamera shot(i32 priority, const CameraLens& lens)
{
    VirtualCamera camera;
    camera.priority = priority;
    camera.focusDistance = lens.focusDistance;
    camera.fStop = lens.fStop;
    camera.shutterAngle = lens.shutterAngle;
    return camera;
}

struct Fixture
{
    Fixture()
    {
        reflectCoreComponents();
        reflectRenderComponents();
        registerCameraComponents(ComponentRegistry::instance());
        brain = world.create(at(Vec3(0.0f)), Camera{}, CameraBrain{});
    }

    [[nodiscard]] const Camera& camera() const { return world.get<Camera>(brain); }

    void run(u32 steps)
    {
        for (u32 i = 0; i < steps; ++i)
        {
            cameras.update(kDt);
        }
    }

    World world;
    CameraWorld cameras{world};
    Entity brain;
};

// Publishes the render Components' reflection again when it ends, after a test reflected Camera otherwise.
struct RestoreRenderReflection
{
    RestoreRenderReflection() = default;
    RestoreRenderReflection(const RestoreRenderReflection&) = delete;
    RestoreRenderReflection& operator=(const RestoreRenderReflection&) = delete;
    ~RestoreRenderReflection() { reflectRenderComponents(); }
};

[[nodiscard]] bool sameBits(f32 a, f32 b)
{
    return std::memcmp(&a, &b, sizeof(f32)) == 0;
}

} // namespace

TEST_CASE("lenses blend the focus in dioptres, the aperture in stops and the shutter linearly")
{
    const CameraLens from = lensOf(2.0f, 2.0f, 0.0f);
    const CameraLens to = lensOf(8.0f, 8.0f, kPi);

    const CameraLens half = blendCameraLenses(from, to, 0.5f);
    CHECK(half.focusDistance == doctest::Approx(3.2f)); // 1 / ((0.5 + 0.125) / 2)
    CHECK(half.fStop == doctest::Approx(4.0f));         // 2^((1 + 3) / 2)
    CHECK(half.shutterAngle == doctest::Approx(0.5f * kPi));

    const CameraLens quarter = blendCameraLenses(from, to, 0.25f);
    CHECK(quarter.focusDistance == doctest::Approx(1.0f / 0.40625f)); // 0.5 + 0.25 (0.125 - 0.5) dioptres
    CHECK(quarter.fStop == doctest::Approx(2.8284271f));              // 2^1.5
    CHECK(quarter.shutterAngle == doctest::Approx(0.25f * kPi));
}

TEST_CASE("a lens blend returns its ends exactly and clamps its weight")
{
    const CameraLens from = lensOf(1.7f, 1.4f, 0.3f);
    const CameraLens to = lensOf(23.0f, 11.0f, 4.0f);
    for (const f32 weight : {0.0f, -1.0f})
    {
        const CameraLens lens = blendCameraLenses(from, to, weight);
        CHECK(lens.focusDistance == from.focusDistance);
        CHECK(lens.fStop == from.fStop);
        CHECK(lens.shutterAngle == from.shutterAngle);
    }
    for (const f32 weight : {1.0f, 2.0f})
    {
        const CameraLens lens = blendCameraLenses(from, to, weight);
        CHECK(lens.focusDistance == to.focusDistance);
        CHECK(lens.fStop == to.fStop);
        CHECK(lens.shutterAngle == to.shutterAngle);
    }
}

TEST_CASE("a pose blend blends its lens")
{
    CameraPose from;
    from.lens = lensOf(2.0f, 2.0f, 0.0f);
    CameraPose to;
    to.lens = lensOf(8.0f, 8.0f, kPi);
    const CameraPose half = blendCameraPoses(from, to, 0.5f);
    CHECK(half.lens.focusDistance == doctest::Approx(3.2f));
    CHECK(half.lens.fStop == doctest::Approx(4.0f));
    CHECK(half.lens.shutterAngle == doctest::Approx(0.5f * kPi));
}

TEST_CASE("the focus distance to a point is its depth along the view axis, at least the near plane")
{
    CameraPose pose;
    pose.position = Vec3(1.0f, 0.0f, 0.0f);
    pose.nearPlane = 0.25f;
    CHECK(focusDistanceTo(pose, Vec3(3.0f, 2.0f, -5.0f)) == doctest::Approx(5.0f));
    CHECK(focusDistanceTo(pose, Vec3(1.0f, 0.0f, 4.0f)) == 0.25f); // behind the camera
    CHECK(focusDistanceTo(pose, Vec3(1.0f, 0.0f, -0.1f)) == 0.25f);

    pose.rotation = glm::angleAxis(0.5f * kPi, Vec3(0.0f, 1.0f, 0.0f)); // looks along -x
    pose.dutch = 0.7f;                                                  // a roll leaves the axis alone
    CHECK(focusDistanceTo(pose, Vec3(-3.0f, 5.0f, 1.0f)) == doctest::Approx(4.0f));
}

TEST_CASE("a blend between two shots pulls the brain's focus in dioptres")
{
    Fixture fixture;
    fixture.world.create(at(Vec3(0.0f)), shot(5, lensOf(2.0f, 2.0f, 0.0f)));
    const Entity wide = fixture.world.create(at(Vec3(0.0f)), shot(1, lensOf(8.0f, 8.0f, kPi)));
    CameraBrain& brain = fixture.world.get<CameraBrain>(fixture.brain);
    brain.defaultBlend.style = CameraBlendStyle::Linear;
    brain.defaultBlend.duration = 1.0f;
    fixture.run(1);
    CHECK(fixture.camera().focusDistance == 2.0f);
    CHECK(fixture.camera().fStop == 2.0f);
    CHECK(fixture.camera().shutterAngle == 0.0f);

    fixture.world.get<VirtualCamera>(wide).priority = 10;
    fixture.run(30);
    CHECK(fixture.camera().focusDistance == doctest::Approx(3.2f).epsilon(1e-3));
    CHECK(fixture.camera().fStop == doctest::Approx(4.0f).epsilon(1e-3));
    CHECK(fixture.camera().shutterAngle == doctest::Approx(0.5f * kPi).epsilon(1e-3));

    fixture.run(31);
    CHECK_FALSE(fixture.world.get<CameraBrainState>(fixture.brain).blending);
    CHECK(fixture.camera().focusDistance == 8.0f);
    CHECK(fixture.camera().fStop == 8.0f);
    CHECK(fixture.camera().shutterAngle == kPi);
}

TEST_CASE("a focus target stays in focus, followed with damping")
{
    Fixture fixture;
    const Entity target = fixture.world.create(at(Vec3(0.0f, 1.0f, -5.0f)));
    VirtualCamera camera = shot(1, lensOf(10.0f, 2.0f, kPi));
    camera.focusTarget = target;
    camera.focusOffset = 0.5f;
    camera.focusDamping = 0.5f;
    const Entity entity = fixture.world.create(at(Vec3(0.0f)), camera);
    fixture.run(1);
    CHECK(fixture.camera().focusDistance == 5.5f); // a camera's first evaluation snaps to its target

    fixture.world.get<Transform>(target).position = Vec3(0.0f, 1.0f, -10.0f);
    fixture.run(1);
    f32 expected = 5.5f;
    f32 velocity = 0.0f;
    smoothDamp(expected, velocity, 10.5f, 0.5f, kDt);
    CHECK(fixture.camera().focusDistance == expected);
    CHECK(fixture.world.get<VirtualCameraState>(entity).focusVelocity == velocity);
    CHECK(expected > 5.5f);
    CHECK(expected < 10.5f);

    f32 previous = fixture.camera().focusDistance;
    for (u32 i = 0; i < 300; ++i)
    {
        fixture.run(1);
        CHECK(fixture.camera().focusDistance >= previous - 1e-5f);
        CHECK(fixture.camera().focusDistance <= 10.5f + 1e-5f);
        previous = fixture.camera().focusDistance;
    }
    CHECK(fixture.camera().focusDistance == doctest::Approx(10.5f));
    CHECK(fixture.world.get<VirtualCamera>(entity).focusDistance == 10.0f); // saved data is not touched

    // Without the target the shot's own focus distance returns at once.
    fixture.world.get<VirtualCamera>(entity).focusTarget = kNullEntity;
    fixture.run(1);
    CHECK(fixture.camera().focusDistance == 10.0f);
    CHECK(fixture.world.get<VirtualCameraState>(entity).focusVelocity == 0.0f);
}

TEST_CASE("a focus target behind the camera is clamped to the near plane")
{
    Fixture fixture;
    const Entity target = fixture.world.create(at(Vec3(0.0f, 0.0f, 4.0f)));
    VirtualCamera camera = shot(1, CameraLens{});
    camera.nearPlane = 0.3f;
    camera.focusTarget = target;
    camera.focusDamping = 0.0f;
    fixture.world.create(at(Vec3(0.0f)), camera);
    fixture.run(2);
    CHECK(fixture.camera().focusDistance == 0.3f);
}

TEST_CASE("a focus target without a Transform leaves the shot's focus distance")
{
    Fixture fixture;
    VirtualCamera camera = shot(1, lensOf(6.0f, 2.0f, kPi));
    camera.focusTarget = fixture.world.create();
    fixture.world.create(at(Vec3(0.0f)), camera);
    fixture.run(2);
    CHECK(fixture.camera().focusDistance == 6.0f);
}

TEST_CASE("a Camera reflected without the lens fields keeps its own lens")
{
    const RestoreRenderReflection restore;
    Fixture fixture;
    reflect<Camera>("illusion.Camera", 4).field("fovY", &Camera::fovY).field("nearPlane", &Camera::nearPlane);
    Camera& own = fixture.world.get<Camera>(fixture.brain);
    own.focusDistance = 7.0f;
    own.fStop = 3.0f;
    own.shutterAngle = 1.0f;
    VirtualCamera camera = shot(1, lensOf(2.0f, 16.0f, kPi));
    camera.fovY = 0.9f;
    fixture.world.create(at(Vec3(0.0f)), camera);
    fixture.run(1);
    CHECK(fixture.camera().fovY == 0.9f);
    CHECK(fixture.camera().focusDistance == 7.0f);
    CHECK(fixture.camera().fStop == 3.0f);
    CHECK(fixture.camera().shutterAngle == 1.0f);
}

TEST_CASE("virtual camera lens fields round-trip and version 1 cameras load with the default lens")
{
    reflectCoreComponents();
    reflectRenderComponents();
    registerCameraComponents(ComponentRegistry::instance());
    World world;
    const Entity target = world.create(at(Vec3(1.0f)));
    VirtualCamera camera = shot(3, lensOf(4.5f, 1.8f, 1.2f));
    camera.focusTarget = target;
    camera.focusOffset = -0.25f;
    camera.focusDamping = 0.75f;
    world.create(at(Vec3(0.0f)), camera);
    assignMissingGuids(world);
    const SceneSaveResult saved = saveScene(world, {.order = SceneOrder::AsGiven});
    REQUIRE(saved.ok());
    World loaded;
    const SceneLoadResult result = loadScene(loaded, saved.json);
    REQUIRE(result.ok());
    REQUIRE(result.entities.size() == 2);
    const VirtualCamera& copy = loaded.get<VirtualCamera>(result.entities[1]);
    CHECK(copy.focusDistance == 4.5f);
    CHECK(copy.fStop == 1.8f);
    CHECK(copy.shutterAngle == 1.2f);
    CHECK(copy.focusTarget == result.entities[0]);
    CHECK(copy.focusOffset == -0.25f);
    CHECK(copy.focusDamping == 0.75f);

    const std::string scene = R"({
  "format": "illusion.scene",
  "version": 2,
  "types": {"illusion.VirtualCamera": 1, "illusion.Transform": 1},
  "settings": {},
  "entities": [
    {"id": "51a7e2c0d4b93f02", "components": {"illusion.VirtualCamera": {"priority": 4, "fovY": 0.9}, "illusion.Transform": {}}}
  ]
})";
    World old;
    const SceneLoadResult oldResult = loadScene(old, scene);
    REQUIRE(oldResult.ok());
    const VirtualCamera& oldCamera = old.get<VirtualCamera>(oldResult.entities[0]);
    CHECK(oldCamera.priority == 4);
    CHECK(oldCamera.fovY == 0.9f);
    CHECK(oldCamera.focusDistance == VirtualCamera{}.focusDistance);
    CHECK(oldCamera.fStop == VirtualCamera{}.fStop);
    CHECK(oldCamera.shutterAngle == VirtualCamera{}.shutterAngle);
    CHECK(oldCamera.focusTarget.isNull());
    CHECK(oldCamera.focusOffset == VirtualCamera{}.focusOffset);
    CHECK(oldCamera.focusDamping == VirtualCamera{}.focusDamping);
}

TEST_CASE("fixed-step runs with focus targets and lens blends repeat bit for bit")
{
    const auto run = [] {
        Fixture fixture;
        const Entity target = fixture.world.create(at(Vec3(0.0f, 0.0f, -4.0f)));
        VirtualCamera first = shot(5, lensOf(3.0f, 1.4f, 0.5f));
        first.focusTarget = target;
        first.focusDamping = 0.3f;
        fixture.world.create(at(Vec3(0.0f)), first);
        VirtualCamera second = shot(1, lensOf(20.0f, 11.0f, 4.0f));
        second.focusTarget = target;
        second.focusOffset = 1.0f;
        const Entity other = fixture.world.create(at(Vec3(2.0f, 0.0f, 3.0f)), second);
        fixture.world.get<CameraBrain>(fixture.brain).defaultBlend.duration = 0.75f;
        std::vector<CameraLens> lenses;
        for (u32 i = 0; i < 200; ++i)
        {
            fixture.world.get<Transform>(target).position =
                Vec3(std::sin(0.05f * static_cast<f32>(i)), 0.0f, -4.0f - 0.03f * static_cast<f32>(i));
            if (i == 80)
            {
                fixture.world.get<VirtualCamera>(other).priority = 10;
            }
            fixture.run(1);
            const Camera& camera = fixture.camera();
            lenses.push_back(lensOf(camera.focusDistance, camera.fStop, camera.shutterAngle));
        }
        return lenses;
    };
    const std::vector<CameraLens> first = run();
    const std::vector<CameraLens> second = run();
    REQUIRE(first.size() == second.size());
    for (usize i = 0; i < first.size(); ++i)
    {
        CHECK(sameBits(first[i].focusDistance, second[i].focusDistance));
        CHECK(sameBits(first[i].fStop, second[i].fStop));
        CHECK(sameBits(first[i].shutterAngle, second[i].shutterAngle));
    }
}

TEST_CASE("following a focus target through a blend allocates nothing")
{
    Fixture fixture;
    const Entity target = fixture.world.create(at(Vec3(0.0f, 0.0f, -4.0f)));
    VirtualCamera first = shot(5, lensOf(3.0f, 1.4f, 0.5f));
    first.focusTarget = target;
    fixture.world.create(at(Vec3(0.0f)), first);
    VirtualCamera second = shot(1, lensOf(20.0f, 11.0f, 4.0f));
    second.focusTarget = target;
    const Entity other = fixture.world.create(at(Vec3(2.0f, 0.0f, 3.0f)), second);
    fixture.run(3);
    fixture.world.get<VirtualCamera>(other).priority = 10;
    {
        test::ScopedAllocationCounter counter;
        for (u32 i = 0; i < 90; ++i)
        {
            fixture.world.get<Transform>(target).position.z -= 0.05f;
            fixture.run(1);
        }
        CHECK(counter.count() == 0);
    }
}
