// UiAnchor in a UiWorld: projection with the camera, the screen edge, behind the camera, distance fades,
// descendants, preview, hit tests, allocation and scene files.

#include "TestSupport.hpp"

#include <illusion/ecs/EntityGuid.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/ui/UiComponents.hpp>
#include <illusion/ui/UiWidgets.hpp>
#include <illusion/ui/UiWorld.hpp>

#include <doctest/doctest.h>

#include <cmath>
#include <numbers>

using namespace illusion;

namespace
{

constexpr UVec2 kHd{1920, 1080}; // one canvas unit per pixel
constexpr f32 kAspect = 1920.0f / 1080.0f;

// At the origin looking along -z with a 90 degree vertical field of view.
UiCamera camera()
{
    return UiCamera{.viewProjection = perspectiveReversedZ(std::numbers::pi_v<f32> * 0.5f, kAspect, 0.1f),
                    .position = Vec3(0.0f),
                    .valid = true};
}

Vec2 project(Vec3 point)
{
    const Vec4 clip = camera().viewProjection * Vec4(point, 1.0f);
    const Vec2 ndc = Vec2(clip.x, clip.y) / clip.w;
    return {(ndc.x * 0.5f + 0.5f) * 1920.0f, (0.5f - ndc.y * 0.5f) * 1080.0f};
}

bool close(Vec2 a, Vec2 b, f32 tolerance = 1e-2f)
{
    return std::abs(a.x - b.x) <= tolerance && std::abs(a.y - b.y) <= tolerance;
}

UiElement marker()
{
    UiElement element;
    element.placement.offsetMin = {0.0f, 0.0f};
    element.placement.offsetMax = {40.0f, 40.0f};
    return element;
}

UiImage solid()
{
    UiImage image;
    image.tint = Vec4(1.0f);
    return image;
}

UiAnchor anchorAt(Vec3 point)
{
    UiAnchor anchor;
    anchor.offset = point;
    return anchor;
}

struct Scene
{
    explicit Scene(const UiWorldDesc& desc = {})
        : ui(world, desc)
    {
        registerUiComponents();
        UiCanvas settings;
        settings.useSafeArea = false;
        canvas = world.create(settings);
        ui.setCamera(camera());
    }

    template <class... Ts>
    Entity child(Entity parent, Ts&&... components)
    {
        const Entity entity = world.create(std::forward<Ts>(components)...);
        REQUIRE(setParent(world, entity, parent).hasValue());
        return entity;
    }

    void step(const UiInput& input = {})
    {
        updateTransformHierarchy(world, index);
        ui.update({kHd}, input);
    }

    [[nodiscard]] const UiAnchorState& state(Entity entity) const
    {
        const UiAnchorState* found = world.tryGet<UiAnchorState>(entity);
        REQUIRE(found != nullptr);
        return *found;
    }

    // Top left corner of quad @p quad of the last update.
    [[nodiscard]] Vec2 corner(usize quad) const
    {
        const UiDrawData data = ui.drawData();
        REQUIRE(data.vertices.size() >= (quad + 1) * 4);
        return data.vertices[quad * 4].position;
    }

    [[nodiscard]] usize quads() const { return ui.drawData().vertices.size() / 4; }

    World world;
    HierarchyIndex index;
    UiWorld ui;
    Entity canvas{};
};

} // namespace

