#include "ReflectionProbes.hpp"

#include <illusion/core/Hash.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace illusion
{
namespace
{

constexpr u32 kNoSlot = ~0u;

// What a capture depends on: where it is drawn from and what it draws (the box only weights its use).
u64 captureHash(Vec3 position, f32 nearPlane, u32 layers) noexcept
{
    std::array<std::byte, sizeof(f32) * 4 + sizeof(u32)> bytes{};
    std::memcpy(bytes.data(), &position.x, sizeof(f32));
    std::memcpy(bytes.data() + 4, &position.y, sizeof(f32));
    std::memcpy(bytes.data() + 8, &position.z, sizeof(f32));
    std::memcpy(bytes.data() + 12, &nearPlane, sizeof(f32));
    std::memcpy(bytes.data() + 16, &layers, sizeof(u32));
    return fnv1a64(std::span<const std::byte>(bytes));
}

bool finite(Vec3 v) noexcept
{
    return std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z);
}

} // namespace

void ReflectionProbeScheduler::configure(u32 slots, u32 capturesPerFrame)
{
    m_slots.assign(std::clamp(slots, 1u, 128u), Slot{});
    m_capturesPerFrame = std::clamp(capturesPerFrame, 1u, 16u);
    m_captures.clear();
    m_captures.reserve(m_capturesPerFrame);
    m_captureCandidates.clear();
    m_captureCandidates.reserve(m_capturesPerFrame);
    m_uploads.clear();
    m_uploads.reserve(kUploadsPerFrame);
    m_uploadCandidates.clear();
    m_uploadCandidates.reserve(kUploadsPerFrame);
    m_candidates.clear();
    m_order.clear();
    m_used = false;
    m_refreshNew = false;
}

void ReflectionProbeScheduler::beginFrame()
{
    ++m_frame;
    m_candidates.clear();
    m_captures.clear();
    m_captureCandidates.clear();
    m_uploads.clear();
    m_uploadCandidates.clear();
    m_pending = 0;
    m_dropped = 0;
}

u32 ReflectionProbeScheduler::findSlot(Entity entity) noexcept
{
    u32 oldest = kNoSlot;
    for (u32 i = 0; i < m_slots.size(); ++i)
    {
        const Slot& slot = m_slots[i];
        if (slot.entity == entity)
        {
            return i;
        }
        // Free slots first, then the one unseen for longest; slots seen this frame are taken.
        if (slot.lastSeen < m_frame &&
            (oldest == kNoSlot || (slot.entity.isNull() && !m_slots[oldest].entity.isNull()) ||
             (slot.entity.isNull() == m_slots[oldest].entity.isNull() &&
              slot.lastSeen < m_slots[oldest].lastSeen)))
        {
            oldest = i;
        }
    }
    if (oldest != kNoSlot)
    {
        m_slots[oldest] = Slot{};
        m_slots[oldest].entity = entity;
        m_slots[oldest].refresh = m_refreshNew;
        m_used = true;
    }
    return oldest;
}

