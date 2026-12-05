#include "ReflectionProbes.hpp"
#include "TestSupport.hpp"

#include <illusion/render/ProbeRefreshService.hpp>

#include <doctest/doctest.h>

#include <array>
#include <limits>
#include <vector>

using namespace illusion;

namespace
{

const Frustum kEverywhere{};

Entity entityAt(u32 index)
{
    Entity entity;
    entity.index = index;
    entity.generation = 1;
    return entity;
}

Transform at(Vec3 position)
{
    Transform transform;
    transform.position = position;
    return transform;
}

// Adds @p probes for one frame, schedules and marks every capture drawn; returns how many were captured.
usize frame(ReflectionProbeScheduler& scheduler, std::span<const std::pair<Entity, Vec3>> probes,
            const ReflectionProbe& probe = {})
{
    scheduler.beginFrame();
    for (const auto& [entity, position] : probes)
    {
        scheduler.add(entity, at(position), probe);
    }
    scheduler.schedule(Vec3(0.0f));
    const usize captured = scheduler.captures().size();
    for (usize i = 0; i < captured; ++i)
    {
        scheduler.markCaptured(i);
    }
    return captured;
}

} // namespace

TEST_CASE("reflection probes are captured nearest first, within the per-frame budget, and once")
{
    ReflectionProbeScheduler scheduler;
    scheduler.configure(8, 2);
    const std::array probes{std::pair{entityAt(3), Vec3(9.0f, 0.0f, 0.0f)},
                            std::pair{entityAt(1), Vec3(1.0f, 0.0f, 0.0f)},
                            std::pair{entityAt(2), Vec3(-1.0f, 0.0f, 0.0f)}};
    scheduler.beginFrame();
    for (const auto& [entity, position] : probes)
    {
        scheduler.add(entity, at(position), ReflectionProbe{});
    }
    scheduler.schedule(Vec3(0.0f));
    REQUIRE(scheduler.captures().size() == 2);
    // Equal distances go by Entity index.
    CHECK(scheduler.captures()[0].entity == entityAt(1));
    CHECK(scheduler.captures()[1].entity == entityAt(2));
    CHECK(scheduler.captures()[0].position == Vec3(1.0f, 0.0f, 0.0f));
    CHECK(scheduler.pending() == 1);
    scheduler.markCaptured(0);
    scheduler.markCaptured(1);
    CHECK(scheduler.used());

    CHECK(frame(scheduler, probes) == 1);
    CHECK(scheduler.pending() == 0);
    CHECK(frame(scheduler, probes) == 0);
}

TEST_CASE("a probe is captured again when its position, near plane or layers change, or on request")
{
    ReflectionProbeScheduler scheduler;
    scheduler.configure(4, 4);
    const Entity entity = entityAt(5);
    std::array probes{std::pair{entity, Vec3(0.0f)}};
    ReflectionProbe probe;
    CHECK(frame(scheduler, probes, probe) == 1);

    probe.size = Vec3(2.0f);
    probe.intensity = 3.0f;
    probe.priority = 4;
    probe.blendDistance = 0.1f;
    probe.boxProjection = false;
    CHECK(frame(scheduler, probes, probe) == 0);
    probe.nearPlane = 0.5f;
    CHECK(frame(scheduler, probes, probe) == 1);
    probe.captureLayers = 1u;
    CHECK(frame(scheduler, probes, probe) == 1);
    probes[0].second = Vec3(0.0f, 1.0f, 0.0f);
    CHECK(frame(scheduler, probes, probe) == 1);
    CHECK(frame(scheduler, probes, probe) == 0);

    scheduler.refresh(entity);
    CHECK(frame(scheduler, probes, probe) == 1);
    scheduler.refresh(entityAt(99));
    CHECK(frame(scheduler, probes, probe) == 0);
    scheduler.refreshAll();
    CHECK(frame(scheduler, probes, probe) == 1);
}