TEST_CASE("an anchored element puts its pivot where the camera sees its target plus the offset")
{
    Scene s;
    Transform at;
    at.position = Vec3(5.0f, 2.0f, -10.0f);
    const Entity target = s.world.create(at);
    UiAnchor anchor;
    anchor.target = target;
    anchor.offset = Vec3(0.0f, 1.0f, 0.0f);
    const Entity plate = s.child(s.canvas, marker(), solid(), anchor);
    s.step();
    const Vec2 expected = project(Vec3(5.0f, 3.0f, -10.0f));
    const UiAnchorState& state = s.state(plate);
    CHECK(close(state.position, expected));
    CHECK(state.onScreen);
    CHECK_FALSE(state.clamped);
    CHECK(state.opacity == 1.0f);
    CHECK(state.distance == doctest::Approx(std::sqrt(25.0f + 9.0f + 100.0f)));
    CHECK(close(s.corner(0), expected - Vec2(20.0f)));
    // UiComputedRect keeps the layout's rectangle.
    CHECK(s.world.get<UiComputedRect>(plate).rect.min == Vec2(0.0f));

    // The centre of the view is the centre of the canvas.
    s.world.get<UiAnchor>(plate).target = kNullEntity;
    s.world.get<UiAnchor>(plate).offset = Vec3(0.0f, 0.0f, -10.0f);
    s.world.markChanged<UiAnchor>();
    s.step();
    CHECK(close(s.state(plate).position, Vec2(960.0f, 540.0f)));
}

TEST_CASE("anchors follow their target every update without laying out again")
{
    Scene s;
    Transform at;
    at.position = Vec3(0.0f, 0.0f, -10.0f);
    const Entity target = s.world.create(at);
    UiAnchor anchor;
    anchor.target = target;
    const Entity plate = s.child(s.canvas, marker(), solid(), anchor);
    s.step();
    s.step();
    CHECK(s.ui.statistics().layoutReused);
    s.world.get<Transform>(target).position = Vec3(-3.0f, -1.0f, -6.0f);
    s.step();
    CHECK(s.ui.statistics().layoutReused);
    CHECK(close(s.state(plate).position, project(Vec3(-3.0f, -1.0f, -6.0f))));
    CHECK(close(s.corner(0), project(Vec3(-3.0f, -1.0f, -6.0f)) - Vec2(20.0f)));
}

TEST_CASE("off screen an anchored element is hidden, or held at the edge facing its target")
{
    Scene s;
    const Entity hidden = s.child(s.canvas, marker(), solid(), anchorAt(Vec3(30.0f, 0.0f, -10.0f)));
    UiAnchor held = anchorAt(Vec3(30.0f, 0.0f, -10.0f));
    held.clampToEdge = true;
    held.edgeMargin = 50.0f;
    const Entity edge = s.child(s.canvas, marker(), solid(), held);
    s.step();
    CHECK_FALSE(s.state(hidden).onScreen);
    CHECK(s.state(hidden).opacity == 0.0f);
    const UiAnchorState& state = s.state(edge);
    CHECK_FALSE(state.onScreen);
    CHECK(state.clamped);
    CHECK(state.opacity == 1.0f);
    CHECK(close(state.position, Vec2(1870.0f, 540.0f)));
    CHECK(close(state.direction, Vec2(1.0f, 0.0f), 1e-5f));
    REQUIRE(s.quads() == 1); // only the held one is drawn
    CHECK(close(s.corner(0), Vec2(1850.0f, 520.0f)));

    // Up and to the left: the ray from the centre leaves through the top edge first.
    s.world.get<UiAnchor>(edge).offset = Vec3(-4.0f, 30.0f, -10.0f);
    s.world.markChanged<UiAnchor>();
    s.step();
    CHECK(s.state(edge).position.y == doctest::Approx(50.0f));
    CHECK(s.state(edge).position.x < 960.0f);
    CHECK(s.state(edge).direction.y < 0.0f);

    // On screen but inside the margin: pulled in along the same ray.
    s.world.get<UiAnchor>(edge).offset = Vec3(0.0f, 9.9f, -10.0f);
    s.world.markChanged<UiAnchor>();
    s.step();
    CHECK(s.state(edge).onScreen);
    CHECK(s.state(edge).clamped);
    CHECK(close(s.state(edge).position, Vec2(960.0f, 50.0f)));
}