void ReflectionProbeScheduler::add(Entity entity, const Transform& transform, const ReflectionProbe& probe,
                                   const std::shared_ptr<const ProbeData>& data)
{
    const Vec3 halfSize = glm::abs(probe.size * transform.scale) * 0.5f;
    if (!finite(transform.position) || !finite(halfSize) || !std::isfinite(probe.blendDistance) ||
        !std::isfinite(probe.intensity) || !std::isfinite(probe.nearPlane) ||
        !std::isfinite(transform.rotation.w) ||
        !finite(Vec3(transform.rotation.x, transform.rotation.y, transform.rotation.z)))
    {
        return;
    }
    const u32 slotIndex = findSlot(entity);
    if (slotIndex == kNoSlot)
    {
        ++m_dropped;
        return;
    }
    Slot& slot = m_slots[slotIndex];
    const f32 nearPlane = std::max(probe.nearPlane, 0.001f);
    const u64 hash = captureHash(transform.position, nearPlane, probe.captureLayers);
    if (slot.hash != hash)
    {
        slot.hash = hash;
        slot.dirty = true;
    }
    if (!data && slot.data)
    {
        // Its data is gone: the slot holds the upload, not a capture of where the probe is now.
        slot.data.reset();
        slot.dirty = true;
    }
    slot.lastSeen = m_frame;
    const f32 length = glm::length(transform.rotation);
    m_candidates.push_back(Candidate{
        .entity = entity,
        .slot = slotIndex,
        .position = transform.position,
        .rotation = length > 1e-6f ? transform.rotation / length : Quat(1.0f, 0.0f, 0.0f, 0.0f),
        .halfSize = halfSize,
        .blendDistance = std::max(probe.blendDistance, 0.0f),
        .intensity = std::max(probe.intensity, 0.0f),
        .priority = probe.priority,
        .nearPlane = nearPlane,
        .layers = probe.captureLayers,
        .boxProjection = probe.boxProjection,
        .realtime = probe.mode == ReflectionProbeMode::Realtime,
        .data = data,
    });
}

ReflectionProbeScheduler::Need ReflectionProbeScheduler::need(const Candidate& candidate) const noexcept
{
    const Slot& slot = m_slots[candidate.slot];
    if (candidate.data && !slot.refresh)
    {
        if (!slot.valid || slot.data != candidate.data)
        {
            return Need::Upload;
        }
        return candidate.realtime ? Need::Realtime : Need::None;
    }
    if (!slot.valid)
    {
        return Need::FirstCapture;
    }
    if (slot.dirty || slot.refresh)
    {
        return Need::Capture;
    }
    return candidate.realtime ? Need::Realtime : Need::None;
}

void ReflectionProbeScheduler::schedule(Vec3 camera)
{
    const auto nearer = [&](u32 a, u32 b) {
        const Candidate& left = m_candidates[a];
        const Candidate& right = m_candidates[b];
        const Vec3 toLeft = left.position - camera;
        const Vec3 toRight = right.position - camera;
        const f32 leftDistance = glm::dot(toLeft, toLeft);
        const f32 rightDistance = glm::dot(toRight, toRight);
        if (leftDistance != rightDistance)
        {
            return leftDistance < rightDistance;
        }
        return left.entity.index < right.entity.index;
    };

    m_order.clear();
    for (u32 i = 0; i < m_candidates.size(); ++i)
    {
        if (need(m_candidates[i]) == Need::Upload)
        {
            m_order.push_back(i);
        }
    }
    std::sort(m_order.begin(), m_order.end(), nearer);
    for (usize i = 0; i < m_order.size(); ++i)
    {
        const Candidate& candidate = m_candidates[m_order[i]];
        if (i < kUploadsPerFrame)
        {
            m_uploads.push_back(ReflectionProbeUpload{
                .entity = candidate.entity, .slot = candidate.slot, .data = candidate.data.get()});
            m_uploadCandidates.push_back(m_order[i]);
        }
        else
        {
            ++m_pending;
        }
    }

    m_order.clear();
    for (u32 i = 0; i < m_candidates.size(); ++i)
    {
        if (need(m_candidates[i]) < Need::None)
        {
            m_order.push_back(i);
        }
    }
    std::sort(m_order.begin(), m_order.end(), [&](u32 a, u32 b) {
        const Candidate& left = m_candidates[a];
        const Candidate& right = m_candidates[b];
        const Need leftNeed = need(left);
        const Need rightNeed = need(right);
        if (leftNeed != rightNeed)
        {
            return leftNeed < rightNeed;
        }
        if (leftNeed == Need::Realtime &&
            m_slots[left.slot].capturedFrame != m_slots[right.slot].capturedFrame)
        {
            return m_slots[left.slot].capturedFrame < m_slots[right.slot].capturedFrame;
        }
        return nearer(a, b);
    });
    for (usize i = 0; i < m_order.size(); ++i)
    {
        const Candidate& candidate = m_candidates[m_order[i]];
        if (i < m_capturesPerFrame)
        {
            m_captures.push_back(ReflectionProbeCapture{.entity = candidate.entity,
                                                        .slot = candidate.slot,
                                                        .position = candidate.position,
                                                        .nearPlane = candidate.nearPlane,
                                                        .layers = candidate.layers});
            m_captureCandidates.push_back(m_order[i]);
        }
        else if (need(candidate) < Need::Realtime)
        {
            ++m_pending;
        }
    }
    m_refreshNew = false;
}

