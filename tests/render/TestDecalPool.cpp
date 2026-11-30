// DecalPool and DecalPoolService (docs/adr/0066-decals.md): the decals game code spawns at run time.

#include "TestSupport.hpp"

#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/DecalPool.hpp>
#include <illusion/render/DecalPoolService.hpp>

#include <doctest/doctest.h>

#include <cstring>
#include <limits>
#include <vector>

using namespace illusion;

namespace
{

struct Fixture
{
    Fixture() { reflectCoreComponents(); }

    World world;
};

DecalSpawn at(DecalMaterial material, Vec3 position)
{
    DecalSpawn spawn;
    spawn.material = material;
    spawn.position = position;
    return spawn;
}

DecalMaterial intern(DecalPool& pool, std::string_view path = "game:/decals/scorch.material")
{
    const Expected<DecalMaterial, DecalError> material = pool.material(AssetRef(path));
    REQUIRE(material.hasValue());
    return *material;
}

DecalHandle spawn(DecalPool& pool, const DecalSpawn& decal)
{
    const Expected<DecalHandle, DecalError> handle = pool.spawn(decal);
    REQUIRE(handle.hasValue());
    return *handle;
}

const PooledDecal& slotOf(const DecalPool& pool, DecalHandle handle)
{
    REQUIRE(handle.slot >= 1);
    REQUIRE(handle.slot <= pool.capacity());
    return pool.slots()[handle.slot - 1];
}

} // namespace

TEST_CASE("a decal pool interns materials once and refuses empty references and a full table")
{
    Fixture f;
    DecalPool pool(f.world, {.capacity = 4, .materialCapacity = 2});
    CHECK(pool.material(AssetRef{}).error() == DecalError::InvalidMaterial);
    const DecalMaterial scorch = intern(pool);
    CHECK(scorch.index == 1);
    CHECK(intern(pool) == scorch);
    const DecalMaterial blood = intern(pool, "game:/decals/blood.material");
    CHECK(blood.index == 2);
    CHECK(pool.material(AssetRef("game:/decals/hole.material")).error() == DecalError::TooManyMaterials);
    CHECK(intern(pool, "game:/decals/blood.material") == blood); // known ones still resolve
    REQUIRE(pool.materials().size() == 2);
    CHECK(pool.materials()[0].path() == "game:/decals/scorch.material");
    CHECK(pool.statistics().materials == 2);

    // Resolved materials are kept per table entry; unknown entries read and write nothing.
    CHECK(pool.resolvedMaterial(scorch).index == 0);
    pool.setResolvedMaterial(blood, MaterialHandle{7, 1});
    CHECK(pool.resolvedMaterial(blood) == MaterialHandle{7, 1});
    pool.setResolvedMaterial(DecalMaterial{3}, MaterialHandle{8, 1});
    CHECK(pool.resolvedMaterial(DecalMaterial{3}).index == 0);
    CHECK(pool.resolvedMaterial(DecalMaterial{}).index == 0);
}

TEST_CASE("a decal pool clamps its capacities to their ranges")
{
    Fixture f;
    DecalPool empty(f.world, {.capacity = 0, .materialCapacity = 0});
    CHECK(empty.capacity() == 1);
    CHECK(empty.slots().size() == 1);
    const DecalMaterial material = intern(empty);
    CHECK(empty.material(AssetRef("game:/other.material")).error() == DecalError::TooManyMaterials);
    static_cast<void>(spawn(empty, at(material, Vec3(0.0f))));
    CHECK(empty.aliveCount() == 1);

    DecalPool huge(f.world, {.capacity = 1'000'000, .materialCapacity = 5000});
    CHECK(huge.capacity() == kMaxDecalPoolCapacity);
}