TEST_CASE("realtime probes take turns after the probes that need a first capture")
{
    ReflectionProbeScheduler scheduler;
    scheduler.configure(8, 1);
    ReflectionProbe realtime;
    realtime.mode = ReflectionProbeMode::Realtime;
    const auto add = [&](Entity entity, Vec3 position, const ReflectionProbe& probe) {
        scheduler.add(entity, at(position), probe);
    };
    const auto run = [&](bool withBaked) {
        scheduler.beginFrame();
        add(entityAt(1), Vec3(1.0f, 0.0f, 0.0f), realtime);
        add(entityAt(2), Vec3(2.0f, 0.0f, 0.0f), realtime);
        if (withBaked)
        {
            add(entityAt(3), Vec3(5.0f, 0.0f, 0.0f), ReflectionProbe{});
        }
        scheduler.schedule(Vec3(0.0f));
        REQUIRE(scheduler.captures().size() == 1);
        const Entity captured = scheduler.captures()[0].entity;
        scheduler.markCaptured(0);
        return captured;
    };
    CHECK(run(false) == entityAt(1));
    CHECK(run(false) == entityAt(2));
    // A new baked probe needs its first capture before the realtime ones' next turn.
    CHECK(run(true) == entityAt(3));
    CHECK(scheduler.pending() == 0);
    CHECK(run(true) == entityAt(1));
    CHECK(run(true) == entityAt(2));
    CHECK(run(true) == entityAt(1));
}

TEST_CASE("probes beyond the slots are dropped and take the slot unseen for longest when it frees")
{
    ReflectionProbeScheduler scheduler;
    scheduler.configure(2, 4);
    const std::array three{std::pair{entityAt(1), Vec3(0.0f)}, std::pair{entityAt(2), Vec3(1.0f)},
                           std::pair{entityAt(3), Vec3(2.0f)}};
    CHECK(frame(scheduler, three) == 2);
    CHECK(scheduler.dropped() == 1);

    // Entity 1 leaves; entity 3 takes its slot and needs a capture, entity 2 keeps its own.
    const std::array later{std::pair{entityAt(2), Vec3(1.0f)}, std::pair{entityAt(3), Vec3(2.0f)}};
    scheduler.beginFrame();
    for (const auto& [entity, position] : later)
    {
        scheduler.add(entity, at(position), ReflectionProbe{});
    }
    scheduler.schedule(Vec3(0.0f));
    REQUIRE(scheduler.captures().size() == 1);
    CHECK(scheduler.captures()[0].entity == entityAt(3));
    CHECK(scheduler.captures()[0].slot == 0);
    CHECK(scheduler.dropped() == 0);
    scheduler.markCaptured(0);

    // Only captured probes have records.
    std::array<GpuReflectionProbe, 4> records{};
    CHECK(scheduler.buildRecords(kEverywhere, records) == 2);

    // A reused generation of an index is another entity.
    Entity reborn = entityAt(2);
    reborn.generation = 2;
    const std::array reused{std::pair{reborn, Vec3(1.0f)}};
    CHECK(frame(scheduler, reused) == 1);
}