TEST_CASE("behind the camera an anchored element is hidden, or held at the edge on the side of its target")
{
    Scene s;
    const Entity hidden = s.child(s.canvas, marker(), solid(), anchorAt(Vec3(3.0f, 0.0f, 10.0f)));
    UiAnchor held = anchorAt(Vec3(3.0f, 0.0f, 10.0f));
    held.clampToEdge = true;
    held.edgeMargin = 0.0f;
    const Entity edge = s.child(s.canvas, marker(), solid(), held);
    s.step();
    CHECK(s.state(hidden).opacity == 0.0f);
    CHECK_FALSE(s.state(edge).onScreen);
    CHECK(s.state(edge).clamped);
    CHECK(close(s.state(edge).position, Vec2(1920.0f, 540.0f)));

    // Straight behind: the bottom edge.
    s.world.get<UiAnchor>(edge).offset = Vec3(0.0f, 0.0f, 10.0f);
    s.world.markChanged<UiAnchor>();
    s.step();
    CHECK(close(s.state(edge).position, Vec2(960.0f, 1080.0f)));
    CHECK(close(s.state(edge).direction, Vec2(0.0f, 1.0f)));
}

TEST_CASE("anchored elements fade between fadeStart and fadeEnd and vanish beyond it")
{
    Scene s;
    UiAnchor anchor = anchorAt(Vec3(0.0f, 0.0f, -20.0f));
    anchor.fadeStart = 10.0f;
    anchor.fadeEnd = 30.0f;
    const Entity plate = s.child(s.canvas, marker(), solid(), anchor);
    s.step();
    CHECK(s.state(plate).opacity == doctest::Approx(0.5f));
    REQUIRE(s.quads() == 1);
    CHECK((s.ui.drawData().vertices[0].color >> 24u) == doctest::Approx(128).epsilon(0.02));

    s.world.get<UiAnchor>(plate).offset = Vec3(0.0f, 0.0f, -40.0f);
    s.world.markChanged<UiAnchor>();
    s.step();
    CHECK(s.state(plate).opacity == 0.0f);
    CHECK(s.quads() == 0);

    s.world.get<UiAnchor>(plate).offset = Vec3(0.0f, 0.0f, -5.0f);
    s.world.markChanged<UiAnchor>();
    s.step();
    CHECK(s.state(plate).opacity == 1.0f);
}

TEST_CASE("anchors are hidden without a camera or a live, active target with a Transform")
{
    Scene s;
    Transform at;
    at.position = Vec3(0.0f, 0.0f, -10.0f);
    const Entity target = s.world.create(at);
    UiAnchor anchor;
    anchor.target = target;
    anchor.clampToEdge = true;
    const Entity plate = s.child(s.canvas, marker(), solid(), anchor);
    s.step();
    CHECK(s.state(plate).opacity == 1.0f);
    setEnabled(s.world, target, false);
    s.step();
    CHECK(s.state(plate).opacity == 0.0f);
    setEnabled(s.world, target, true);
    s.step();
    CHECK(s.state(plate).opacity == 1.0f);
    s.ui.setCamera({});
    s.step();
    CHECK(s.state(plate).opacity == 0.0f);
    s.ui.setCamera(camera());
    s.world.destroy(target);
    s.step();
    CHECK(s.state(plate).opacity == 0.0f);
    CHECK(s.quads() == 0);
}

TEST_CASE("descendants move with an anchored element, and a moved parent does not move the anchor")
{
    Scene s;
    UiElement panel = marker();
    panel.placement.offsetMin = {300.0f, 200.0f};
    panel.placement.offsetMax = {700.0f, 600.0f};
    panel.scale = {2.0f, 2.0f};
    const Entity parent = s.child(s.canvas, panel);
    const Entity plate = s.child(parent, marker(), solid(), anchorAt(Vec3(2.0f, 1.0f, -10.0f)));
    UiElement bar;
    bar.placement.offsetMin = {0.0f, 40.0f};
    bar.placement.offsetMax = {40.0f, 44.0f};
    (void)s.child(plate, bar, solid());
    s.step();
    const Vec2 point = project(Vec3(2.0f, 1.0f, -10.0f));
    CHECK(close(s.state(plate).position, point));
    // The pivot lands on the point through the parent's scale: the plate is drawn twice as large around it.
    CHECK(close(s.corner(0), point - Vec2(40.0f)));
    CHECK(close(s.corner(1), point + Vec2(-40.0f, 40.0f)));
}