TEST_CASE("a decal pool returns an error for every invalid spawn and never asserts")
{
    Fixture f;
    DecalPool pool(f.world, {.capacity = 4, .materialCapacity = 2});
    const DecalMaterial material = intern(pool);
    const test::ScopedAssertCatcher asserts; // an assert throws and fails the test

    CHECK(pool.spawn(at(DecalMaterial{}, Vec3(0.0f))).error() == DecalError::UnknownMaterial);
    CHECK(pool.spawn(at(DecalMaterial{2}, Vec3(0.0f))).error() == DecalError::UnknownMaterial);

    constexpr f32 kNan = std::numeric_limits<f32>::quiet_NaN();
    constexpr f32 kInf = std::numeric_limits<f32>::infinity();
    const auto invalid = [&](auto change) {
        DecalSpawn decal = at(material, Vec3(0.0f));
        change(decal);
        return pool.spawn(decal).error() == DecalError::InvalidSpawn;
    };
    CHECK(invalid([&](DecalSpawn& d) { d.position.x = kNan; }));
    CHECK(invalid([&](DecalSpawn& d) { d.rotation = Quat(0.0f, 0.0f, 0.0f, 0.0f); }));
    CHECK(invalid([&](DecalSpawn& d) { d.rotation.w = kInf; }));
    CHECK(invalid([](DecalSpawn& d) { d.size.y = 0.0f; }));
    CHECK(invalid([](DecalSpawn& d) { d.size.z = -1.0f; }));
    CHECK(invalid([&](DecalSpawn& d) { d.color.a = kNan; }));
    CHECK(invalid([](DecalSpawn& d) { d.opacity = 1.5f; }));
    CHECK(invalid([](DecalSpawn& d) { d.lifetime = -1.0f; }));
    CHECK(invalid([&](DecalSpawn& d) { d.fadeInSeconds = kInf; }));
    CHECK(invalid([](DecalSpawn& d) { d.fadeOutSeconds = -0.5f; }));
    CHECK(invalid([](DecalSpawn& d) { d.angleFadeStart = -0.1f; }));
    CHECK(invalid([](DecalSpawn& d) {
        d.angleFadeStart = 1.0f;
        d.angleFadeEnd = 0.5f;
    }));
    CHECK(invalid([](DecalSpawn& d) { d.angleFadeEnd = 4.0f; }));
    CHECK(invalid([](DecalSpawn& d) { d.depthFade = 2.0f; }));

    // Attachments: a dead Entity, one without a Transform, one whose Transform cannot be inverted.
    DecalSpawn attached = at(material, Vec3(0.0f));
    const Entity dead = f.world.create(Transform{});
    f.world.destroy(dead);
    attached.attachTo = dead;
    CHECK(pool.spawn(attached).error() == DecalError::InvalidAttachment);
    attached.attachTo = f.world.create();
    CHECK(pool.spawn(attached).error() == DecalError::InvalidAttachment);
    Transform flat;
    flat.scale = Vec3(1.0f, 0.0f, 1.0f);
    attached.attachTo = f.world.create(flat);
    CHECK(pool.spawn(attached).error() == DecalError::InvalidAttachment);

    // Handles that name nothing.
    CHECK(pool.fadeOut(DecalHandle{}, 1.0f).error() == DecalError::NotFound);
    CHECK(pool.remove(DecalHandle{9, 1}).error() == DecalError::NotFound);
    CHECK_FALSE(pool.isAlive(DecalHandle{1, 1}));
    const DecalHandle live = spawn(pool, at(material, Vec3(0.0f)));
    CHECK(pool.fadeOut(live, -1.0f).error() == DecalError::InvalidSpawn);
    CHECK(pool.fadeOut(live, kNan).error() == DecalError::InvalidSpawn);
    CHECK(pool.statistics().spawned == 1);
}

