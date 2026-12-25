// The CPU side of irradiance volumes (docs/adr/0073-reflection-and-irradiance-probes.md): which volumes are
// resident, their place in the atlases, the view's records and the average irradiance that normalises the
// reflection probes.

#include "IrradianceVolumes.hpp"
#include "TestSupport.hpp"

#include <doctest/doctest.h>
#include <glm/gtc/packing.hpp>

#include <array>
#include <cstring>
#include <memory>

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

IrradianceVolume volumeOf(std::array<u32, 3> counts, Vec3 size = Vec3(4.0f), i32 priority = 0)
{
    IrradianceVolume volume;
    volume.size = size;
    volume.probeCounts = counts;
    volume.blendDistance = 0.0f;
    volume.priority = priority;
    return volume;
}

// Baked data whose probe p has the first SH coefficient (grey, @p average(p)) and is live unless @p dead(p);
// every distance texel of probe p holds (p, p * p).
template <class Average, class Dead>
std::shared_ptr<const ProbeData> dataOf(std::array<u32, 3> counts, Average average, Dead dead)
{
    ProbeData data;
    data.kind = ProbeKind::Irradiance;
    data.size = Vec3(4.0f);
    data.faceSize = kIrradianceDistanceTexels;
    data.mipCount = 1;
    data.probeCounts = counts;
    const u32 probes = irradianceProbeCount(counts);
    data.payload.resize(irradiancePayloadBytes(probes));
    for (u32 p = 0; p < probes; ++p)
    {
        const f32 value = average(p);
        const u64 first = glm::packHalf4x16(Vec4(value, value, value, 0.0f));
        std::memcpy(data.payload.data() + p * 56u, &first, sizeof(first));
        const u64 last = glm::packHalf4x16(Vec4(0.0f, 0.0f, 0.0f, dead(p) ? 0.0f : 1.0f));
        std::memcpy(data.payload.data() + p * 56u + 48u, &last, sizeof(last));
        for (u32 t = 0; t < 256; ++t)
        {
            const u32 moments = glm::packHalf2x16(Vec2(static_cast<f32>(p), static_cast<f32>(p * p)));
            std::memcpy(data.payload.data() + probes * 56u + (p * 256u + t) * 4u, &moments, sizeof(moments));
        }
    }
    return std::make_shared<const ProbeData>(std::move(data));
}

std::shared_ptr<const ProbeData> uniformData(std::array<u32, 3> counts, f32 value)
{
    return dataOf(counts, [value](u32) { return value; }, [](u32) { return false; });
}

f32 luminanceOf(f32 grey)
{
    return grey * (0.2126f + 0.7152f + 0.0722f);
}

} // namespace

TEST_CASE("irradiance volumes become resident by priority, then the smallest box, up to the configured count")
{
    IrradianceVolumeSet set;
    set.configure(2);
    const std::array<u32, 3> counts{2, 2, 2};
    const auto data = uniformData(counts, 1.0f);
    set.beginFrame();
    set.add(entityAt(1), at(Vec3(0.0f)), volumeOf(counts, Vec3(8.0f)), data);
    set.add(entityAt(2), at(Vec3(0.0f)), volumeOf(counts, Vec3(2.0f)), data);
    set.add(entityAt(3), at(Vec3(0.0f)), volumeOf(counts, Vec3(16.0f), 5), data);
    CHECK(set.update());
    CHECK(set.resident() == 2);
    CHECK(set.dropped() == 1);
    CHECK(set.probes() == 16);
    std::array<GpuIrradianceVolume, 8> records{};
    REQUIRE(set.buildRecords(kEverywhere, records) == 2);
    // The high-priority volume first, then the smaller of the two others.
    CHECK(records[0].halfSize.x == doctest::Approx(8.0f));
    CHECK(records[0].counts.w == 0.0f);
    CHECK(records[1].halfSize.x == doctest::Approx(1.0f));
    CHECK(records[1].counts.w == 8.0f);
    CHECK(records[1].counts.x == 2.0f);
}

TEST_CASE("irradiance volumes ignore missing, mismatched and non-finite data")
{
    IrradianceVolumeSet set;
    set.configure(8);
    const std::array<u32, 3> counts{2, 3, 2};
    set.beginFrame();
    set.add(entityAt(1), at(Vec3(0.0f)), volumeOf(counts), nullptr);
    set.add(entityAt(2), at(Vec3(0.0f)), volumeOf({2, 2, 2}), uniformData(counts, 1.0f));
    set.add(entityAt(3), at(Vec3(std::numeric_limits<f32>::quiet_NaN())), volumeOf(counts),
            uniformData(counts, 1.0f));
    IrradianceVolume flat = volumeOf(counts);
    flat.size.y = 0.0f;
    set.add(entityAt(4), at(Vec3(0.0f)), flat, uniformData(counts, 1.0f));
    ProbeData reflection;
    set.add(entityAt(5), at(Vec3(0.0f)), volumeOf(counts), std::make_shared<const ProbeData>(reflection));
    CHECK_FALSE(set.update());
    CHECK(set.resident() == 0);
    CHECK(set.probes() == 0);
}