TEST_CASE("view records go by priority, then the smallest box, then Entity index, and hold the box")
{
    ReflectionProbeScheduler scheduler;
    scheduler.configure(8, 8);
    ReflectionProbe big;
    big.size = Vec3(10.0f);
    ReflectionProbe small;
    small.size = Vec3(2.0f, 4.0f, 6.0f);
    small.blendDistance = 0.25f;
    small.intensity = 2.0f;
    small.boxProjection = false;
    ReflectionProbe important = big;
    important.priority = 1;
    Transform turned = at(Vec3(1.0f, 2.0f, 3.0f));
    turned.rotation = glm::angleAxis(1.5707964f, Vec3(0.0f, 1.0f, 0.0f));
    turned.scale = Vec3(2.0f, 1.0f, 1.0f);

    scheduler.beginFrame();
    scheduler.add(entityAt(4), at(Vec3(0.0f)), big);
    scheduler.add(entityAt(7), turned, small);
    scheduler.add(entityAt(2), at(Vec3(0.0f)), big);
    scheduler.add(entityAt(9), at(Vec3(0.0f)), important);
    scheduler.schedule(Vec3(0.0f));
    for (usize i = 0; i < scheduler.captures().size(); ++i)
    {
        scheduler.markCaptured(i);
    }
    std::array<GpuReflectionProbe, 8> records{};
    REQUIRE(scheduler.buildRecords(kEverywhere, records) == 4);
    CHECK(records[0].params.x == 3.0f); // entity 9: slot 3, highest priority
    CHECK(records[1].params.x == 1.0f); // entity 7: the smallest box
    CHECK(records[2].params.x == 2.0f); // entity 2 before entity 4 (slot 0)
    CHECK(records[3].params.x == 0.0f);

    const GpuReflectionProbe& record = records[1];
    CHECK(record.halfSize.x == doctest::Approx(2.0f));
    CHECK(record.halfSize.y == doctest::Approx(2.0f));
    CHECK(record.halfSize.z == doctest::Approx(3.0f));
    CHECK(record.halfSize.w == doctest::Approx(0.25f));
    CHECK(record.params.y == 2.0f);
    CHECK(record.params.z == 0.0f);
    // World to box: the centre goes to the origin, the box's local +x (world -z after the turn) to +x.
    const Vec4 centre = record.worldToBox * Vec4(1.0f, 2.0f, 3.0f, 1.0f);
    CHECK(glm::length(Vec3(centre)) < 1e-5f);
    const Vec4 along = record.worldToBox * Vec4(1.0f, 2.0f, 2.0f, 1.0f);
    CHECK(along.x == doctest::Approx(1.0f));
    CHECK(std::abs(along.y) < 1e-5f);
    CHECK(std::abs(along.z) < 1e-5f);

    // A record limit drops the rest of the order.
    std::array<GpuReflectionProbe, 2> two{};
    CHECK(scheduler.buildRecords(kEverywhere, two) == 2);
    CHECK(scheduler.dropped() == 2);
}

TEST_CASE("probes outside the frustum have no record and non-finite probes are ignored")
{
    ReflectionProbeScheduler scheduler;
    scheduler.configure(4, 4);
    ReflectionProbe probe;
    probe.size = Vec3(2.0f);
    std::array probes{std::pair{entityAt(1), Vec3(0.0f, 0.0f, -10.0f)},
                      std::pair{entityAt(2), Vec3(0.0f, 0.0f, 10.0f)}};
    CHECK(frame(scheduler, probes, probe) == 2);
    const Mat4 view = glm::lookAt(Vec3(0.0f), Vec3(0.0f, 0.0f, -1.0f), Vec3(0.0f, 1.0f, 0.0f));
    const Frustum frustum = Frustum::fromViewProjection(perspectiveReversedZ(1.0f, 1.0f, 0.1f) * view);
    std::array<GpuReflectionProbe, 4> records{};
    REQUIRE(scheduler.buildRecords(frustum, records) == 1);
    CHECK(records[0].params.x == 0.0f);

    ReflectionProbeScheduler other;
    other.configure(4, 4);
    ReflectionProbe broken;
    broken.size = Vec3(std::numeric_limits<f32>::quiet_NaN());
    other.beginFrame();
    other.add(entityAt(1), at(Vec3(0.0f)), broken);
    other.add(entityAt(2), at(Vec3(std::numeric_limits<f32>::infinity())), ReflectionProbe{});
    other.schedule(Vec3(0.0f));
    CHECK(other.captures().empty());
    CHECK_FALSE(other.used());
}