TEST_CASE("a full decal pool replaces its oldest decal, filling holes first, and stale handles fail")
{
    Fixture f;
    DecalPool pool(f.world, {.capacity = 3, .materialCapacity = 1});
    const DecalMaterial material = intern(pool);
    const DecalHandle a = spawn(pool, at(material, Vec3(1.0f)));
    const DecalHandle b = spawn(pool, at(material, Vec3(2.0f)));
    const DecalHandle c = spawn(pool, at(material, Vec3(3.0f)));
    CHECK(a.slot != b.slot);
    CHECK(pool.aliveCount() == 3);
    CHECK(slotOf(pool, c).sequence == 3);

    // A hole: the next spawn takes it without replacing anything.
    REQUIRE(pool.remove(b).hasValue());
    CHECK(pool.remove(b).error() == DecalError::NotFound);
    const DecalHandle d = spawn(pool, at(material, Vec3(4.0f)));
    CHECK(d.slot == b.slot);
    CHECK(d.generation == b.generation + 1);
    CHECK_FALSE(pool.isAlive(b));
    CHECK(pool.fadeOut(b, 1.0f).error() == DecalError::NotFound);
    CHECK(pool.statistics().evicted == 0);

    // Full: spawns replace a, then c (spawn order, not slot order), then d.
    const DecalHandle e = spawn(pool, at(material, Vec3(5.0f)));
    CHECK(e.slot == a.slot);
    CHECK_FALSE(pool.isAlive(a));
    CHECK(pool.isAlive(c));
    const DecalHandle g = spawn(pool, at(material, Vec3(6.0f)));
    CHECK(g.slot == c.slot);
    const DecalHandle h = spawn(pool, at(material, Vec3(7.0f)));
    CHECK(h.slot == d.slot);
    CHECK(pool.isAlive(e));
    CHECK(pool.isAlive(g));
    CHECK(pool.isAlive(h));
    CHECK(pool.aliveCount() == 3);
    CHECK(Vec3(slotOf(pool, h).world[3]) == Vec3(7.0f));

    DecalPoolStatistics statistics = pool.statistics();
    CHECK(statistics.spawned == 7);
    CHECK(statistics.evicted == 3);
    CHECK(statistics.retired == 1);

    pool.clear();
    CHECK(pool.aliveCount() == 0);
    CHECK_FALSE(pool.isAlive(e));
    statistics = pool.statistics();
    CHECK(statistics.retired == 4);
    CHECK(statistics.materials == 1);
    // After a clear the pool fills again without replacing anything.
    for (u32 i = 0; i < 3; ++i)
    {
        static_cast<void>(spawn(pool, at(material, Vec3(0.0f))));
    }
    CHECK(pool.statistics().evicted == 3);
}

TEST_CASE("a spawned decal keeps its parameters and the masked receiver layers")
{
    Fixture f;
    DecalPool pool(f.world, {.capacity = 2, .materialCapacity = 1});
    DecalSpawn decal = at(intern(pool), Vec3(1.0f, 2.0f, 3.0f));
    decal.rotation = decalRotation(Vec3(0.0f, 0.0f, 1.0f));
    decal.size = Vec3(0.5f, 0.4f, 0.3f);
    decal.color = Vec4(0.5f, 0.25f, 1.0f, 1.0f);
    decal.opacity = 0.75f;
    decal.sortOrder = -2;
    decal.receiverLayers = 0x1F3u;
    decal.angleFadeStart = 0.2f;
    decal.angleFadeEnd = 0.9f;
    decal.depthFade = 0.4f;
    decal.variant = 3;
    const PooledDecal& slot = slotOf(pool, spawn(pool, decal));
    CHECK(slot.alive);
    CHECK_FALSE(slot.hidden);
    CHECK(slot.size == decal.size);
    CHECK(slot.color == decal.color);
    CHECK(slot.opacity == 0.75f);
    CHECK(slot.sortOrder == -2);
    CHECK(slot.receiverLayers == 0xF3u);
    CHECK(slot.angleFadeStart == 0.2f);
    CHECK(slot.angleFadeEnd == 0.9f);
    CHECK(slot.depthFade == 0.4f);
    CHECK(slot.variant == 3);
    CHECK(slot.fade == 1.0f);
    CHECK(Vec3(slot.world[3]) == decal.position);
    // The box's +z axis is the normal it projects onto.
    CHECK(glm::length(Vec3(slot.world[2]) - Vec3(0.0f, 0.0f, 1.0f)) < 1e-5f);
}

