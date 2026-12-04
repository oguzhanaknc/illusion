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
    m_candidates.clear();
    m_order.clear();
    m_used = false;
}

void ReflectionProbeScheduler::beginFrame()
{
    ++m_frame;
    m_candidates.clear();
    m_captures.clear();
    m_captureCandidates.clear();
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
        m_used = true;
    }
    return oldest;
}

void ReflectionProbeScheduler::add(Entity entity, const Transform& transform, const ReflectionProbe& probe)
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
    });
}

void ReflectionProbeScheduler::schedule(Vec3 camera)
{
    // 0: never captured, 1: changed or asked for, 2: Realtime, 3: up to date.
    const auto urgency = [&](const Candidate& candidate) -> u32 {
        const Slot& slot = m_slots[candidate.slot];
        return !slot.valid ? 0u : slot.dirty ? 1u : candidate.realtime ? 2u : 3u;
    };
    m_order.clear();
    for (u32 i = 0; i < m_candidates.size(); ++i)
    {
        if (urgency(m_candidates[i]) < 3u)
        {
            m_order.push_back(i);
        }
    }
    std::sort(m_order.begin(), m_order.end(), [&](u32 a, u32 b) {
        const Candidate& left = m_candidates[a];
        const Candidate& right = m_candidates[b];
        const u32 leftUrgency = urgency(left);
        const u32 rightUrgency = urgency(right);
        if (leftUrgency != rightUrgency)
        {
            return leftUrgency < rightUrgency;
        }
        if (leftUrgency == 2u && m_slots[left.slot].capturedFrame != m_slots[right.slot].capturedFrame)
        {
            return m_slots[left.slot].capturedFrame < m_slots[right.slot].capturedFrame;
        }
        const Vec3 toLeft = left.position - camera;
        const Vec3 toRight = right.position - camera;
        const f32 leftDistance = glm::dot(toLeft, toLeft);
        const f32 rightDistance = glm::dot(toRight, toRight);
        if (leftDistance != rightDistance)
        {
            return leftDistance < rightDistance;
        }
        return left.entity.index < right.entity.index;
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
        else if (urgency(candidate) < 2u)
        {
            ++m_pending;
        }
    }
}

void ReflectionProbeScheduler::markCaptured(usize index)
{
    Slot& slot = m_slots[m_captures[index].slot];
    slot.valid = true;
    slot.dirty = false;
    slot.capturedFrame = m_frame;
}

u32 ReflectionProbeScheduler::buildRecords(const Frustum& frustum, std::span<GpuReflectionProbe> out)
{
    m_order.clear();
    for (u32 i = 0; i < m_candidates.size(); ++i)
    {
        const Candidate& candidate = m_candidates[i];
        if (m_slots[candidate.slot].valid &&
            frustum.intersects(Sphere{candidate.position, glm::length(candidate.halfSize)}))
        {
            m_order.push_back(i);
        }
    }
    std::sort(m_order.begin(), m_order.end(), [&](u32 a, u32 b) {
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
    const auto count = static_cast<u32>(std::min(m_order.size(), out.size()));
    m_dropped += static_cast<u32>(m_order.size()) - count;
    for (u32 i = 0; i < count; ++i)
    {
        const Candidate& candidate = m_candidates[m_order[i]];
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

void ReflectionProbeScheduler::refreshAll() noexcept
{
    for (Slot& slot : m_slots)
    {
        slot.dirty = true;
    }
}

void ReflectionProbeScheduler::refresh(Entity entity) noexcept
{
    for (Slot& slot : m_slots)
    {
        if (slot.entity == entity)
        {
            slot.dirty = true;
        }
    }
}

} // namespace illusion