void ReflectionProbeScheduler::markCaptured(usize index)
{
    Slot& slot = m_slots[m_captures[index].slot];
    slot.valid = true;
    slot.dirty = false;
    slot.refresh = false;
    slot.capturedFrame = m_frame;
    // A refreshed capture stands in for the probe's data until the data changes.
    slot.data = m_candidates[m_captureCandidates[index]].data;
}

void ReflectionProbeScheduler::markUploaded(usize index)
{
    Slot& slot = m_slots[m_uploads[index].slot];
    slot.valid = true;
    slot.dirty = false;
    slot.data = m_candidates[m_uploadCandidates[index]].data;
    slot.capturedFrame = m_frame;
}

u32 ReflectionProbeScheduler::writeRecords(const Frustum& frustum, std::span<GpuReflectionProbe> out,
                                           std::vector<u32>& order) const
{
    order.clear();
    for (u32 i = 0; i < m_candidates.size(); ++i)
    {
        const Candidate& candidate = m_candidates[i];
        if (m_slots[candidate.slot].valid &&
            frustum.intersects(Sphere{candidate.position, glm::length(candidate.halfSize)}))
        {
            order.push_back(i);
        }
    }
    std::sort(order.begin(), order.end(), [&](u32 a, u32 b) {
        const Candidate& left = m_candidates[a];
        const Candidate& right = m_candidates[b];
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
    const auto count = static_cast<u32>(std::min(order.size(), out.size()));
    for (u32 i = 0; i < count; ++i)
    {
        const Candidate& candidate = m_candidates[order[i]];
        const Mat3 toBox = glm::transpose(glm::mat3_cast(candidate.rotation));
        GpuReflectionProbe& record = out[i];
        record.worldToBox = Mat4(toBox);
        record.worldToBox[3] = Vec4(-(toBox * candidate.position), 1.0f);
        record.halfSize = Vec4(candidate.halfSize, candidate.blendDistance);
        record.params = Vec4(static_cast<f32>(candidate.slot), candidate.intensity,
                             candidate.boxProjection ? 1.0f : 0.0f, 0.0f);
    }
    return count;
}

u32 ReflectionProbeScheduler::buildRecords(const Frustum& frustum, std::span<GpuReflectionProbe> out)
{
    const u32 count = writeRecords(frustum, out, m_order);
    m_dropped += static_cast<u32>(m_order.size()) - count;
    return count;
}

void ReflectionProbeScheduler::refreshAll() noexcept
{
    for (Slot& slot : m_slots)
    {
        slot.refresh = true;
    }
    m_refreshNew = true;
}

void ReflectionProbeScheduler::refresh(Entity entity) noexcept
{
    for (Slot& slot : m_slots)
    {
        if (slot.entity == entity)
        {
            slot.refresh = true;
        }
    }
}

std::optional<ReflectionProbeState> ReflectionProbeScheduler::state(Entity entity) const noexcept
{
    for (const Candidate& candidate : m_candidates)
    {
        if (candidate.entity == entity && m_slots[candidate.slot].valid)
        {
            return ReflectionProbeState{.slot = candidate.slot,
                                        .position = candidate.position,
                                        .rotation = candidate.rotation,
                                        .size = candidate.halfSize * 2.0f,
                                        .nearPlane = candidate.nearPlane,
                                        .layers = candidate.layers};
        }
    }
    return std::nullopt;
}

} // namespace illusion