TEST_CASE("decal fades follow their lifetime at fixed steps and retire them")
{
    Fixture f;
    DecalPool pool(f.world, {.capacity = 4, .materialCapacity = 1});
    DecalSpawn decal = at(intern(pool), Vec3(0.0f));
    decal.lifetime = 1.0f;
    decal.fadeInSeconds = 0.5f;
    decal.fadeOutSeconds = 1.0f;
    const DecalHandle handle = spawn(pool, decal);
    CHECK(slotOf(pool, handle).fade == 0.0f);

    // Steps of a quarter second: in over 0.5 s, full until 1 s, out over the next second.
    const std::vector<f32> expected{0.5f, 1.0f, 1.0f, 1.0f, 0.75f, 0.5f, 0.25f};
    for (usize i = 0; i < expected.size(); ++i)
    {
        CAPTURE(i);
        pool.update(0.25f);
        REQUIRE(pool.isAlive(handle));
        const PooledDecal& slot = slotOf(pool, handle);
        CHECK(slot.fade == expected[i]);
        CHECK(slot.age == 0.25f * static_cast<f32>(i + 1));
        CHECK(slot.fadingOut == (i >= 3));
    }
    CHECK(slotOf(pool, handle).fadeOutAge == 1.0f);
    pool.update(0.25f);
    CHECK_FALSE(pool.isAlive(handle));
    CHECK(pool.aliveCount() == 0);
    CHECK(pool.statistics().retired == 1);

    // Without a lifetime it stays; invalid steps do not age it.
    const DecalHandle forever = spawn(pool, at(decal.material, Vec3(0.0f)));
    pool.update(1000.0f);
    pool.update(-1.0f);
    pool.update(std::numeric_limits<f32>::quiet_NaN());
    CHECK(pool.isAlive(forever));
    CHECK(slotOf(pool, forever).age == 1000.0f);
    CHECK(slotOf(pool, forever).fade == 1.0f);
}

TEST_CASE("fadeOut fades a decal from its current weight and fadeOut of zero retires it at the next update")
{
    Fixture f;
    DecalPool pool(f.world, {.capacity = 4, .materialCapacity = 1});
    const DecalMaterial material = intern(pool);
    const DecalHandle slow = spawn(pool, at(material, Vec3(0.0f)));
    const DecalHandle quick = spawn(pool, at(material, Vec3(1.0f)));
    pool.update(0.5f);
    REQUIRE(pool.fadeOut(slow, 1.0f).hasValue());
    REQUIRE(pool.fadeOut(quick, 0.0f).hasValue());
    CHECK(pool.isAlive(quick)); // until the next update
    pool.update(0.5f);
    CHECK_FALSE(pool.isAlive(quick));
    CHECK(slotOf(pool, slow).fade == 0.5f);
    // A second call continues from 0.5: half of the new 2 s remain.
    REQUIRE(pool.fadeOut(slow, 2.0f).hasValue());
    pool.update(0.5f);
    CHECK(slotOf(pool, slow).fade == 0.25f);
    pool.update(0.5f);
    CHECK_FALSE(pool.isAlive(slow));
    CHECK(pool.statistics().retired == 2);
}