TEST_CASE("the atlases are packed again only when the resident volumes or their data change")
{
    IrradianceVolumeSet set;
    set.configure(8);
    const std::array<u32, 3> counts{3, 2, 2};
    const auto first = dataOf(counts, [](u32 p) { return static_cast<f32>(p); }, [](u32) { return false; });
    const auto frame = [&](const std::shared_ptr<const ProbeData>& data, Vec3 position) {
        set.beginFrame();
        set.add(entityAt(7), at(position), volumeOf(counts), data);
        return set.update();
    };
    CHECK(frame(first, Vec3(0.0f)));
    CHECK(set.shAtlasSize() == UVec3(64u * kIrradianceShTexels, 1u, 1u));
    CHECK(set.distanceAtlasSize() == UVec2(128u * 16u, 16u));
    // Probe 5's first texel lands at x = 35 of row 0; its distance map at tile 5.
    const u64 texel = set.shTexels()[5u * kIrradianceShTexels];
    CHECK(glm::unpackHalf4x16(texel).x == 5.0f);
    const u32 moments =
        set.distanceTexels()[static_cast<usize>(3) * set.distanceAtlasSize().x + 5u * 16u + 2u];
    CHECK(glm::unpackHalf2x16(moments).x == 5.0f);
    CHECK(glm::unpackHalf2x16(moments).y == 25.0f);
    // Moving the volume changes its record, not the atlases.
    CHECK_FALSE(frame(first, Vec3(1.0f, 0.0f, 0.0f)));
    std::array<GpuIrradianceVolume, 1> records{};
    REQUIRE(set.buildRecords(kEverywhere, records) == 1);
    CHECK(records[0].worldToBox[3].x == doctest::Approx(-1.0f));
    // New data is packed again.
    CHECK(frame(uniformData(counts, 2.0f), Vec3(0.0f)));
    CHECK(glm::unpackHalf4x16(set.shTexels()[5u * kIrradianceShTexels]).x == 2.0f);
    // Without volumes the atlases empty.
    set.beginFrame();
    CHECK(set.update());
    CHECK(set.probes() == 0);
}

TEST_CASE("large irradiance volumes fill several slices and rows of the atlases")
{
    IrradianceVolumeSet set;
    set.configure(8);
    const std::array<u32, 3> counts{32, 16, 16};
    set.beginFrame();
    set.add(entityAt(1), at(Vec3(0.0f)), volumeOf(counts), uniformData(counts, 1.0f));
    CHECK(set.update());
    CHECK(set.probes() == 8192u);
    CHECK(set.shAtlasSize() == UVec3(64u * kIrradianceShTexels, 64u, 2u));
    CHECK(set.distanceAtlasSize() == UVec2(2048u, 64u * 16u));
    CHECK(set.shTexels().size() == static_cast<usize>(448) * 64 * 2);
}

TEST_CASE("records leave out volumes outside the view")
{
    IrradianceVolumeSet set;
    set.configure(8);
    const std::array<u32, 3> counts{2, 2, 2};
    set.beginFrame();
    set.add(entityAt(1), at(Vec3(0.0f, 0.0f, -10.0f)), volumeOf(counts), uniformData(counts, 1.0f));
    set.add(entityAt(2), at(Vec3(0.0f, 0.0f, 50.0f)), volumeOf(counts), uniformData(counts, 1.0f));
    REQUIRE(set.update());
    const Mat4 projection = perspectiveReversedZ(1.0f, 1.0f, 0.1f);
    const Frustum frustum = Frustum::fromViewProjection(projection);
    std::array<GpuIrradianceVolume, 8> records{};
    REQUIRE(set.buildRecords(frustum, records) == 1);
    CHECK(records[0].worldToBox[3].z == doctest::Approx(10.0f));
}