TEST_CASE("the pointer hits an anchored button where it was drawn")
{
    Scene s;
    const Entity button =
        s.child(s.canvas, marker(), solid(), UiInteractable{}, anchorAt(Vec3(-4.0f, 2.0f, -10.0f)));
    s.step();
    const Vec2 point = project(Vec3(-4.0f, 2.0f, -10.0f));
    CHECK(s.ui.hitTest(point) == button);
    CHECK(s.ui.hitTest(Vec2(10.0f, 10.0f)).isNull());
}

TEST_CASE("a preview UiWorld leaves anchored elements where the layout puts them")
{
    UiWorldDesc desc;
    desc.preview = true;
    Scene s(desc);
    const Entity plate = s.child(s.canvas, marker(), solid(), anchorAt(Vec3(0.0f, 0.0f, 10.0f)));
    s.step();
    CHECK_FALSE(s.world.has<UiAnchorState>(plate));
    CHECK(close(s.corner(0), Vec2(0.0f)));
}

TEST_CASE("anchors move every update without allocating")
{
    Scene s;
    Transform at;
    at.position = Vec3(0.0f, 0.0f, -10.0f);
    const Entity target = s.world.create(at);
    for (int i = 0; i < 64; ++i)
    {
        UiAnchor anchor;
        anchor.target = target;
        anchor.offset = Vec3(static_cast<f32>(i % 8) - 4.0f, static_cast<f32>(i / 8) - 4.0f, 0.0f);
        anchor.clampToEdge = (i % 2) == 0;
        anchor.fadeStart = 5.0f;
        anchor.fadeEnd = 50.0f;
        (void)s.child(s.canvas, marker(), solid(), anchor);
    }
    s.step();
    s.step();
    const test::ScopedAllocationCounter allocations;
    for (int frame = 0; frame < 30; ++frame)
    {
        s.world.get<Transform>(target).position.x = static_cast<f32>(frame) - 15.0f;
        s.step();
    }
    CHECK(allocations.count() == 0);
}

TEST_CASE("UiAnchor is saved in scenes with its target and UiAnchorState is not")
{
    reflectCoreComponents();
    Scene s;
    const Entity target = s.world.create(Transform{});
    UiAnchor anchor;
    anchor.target = target;
    anchor.offset = Vec3(0.0f, 2.0f, 0.0f);
    anchor.clampToEdge = true;
    anchor.edgeMargin = 40.0f;
    anchor.fadeStart = 20.0f;
    anchor.fadeEnd = 80.0f;
    (void)s.child(s.canvas, marker(), anchor);
    s.step();
    assignMissingGuids(s.world);
    const SceneSaveResult saved = saveScene(s.world, {.order = SceneOrder::AsGiven});
    REQUIRE(saved.ok());
    CHECK(saved.json.find("illusion.UiAnchorState") == std::string::npos);
    World loaded;
    const SceneLoadResult result = loadScene(loaded, saved.json);
    REQUIRE(result.ok());
    REQUIRE(result.entities.size() == 3);
    const UiAnchor& copy = loaded.get<UiAnchor>(result.entities[2]);
    CHECK(copy.target == result.entities[1]);
    CHECK(copy.offset == Vec3(0.0f, 2.0f, 0.0f));
    CHECK(copy.clampToEdge);
    CHECK(copy.edgeMargin == 40.0f);
    CHECK(copy.fadeStart == 20.0f);
    CHECK(copy.fadeEnd == 80.0f);
}