TEST_CASE("attached decals move with their Entity, hide while it is Inactive and retire when it goes")
{
    Fixture f;
    DecalPool pool(f.world, {.capacity = 4, .materialCapacity = 1});
    const DecalMaterial material = intern(pool);
    Transform crate;
    crate.position = Vec3(10.0f, 0.0f, 0.0f);
    const Entity box = f.world.create(crate);
    DecalSpawn decal = at(material, Vec3(10.0f, 1.0f, 0.0f));
    decal.attachTo = box;
    const DecalHandle handle = spawn(pool, decal);
    const DecalHandle loose = spawn(pool, at(material, Vec3(0.0f)));

    // The box moves and turns a quarter turn about +y: the mark keeps its place on it.
    Transform& moved = f.world.get<Transform>(box);
    moved.position = Vec3(0.0f, 0.0f, 5.0f);
    moved.rotation = glm::angleAxis(1.5707964f, Vec3(0.0f, 1.0f, 0.0f));
    pool.update(0.1f);
    CHECK(glm::length(Vec3(slotOf(pool, handle).world[3]) - Vec3(0.0f, 1.0f, 5.0f)) < 1e-5f);
    CHECK(Vec3(slotOf(pool, loose).world[3]) == Vec3(0.0f));

    // Inactive: kept, hidden, not moved.
    f.world.emplace<Inactive>(box);
    f.world.get<Transform>(box).position = Vec3(0.0f, 0.0f, -5.0f);
    pool.update(0.1f);
    REQUIRE(pool.isAlive(handle));
    CHECK(slotOf(pool, handle).hidden);
    CHECK(glm::length(Vec3(slotOf(pool, handle).world[3]) - Vec3(0.0f, 1.0f, 5.0f)) < 1e-5f);
    f.world.remove<Inactive>(box);
    pool.update(0.1f);
    CHECK_FALSE(slotOf(pool, handle).hidden);
    CHECK(glm::length(Vec3(slotOf(pool, handle).world[3]) - Vec3(0.0f, 1.0f, -5.0f)) < 1e-5f);

    // Destroyed: retired at the next update, and a new Entity in its index is not followed.
    f.world.destroy(box);
    const Entity successor = f.world.create(Transform{});
    pool.update(0.1f);
    CHECK_FALSE(pool.isAlive(handle));
    CHECK(pool.isAlive(loose));
    CHECK(f.world.isAlive(successor));

    // Losing the Transform retires it too.
    const Entity holder = f.world.create(Transform{});
    decal.attachTo = holder;
    const DecalHandle lost = spawn(pool, decal);
    f.world.remove<Transform>(holder);
    pool.update(0.1f);
    CHECK_FALSE(pool.isAlive(lost));
    CHECK(pool.statistics().retired == 2);
}

TEST_CASE("decal pools given the same calls and fixed steps end bit-identical")
{
    const auto run = [](World& world, DecalPool& pool) {
        const DecalMaterial a = intern(pool);
        const DecalMaterial b = intern(pool, "game:/decals/blood.material");
        const Entity mover = world.create(Transform{});
        std::vector<DecalHandle> handles;
        for (u32 frame = 0; frame < 240; ++frame)
        {
            Transform& transform = world.get<Transform>(mover);
            transform.position = Vec3(0.1f * static_cast<f32>(frame), 0.0f, 0.0f);
            transform.rotation = glm::angleAxis(0.01f * static_cast<f32>(frame), Vec3(0.0f, 1.0f, 0.0f));
            DecalSpawn decal = at(frame % 2 == 0 ? a : b, Vec3(static_cast<f32>(frame % 7), 0.0f, 0.0f));
            decal.lifetime = 0.05f * static_cast<f32>(frame % 11);
            decal.fadeInSeconds = 0.03f * static_cast<f32>(frame % 5);
            decal.fadeOutSeconds = 0.07f * static_cast<f32>(frame % 3);
            decal.attachTo = frame % 3 == 0 ? mover : Entity{};
            handles.push_back(spawn(pool, decal));
            if (frame % 13 == 0)
            {
                static_cast<void>(pool.fadeOut(handles[frame / 2], 0.2f));
            }
            if (frame % 17 == 0)
            {
                static_cast<void>(pool.remove(handles[frame / 3]));
            }
            pool.update(1.0f / 60.0f);
        }
    };
    Fixture f;
    World other;
    DecalPool first(f.world, {.capacity = 32, .materialCapacity = 2});
    DecalPool second(other, {.capacity = 32, .materialCapacity = 2});
    run(f.world, first);
    run(other, second);
    const DecalPoolStatistics x = first.statistics();
    const DecalPoolStatistics y = second.statistics();
    CHECK(x.alive == y.alive);
    CHECK(x.evicted == y.evicted);
    CHECK(x.evicted > 0);
    CHECK(x.retired == y.retired);
    CHECK(x.retired > 0);
    REQUIRE(first.slots().size() == second.slots().size());
    for (usize i = 0; i < first.slots().size(); ++i)
    {
        CAPTURE(i);
        const PooledDecal& p = first.slots()[i];
        const PooledDecal& q = second.slots()[i];
        CHECK(p.handle == q.handle);
        CHECK(p.alive == q.alive);
        CHECK(p.sequence == q.sequence);
        CHECK(std::memcmp(&p.world, &q.world, sizeof(Mat4)) == 0);
        CHECK(std::memcmp(&p.fade, &q.fade, sizeof(f32)) == 0);
        CHECK(std::memcmp(&p.age, &q.age, sizeof(f32)) == 0);
    }
}