TEST_CASE("the average irradiance interpolates live probes, blends volumes and leaves the rest to the sky")
{
    IrradianceVolumeSet set;
    set.configure(8);
    const std::array<u32, 3> counts{2, 2, 2};
    // A 4 m volume: probes at x = -2 hold 1, at x = 2 hold 3.
    const auto ramp =
        dataOf(counts, [](u32 p) { return (p & 1u) != 0u ? 3.0f : 1.0f; }, [](u32) { return false; });
    set.beginFrame();
    set.add(entityAt(1), at(Vec3(0.0f)), volumeOf(counts), ramp);
    REQUIRE(set.update());
    const Vec3 sky(10.0f);
    CHECK(set.averageIrradiance(Vec3(0.0f), sky) == doctest::Approx(luminanceOf(2.0f)).epsilon(1e-3));
    CHECK(set.averageIrradiance(Vec3(1.0f, 0.5f, -0.5f), sky) ==
          doctest::Approx(luminanceOf(2.5f)).epsilon(1e-3));
    CHECK(set.averageIrradiance(Vec3(5.0f, 0.0f, 0.0f), sky) ==
          doctest::Approx(luminanceOf(10.0f)).epsilon(1e-3));

    // Dead probes are left out: with the x = 2 side dead, the left side's value remains.
    const auto halfDead = dataOf(
        counts, [](u32 p) { return (p & 1u) != 0u ? 3.0f : 1.0f; }, [](u32 p) { return (p & 1u) != 0u; });
    set.beginFrame();
    set.add(entityAt(1), at(Vec3(0.0f)), volumeOf(counts), halfDead);
    REQUIRE(set.update());
    CHECK(set.averageIrradiance(Vec3(1.5f, 0.0f, 0.0f), sky) ==
          doctest::Approx(luminanceOf(1.0f)).epsilon(1e-3));

    // Within the blend distance of its faces a volume shares the point with the sky.
    IrradianceVolume soft = volumeOf(counts);
    soft.blendDistance = 1.0f;
    set.beginFrame();
    set.add(entityAt(1), at(Vec3(0.0f)), soft, uniformData(counts, 2.0f));
    REQUIRE(set.update());
    CHECK(set.averageIrradiance(Vec3(1.5f, 0.0f, 0.0f), sky) ==
          doctest::Approx(luminanceOf(6.0f)).epsilon(1e-3));

    // A higher-priority volume takes the point first.
    set.beginFrame();
    set.add(entityAt(1), at(Vec3(0.0f)), volumeOf(counts), uniformData(counts, 2.0f));
    set.add(entityAt(2), at(Vec3(0.0f)), volumeOf(counts, Vec3(4.0f), 1), uniformData(counts, 5.0f));
    REQUIRE(set.update());
    CHECK(set.averageIrradiance(Vec3(0.0f), sky) == doctest::Approx(luminanceOf(5.0f)).epsilon(1e-3));
}

TEST_CASE("a volume is live only with surface maps, and switching it packs the baked light again")
{
    const std::array<u32, 3> counts{2, 2, 2};
    ProbeData surfaces = *uniformData(counts, 1.0f);
    surfaces.surfaceTexels = kIrradianceSurfaceTexels;
    surfaces.payload.resize(irradiancePayloadBytes(8, kIrradianceSurfaceTexels));
    const auto withSurfaces = std::make_shared<const ProbeData>(std::move(surfaces));
    const auto without = uniformData(counts, 1.0f);
    IrradianceVolume live = volumeOf(counts, Vec3(4.0f), 1);
    live.live = true;

    IrradianceVolumeSet set;
    set.configure(4);
    const auto frame = [&] {
        set.beginFrame();
        set.add(entityAt(1), at(Vec3(1.0f, 0.0f, 0.0f)), volumeOf(counts, Vec3(4.0f), 2), without);
        set.add(entityAt(2), at(Vec3(2.0f, 0.0f, 0.0f)), live, withSurfaces);
        IrradianceVolume noMaps = volumeOf(counts, Vec3(4.0f), 0);
        noMaps.live = true;
        set.add(entityAt(3), at(Vec3(3.0f, 0.0f, 0.0f)), noMaps, without);
        return set.update();
    };
    CHECK(frame());
    CHECK_FALSE(frame());
    std::array<LiveIrradianceVolume, IrradianceVolumeSet::kMaxVolumes> volumes;
    REQUIRE(set.liveVolumes(volumes) == 1);
    CHECK(volumes[0].record == 1);
    CHECK(volumes[0].firstProbe == 8);
    CHECK(volumes[0].probes == 8);
    CHECK(volumes[0].bounds.center.x == 2.0f);
    CHECK(volumes[0].data == withSurfaces.get());
    std::array<GpuIrradianceVolume, IrradianceVolumeSet::kMaxVolumes> records;
    REQUIRE(set.buildAllRecords(records) == 3);
    CHECK(records[1].counts.w == 8.0f);

    live.live = false;
    CHECK(frame());
    CHECK(set.liveVolumes(volumes) == 0);
}
