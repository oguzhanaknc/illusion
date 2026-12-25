#include "IrradianceVolumes.hpp"

#include <illusion/core/Profiler.hpp>

#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace illusion
{
namespace
{

constexpr usize kShProbeBytes = kIrradianceShTexels * sizeof(u64);
constexpr usize kDistanceProbeTexels =
    static_cast<usize>(kIrradianceDistanceTexels) * kIrradianceDistanceTexels;

bool finite(Vec3 v) noexcept
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

f32 half(const std::byte* bytes) noexcept
{
    u16 bits = 0;
    std::memcpy(&bits, bytes, sizeof(bits));
    return glm::unpackHalf1x16(bits);
}

u32 divideUp(u32 value, u32 divisor) noexcept
{
    return (value + divisor - 1) / divisor;
}

} // namespace

void IrradianceVolumeSet::configure(u32 volumes)
{
    m_maxVolumes = std::clamp(volumes, 1u, kMaxVolumes);
    m_candidates.clear();
    m_resident.clear();
    m_packed.clear();
    m_shTexels.clear();
    m_distanceTexels.clear();
    m_shSize = UVec3(1u);
    m_distanceSize = UVec2(1u);
    m_probes = 0;
    m_dropped = 0;
}

void IrradianceVolumeSet::beginFrame()
{
    m_candidates.clear();
    m_dropped = 0;
}

void IrradianceVolumeSet::add(Entity entity, const Transform& transform, const IrradianceVolume& volume,
                              const std::shared_ptr<const ProbeData>& data,
                              const std::shared_ptr<const ProbeData>& alternate)
{
    if (!data || data->kind != ProbeKind::Irradiance || data->probeCounts != volume.probeCounts ||
        irradianceProbeCount(data->probeCounts) == 0 || data->payload.size() != probeDataPayloadBytes(*data))
    {
        return;
    }
    const Vec3 halfSize = glm::abs(volume.size * transform.scale) * 0.5f;
    const Quat rotation = transform.rotation;
    if (!finite(transform.position) || !finite(halfSize) ||
        !finite(Vec3(rotation.x, rotation.y, rotation.z)) || !std::isfinite(rotation.w) ||
        !std::isfinite(volume.blendDistance) || !std::isfinite(volume.intensity) ||
        !std::isfinite(volume.normalBias) || !std::isfinite(volume.viewBias) || halfSize.x <= 0.0f ||
        halfSize.y <= 0.0f || halfSize.z <= 0.0f)
    {
        return;
    }
    Volume& added = m_candidates.emplace_back();
    added.entity = entity;
    added.position = transform.position;
    added.rotation = glm::normalize(rotation);
    added.halfSize = halfSize;
    added.blendDistance = std::max(volume.blendDistance, 0.0f);
    added.intensity = std::max(volume.intensity, 0.0f);
    added.priority = volume.priority;
    added.normalBias = std::max(volume.normalBias, 0.0f);
    added.viewBias = std::max(volume.viewBias, 0.0f);
    added.counts = volume.probeCounts;
    added.data = data;
    added.live = volume.live && data->surfaceTexels != 0;
    if (added.live && alternate && alternate->kind == ProbeKind::Irradiance &&
        alternate->surfaceTexels != 0 && alternate->probeCounts == volume.probeCounts &&
        alternate->payload.size() == probeDataPayloadBytes(*alternate))
    {
        added.alternate = alternate;
    }
}

bool IrradianceVolumeSet::update()
{
    ILL_PROFILE_SCOPE();
    std::sort(m_candidates.begin(), m_candidates.end(), [](const Volume& left, const Volume& right) {
        if (left.priority != right.priority)
        {
            return left.priority > right.priority;
        }
        const f32 leftVolume = left.halfSize.x * left.halfSize.y * left.halfSize.z;
        const f32 rightVolume = right.halfSize.x * right.halfSize.y * right.halfSize.z;
        if (leftVolume != rightVolume)
        {
            return leftVolume < rightVolume;
        }
        return left.entity.index < right.entity.index;
    });
    const auto count = static_cast<u32>(std::min<usize>(m_candidates.size(), m_maxVolumes));
    m_dropped = static_cast<u32>(m_candidates.size()) - count;
    bool same = count == m_packed.size();
    for (u32 i = 0; same && i < count; ++i)
    {
        same = m_packed[i].entity == m_candidates[i].entity &&
               m_packed[i].data == m_candidates[i].data.get() &&
               m_packed[i].alternate == m_candidates[i].alternate.get() &&
               m_packed[i].live == m_candidates[i].live;
    }
    m_resident.assign(m_candidates.begin(), m_candidates.begin() + count);
    u32 first = 0;
    for (Volume& volume : m_resident)
    {
        volume.firstProbe = first;
        first += irradianceProbeCount(volume.counts);
    }
    if (same)
    {
        return false;
    }
    pack();
    return true;
}

void IrradianceVolumeSet::pack()
{
    ILL_PROFILE_SCOPE();
    m_packed.clear();
    m_probes = 0;
    for (const Volume& volume : m_resident)
    {
        m_packed.push_back(Packed{volume.entity, volume.data.get(), volume.alternate.get(), volume.live});
        m_probes += irradianceProbeCount(volume.counts);
    }
    if (m_probes == 0)
    {
        m_shSize = UVec3(1u);
        m_distanceSize = UVec2(1u);
        m_shTexels.assign(1, 0);
        m_distanceTexels.assign(1, 0);
        return;
    }
    const u32 rows = divideUp(m_probes, kShProbesX);
    m_shSize =
        UVec3(kShProbesX * kIrradianceShTexels, std::min(rows, kShProbesY), divideUp(rows, kShProbesY));
    m_distanceSize = UVec2(kDistanceTiles * kIrradianceDistanceTexels,
                           divideUp(m_probes, kDistanceTiles) * kIrradianceDistanceTexels);
    m_shTexels.assign(static_cast<usize>(m_shSize.x) * m_shSize.y * m_shSize.z, 0);
    m_distanceTexels.assign(static_cast<usize>(m_distanceSize.x) * m_distanceSize.y, 0);
    for (const Volume& volume : m_resident)
    {
        const u32 probes = irradianceProbeCount(volume.counts);
        const std::byte* sh = volume.data->payload.data();
        const std::byte* distances = sh + static_cast<usize>(probes) * kShProbeBytes;
        for (u32 probe = 0; probe < probes; ++probe)
        {
            const u32 index = volume.firstProbe + probe;
            const usize x = static_cast<usize>(index % kShProbesX) * kIrradianceShTexels;
            const usize y = (index / kShProbesX) % kShProbesY;
            const usize z = index / (kShProbesX * kShProbesY);
            std::memcpy(m_shTexels.data() + (z * m_shSize.y + y) * m_shSize.x + x, sh + probe * kShProbeBytes,
                        kShProbeBytes);
            const usize tileX = static_cast<usize>(index % kDistanceTiles) * kIrradianceDistanceTexels;
            const usize tileY = static_cast<usize>(index / kDistanceTiles) * kIrradianceDistanceTexels;
            for (u32 row = 0; row < kIrradianceDistanceTexels; ++row)
            {
                std::memcpy(m_distanceTexels.data() + (tileY + row) * m_distanceSize.x + tileX,
                            distances + (probe * kDistanceProbeTexels + row * kIrradianceDistanceTexels) * 4u,
                            kIrradianceDistanceTexels * sizeof(u32));
            }
        }
    }
}

u32 IrradianceVolumeSet::buildRecords(const Frustum& frustum, std::span<GpuIrradianceVolume> out) const
{
    u32 count = 0;
    for (const Volume& volume : m_resident)
    {
        if (count == out.size())
        {
            break;
        }
        if (!frustum.intersects(Sphere{volume.position, glm::length(volume.halfSize)}))
        {
            continue;
        }
        out[count++] = record(volume);
    }
    return count;
}

u32 IrradianceVolumeSet::buildAllRecords(std::span<GpuIrradianceVolume, kMaxVolumes> out) const
{
    for (usize i = 0; i < m_resident.size(); ++i)
    {
        out[i] = record(m_resident[i]);
    }
    return resident();
}

u32 IrradianceVolumeSet::liveVolumes(std::span<LiveIrradianceVolume, kMaxVolumes> out) const
{
    u32 count = 0;
    for (u32 i = 0; i < resident(); ++i)
    {
        const Volume& volume = m_resident[i];
        if (volume.live)
        {
            out[count++] = LiveIrradianceVolume{volume.entity,
                                                i,
                                                volume.firstProbe,
                                                irradianceProbeCount(volume.counts),
                                                Sphere{volume.position, glm::length(volume.halfSize)},
                                                volume.data.get(),
                                                volume.alternate.get()};
        }
    }
    return count;
}

GpuIrradianceVolume IrradianceVolumeSet::record(const Volume& volume) noexcept
{
    const Mat3 toBox = glm::transpose(glm::mat3_cast(volume.rotation));
    GpuIrradianceVolume record;
    record.worldToBox = Mat4(toBox);
    record.worldToBox[3] = Vec4(-(toBox * volume.position), 1.0f);
    record.halfSize = Vec4(volume.halfSize, volume.blendDistance);
    record.counts = Vec4(static_cast<f32>(volume.counts[0]), static_cast<f32>(volume.counts[1]),
                         static_cast<f32>(volume.counts[2]), static_cast<f32>(volume.firstProbe));
    record.params = Vec4(volume.intensity, volume.normalBias, volume.viewBias, 0.0f);
    return record;
}

Vec3 IrradianceVolumeSet::probeAverage(const Volume& volume, u32 probe) const noexcept
{
    const std::byte* texels = volume.data->payload.data() + static_cast<usize>(probe) * kShProbeBytes;
    return Vec3(half(texels), half(texels + 2), half(texels + 4));
}

f32 IrradianceVolumeSet::averageIrradiance(Vec3 point, Vec3 sky) const noexcept
{
    Vec3 sum(0.0f);
    f32 coverage = 0.0f;
    for (const Volume& volume : m_resident)
    {
        if (coverage >= 0.999f)
        {
            break;
        }
        const Vec3 local = glm::conjugate(volume.rotation) * (point - volume.position);
        const Vec3 toFaces = volume.halfSize - glm::abs(local);
        const f32 inside = std::min({toFaces.x, toFaces.y, toFaces.z});
        if (inside <= 0.0f)
        {
            continue;
        }
        const Vec3 counts(static_cast<f32>(volume.counts[0]), static_cast<f32>(volume.counts[1]),
                          static_cast<f32>(volume.counts[2]));
        const Vec3 spacing = 2.0f * volume.halfSize / (counts - 1.0f);
        const Vec3 grid = glm::clamp((local + volume.halfSize) / spacing, Vec3(0.0f), counts - 1.0f);
        const Vec3 base = glm::min(glm::floor(grid), counts - 2.0f);
        const Vec3 fraction = grid - base;
        Vec3 average(0.0f);
        f32 weightSum = 0.0f;
        for (u32 corner = 0; corner < 8; ++corner)
        {
            const Vec3 offset(static_cast<f32>(corner & 1u), static_cast<f32>((corner >> 1u) & 1u),
                              static_cast<f32>((corner >> 2u) & 1u));
            const Vec3 index = base + offset;
            const u32 probe =
                static_cast<u32>(index.x) +
                volume.counts[0] * (static_cast<u32>(index.y) + volume.counts[1] * static_cast<u32>(index.z));
            const std::byte* last =
                volume.data->payload.data() + static_cast<usize>(probe) * kShProbeBytes + 6u * sizeof(u64);
            if (half(last + 6) < 0.5f)
            {
                continue;
            }
            const Vec3 trilinear = glm::mix(Vec3(1.0f) - fraction, fraction, offset);
            const f32 weight = trilinear.x * trilinear.y * trilinear.z;
            average += probeAverage(volume, probe) * weight;
            weightSum += weight;
        }
        if (weightSum <= 1e-5f)
        {
            continue;
        }
        const f32 weight =
            volume.blendDistance > 0.0f ? std::clamp(inside / volume.blendDistance, 0.0f, 1.0f) : 1.0f;
        const f32 share = weight * (1.0f - coverage);
        sum += average / weightSum * (volume.intensity * share);
        coverage += share;
    }
    sum += sky * (1.0f - coverage);
    return std::max(glm::dot(sum, Vec3(0.2126f, 0.7152f, 0.0722f)), 0.0f);
}

} // namespace illusion