TEST_CASE("spawning, evicting, fading and updating decals does not allocate")
{
    Fixture f;
    DecalPool pool(f.world, {.capacity = 64, .materialCapacity = 4});
    const DecalMaterial material = intern(pool);
    const Entity mover = f.world.create(Transform{});
    const Entity sleeper = f.world.create(Transform{});
    f.world.emplace<Inactive>(sleeper);
    DecalSpawn attached = at(material, Vec3(0.0f));
    attached.attachTo = mover;
    attached.lifetime = 0.5f;
    DecalSpawn hidden = at(material, Vec3(0.0f));
    hidden.attachTo = sleeper;
    const AssetRef known("game:/decals/scorch.material");
    pool.update(0.0f);
    {
        test::ScopedAllocationCounter counter;
        for (u32 frame = 0; frame < 200; ++frame)
        {
            static_cast<void>(pool.spawn(frame % 2 == 0 ? attached : hidden));
            static_cast<void>(pool.spawn(at(material, Vec3(static_cast<f32>(frame)))));
            if (frame % 10 == 0)
            {
                static_cast<void>(pool.fadeOut(DecalHandle{frame % 64 + 1, 1}, 0.1f));
            }
            f.world.get<Transform>(mover).position.x += 0.1f;
            pool.update(1.0f / 60.0f);
        }
        static_cast<void>(pool.material(known));
        pool.clear();
        CHECK(counter.count() == 0);
    }
    CHECK(pool.statistics().evicted > 0);
}

TEST_CASE("DecalPoolService forwards every call to its DecalPool")
{
    Fixture f;
    DecalPool pool(f.world, {.capacity = 2, .materialCapacity = 1});
    DecalPoolService service(pool);
    DecalService& decals = service;
    CHECK(&service.decals() == &pool);
    CHECK(decals.capacity() == 2);
    const Expected<DecalMaterial, DecalError> material = decals.material(AssetRef("game:/decals/a.material"));
    REQUIRE(material.hasValue());
    CHECK(decals.material(AssetRef("game:/decals/b.material")).error() == DecalError::TooManyMaterials);
    const Expected<DecalHandle, DecalError> first = decals.spawn(at(*material, Vec3(0.0f)));
    const Expected<DecalHandle, DecalError> second = decals.spawn(at(*material, Vec3(1.0f)));
    REQUIRE(first.hasValue());
    REQUIRE(second.hasValue());
    CHECK(decals.aliveCount() == 2);
    CHECK(decals.isAlive(*first));
    REQUIRE(decals.fadeOut(*first, 0.0f).hasValue());
    pool.update(0.1f);
    CHECK_FALSE(decals.isAlive(*first));
    CHECK(decals.fadeOut(*first, 1.0f).error() == DecalError::NotFound);
    REQUIRE(decals.remove(*second).hasValue());
    CHECK(decals.remove(*second).error() == DecalError::NotFound);
    REQUIRE(decals.spawn(at(*material, Vec3(0.0f))).hasValue());
    decals.clear();
    CHECK(decals.aliveCount() == 0);
    CHECK(decalErrorName(DecalError::InvalidAttachment) == "InvalidAttachment");
}