namespace
{

std::shared_ptr<const ProbeData> bakedData()
{
    auto data = std::make_shared<ProbeData>();
    data->faceSize = 1;
    data->mipCount = 1;
    data->payload.resize(probePayloadBytes(ProbeFormat::Rgba16F, 1, 1));
    return data;
}

// One frame of @p probes that all carry @p data; marks every upload and capture done.
void bakedFrame(ReflectionProbeScheduler& scheduler, std::span<const std::pair<Entity, Vec3>> probes,
                const std::shared_ptr<const ProbeData>& data, const ReflectionProbe& probe = {})
{
    scheduler.beginFrame();
    for (const auto& [entity, position] : probes)
    {
        scheduler.add(entity, at(position), probe, data);
    }
    scheduler.schedule(Vec3(0.0f));
    for (usize i = 0; i < scheduler.uploads().size(); ++i)
    {
        scheduler.markUploaded(i);
    }
    for (usize i = 0; i < scheduler.captures().size(); ++i)
    {
        scheduler.markCaptured(i);
    }
}

} // namespace

TEST_CASE("probes with baked data are uploaded once, nearest first and within the per-frame budget")
{
    ReflectionProbeScheduler scheduler;
    scheduler.configure(16, 4);
    const std::shared_ptr<const ProbeData> data = bakedData();
    std::vector<std::pair<Entity, Vec3>> probes;
    for (u32 i = 0; i < ReflectionProbeScheduler::kUploadsPerFrame + 2; ++i)
    {
        probes.emplace_back(entityAt(i + 1), Vec3(static_cast<f32>(20 - i), 0.0f, 0.0f));
    }
    scheduler.beginFrame();
    for (const auto& [entity, position] : probes)
    {
        scheduler.add(entity, at(position), ReflectionProbe{}, data);
    }
    scheduler.schedule(Vec3(0.0f));
    CHECK(scheduler.captures().empty());
    REQUIRE(scheduler.uploads().size() == ReflectionProbeScheduler::kUploadsPerFrame);
    CHECK(scheduler.uploads()[0].entity == entityAt(10));
    CHECK(scheduler.uploads()[0].data == data.get());
    CHECK(scheduler.pending() == 2);
    CHECK_FALSE(scheduler.state(entityAt(10)).has_value());
    for (usize i = 0; i < scheduler.uploads().size(); ++i)
    {
        scheduler.markUploaded(i);
    }
    const std::optional<ReflectionProbeState> state = scheduler.state(entityAt(10));
    REQUIRE(state.has_value());
    CHECK(state->position == Vec3(11.0f, 0.0f, 0.0f));

    bakedFrame(scheduler, probes, data);
    bakedFrame(scheduler, probes, data);
    CHECK(scheduler.uploads().empty());
    CHECK(scheduler.captures().empty());
    CHECK(scheduler.pending() == 0);
    std::array<GpuReflectionProbe, 16> records{};
    CHECK(scheduler.buildRecords(kEverywhere, records) == probes.size());

    // Moving a baked probe does not capture it; new data is uploaded again.
    const std::array moved{std::pair{entityAt(1), Vec3(3.0f, 3.0f, 3.0f)}};
    bakedFrame(scheduler, moved, data);
    CHECK(scheduler.captures().empty());
    CHECK(scheduler.uploads().empty());
    const std::shared_ptr<const ProbeData> newer = bakedData();
    scheduler.beginFrame();
    scheduler.add(entityAt(1), at(Vec3(3.0f)), ReflectionProbe{}, newer);
    scheduler.schedule(Vec3(0.0f));
    REQUIRE(scheduler.uploads().size() == 1);
    CHECK(scheduler.uploads()[0].data == newer.get());
}

