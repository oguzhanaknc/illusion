#include "Budget.hpp"

#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/DecalPool.hpp>

#include <vector>

using namespace illusion;

namespace
{

constexpr u32 kDecals = 4096;

} // namespace

// A full pool of 4096 decals: a quarter attached to 64 Entities, the rest in world space, all with fades and
// lifetimes long enough to stay. ADR 0066 target 40 us; measured 31 us (MSVC Release), budget 5x.
ILL_BENCHMARK("render/decal-pool-update-4096", 160'000.0)
{
    reflectCoreComponents();
    World world;
    std::vector<Entity> movers;
    for (u32 i = 0; i < 64; ++i)
    {
        Transform transform;
        transform.position = Vec3(static_cast<f32>(i), 0.0f, 0.0f);
        movers.push_back(world.create(transform));
    }
    DecalPool pool(world, {.capacity = kDecals, .materialCapacity = 4});
    const DecalMaterial material = pool.material(AssetRef("game:/decals/bench.material")).value();
    for (u32 i = 0; i < kDecals; ++i)
    {
        DecalSpawn decal;
        decal.material = material;
        decal.position = Vec3(static_cast<f32>(i % 64), 0.0f, static_cast<f32>(i / 64));
        decal.lifetime = 1.0e6f;
        decal.fadeInSeconds = 0.5f;
        decal.attachTo = i % 4 == 0 ? movers[i % movers.size()] : Entity{};
        static_cast<void>(pool.spawn(decal));
    }
    bench.run("update 4096 pooled decals", [&] { pool.update(1.0f / 60.0f); });
}

// Spawns into a full pool, so that every spawn also replaces the oldest decal. ADR 0066 target 100 ns;
// measured 45 ns (MSVC Release), budget 5x.
ILL_BENCHMARK("render/decal-spawn", 250.0)
{
    reflectCoreComponents();
    World world;
    DecalPool pool(world, {.capacity = kDecals, .materialCapacity = 4});
    const DecalMaterial material = pool.material(AssetRef("game:/decals/bench.material")).value();
    DecalSpawn decal;
    decal.material = material;
    decal.rotation = decalRotation(Vec3(0.0f, 1.0f, 0.0f), 0.3f);
    decal.lifetime = 30.0f;
    for (u32 i = 0; i < kDecals; ++i)
    {
        static_cast<void>(pool.spawn(decal));
    }
    f32 x = 0.0f;
    bench.run("spawn a decal into a full pool", [&] {
        x += 0.01f;
        decal.position.x = x;
        ankerl::nanobench::doNotOptimizeAway(pool.spawn(decal));
    });
}