TEST_CASE("a refresh captures a probe with baked data, and a probe that loses its data is captured")
{
    ReflectionProbeScheduler scheduler;
    scheduler.configure(4, 4);
    const std::shared_ptr<const ProbeData> data = bakedData();
    const std::array probes{std::pair{entityAt(1), Vec3(1.0f, 0.0f, 0.0f)}};
    bakedFrame(scheduler, probes, data);

    scheduler.refresh(entityAt(1));
    scheduler.beginFrame();
    scheduler.add(entityAt(1), at(Vec3(1.0f, 0.0f, 0.0f)), ReflectionProbe{}, data);
    scheduler.schedule(Vec3(0.0f));
    CHECK(scheduler.uploads().empty());
    REQUIRE(scheduler.captures().size() == 1);
    scheduler.markCaptured(0);
    // The capture stands; the data is not uploaded over it.
    bakedFrame(scheduler, probes, data);
    CHECK(scheduler.uploads().empty());
    CHECK(scheduler.captures().empty());

    // Realtime probes with data still take turns.
    ReflectionProbe realtime;
    realtime.mode = ReflectionProbeMode::Realtime;
    scheduler.beginFrame();
    scheduler.add(entityAt(1), at(Vec3(1.0f, 0.0f, 0.0f)), realtime, data);
    scheduler.schedule(Vec3(0.0f));
    CHECK(scheduler.captures().size() == 1);

    CHECK(frame(scheduler, probes) == 1);
    CHECK(frame(scheduler, probes) == 0);
}

TEST_CASE("refreshing every probe also captures baked probes first given a slot in the next frame")
{
    ReflectionProbeScheduler scheduler;
    scheduler.configure(4, 4);
    const std::shared_ptr<const ProbeData> data = bakedData();
    scheduler.refreshAll();
    scheduler.beginFrame();
    scheduler.add(entityAt(1), at(Vec3(0.0f)), ReflectionProbe{}, data);
    scheduler.add(entityAt(2), at(Vec3(1.0f)), ReflectionProbe{}, data);
    scheduler.schedule(Vec3(0.0f));
    CHECK(scheduler.uploads().empty());
    CHECK(scheduler.captures().size() == 2);
    scheduler.markCaptured(0);
    scheduler.markCaptured(1);

    // Slots given out later are uploaded again.
    const std::array later{std::pair{entityAt(1), Vec3(0.0f)}, std::pair{entityAt(2), Vec3(1.0f)},
                           std::pair{entityAt(3), Vec3(2.0f)}};
    bakedFrame(scheduler, later, data);
    REQUIRE(scheduler.uploads().size() == 1);
    CHECK(scheduler.uploads()[0].entity == entityAt(3));
    CHECK(scheduler.captures().empty());
}

TEST_CASE("the probe refresh queue remembers entities once, asks for every probe when full and clears")
{
    ProbeRefreshQueue queue;
    ProbeRefreshService service(queue);
    CHECK(queue.empty());
    service.refreshReflectionProbe(entityAt(1));
    service.refreshReflectionProbe(entityAt(2));
    service.refreshReflectionProbe(entityAt(1));
    REQUIRE(queue.entities().size() == 2);
    CHECK(queue.entities()[1] == entityAt(2));
    CHECK_FALSE(queue.all());
    CHECK_FALSE(queue.empty());

    queue.clear();
    CHECK(queue.empty());
    for (u32 i = 0; i < ProbeRefreshQueue::kCapacity; ++i)
    {
        service.refreshReflectionProbe(entityAt(i + 1));
    }
    CHECK_FALSE(queue.all());
    service.refreshReflectionProbe(entityAt(ProbeRefreshQueue::kCapacity + 1));
    CHECK(queue.all());
    CHECK(queue.entities().empty());
    service.refreshReflectionProbe(entityAt(1)); // already asking for every probe
    CHECK(queue.entities().empty());

    queue.clear();
    service.refreshReflectionProbes();
    CHECK(queue.all());
    CHECK(&service.queue() == &queue);
}

TEST_CASE("the probe refresh queue does not allocate")
{
    ProbeRefreshQueue queue;
    ProbeRefreshService service(queue);
    const test::ScopedAllocationCounter counter;
    for (u32 i = 0; i < 2 * ProbeRefreshQueue::kCapacity; ++i)
    {
        service.refreshReflectionProbe(entityAt(i + 1));
    }
    queue.clear();
    CHECK(counter.count() == 0);
}
