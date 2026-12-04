#pragma once

// Reflection probes of the SceneRenderer (docs/adr/0073-reflection-and-irradiance-probes.md), the CPU side:
// slots of the cube map array kept per Entity, which probes to capture this frame and the view's probe
// records. Layouts must match ReflectionProbeData in Common.slang.

#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Entity.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/render/ProbeComponents.hpp>

#include <span>
#include <vector>

namespace illusion
{

// A probe of the view (ReflectionProbeData in Common.slang).
struct GpuReflectionProbe
{
    Mat4 worldToBox{1.0f}; // rigid: world -> box space (metres), the capture point at the origin
    Vec4 halfSize{0.0f};   // xyz: half the box size, w: blend distance
    Vec4 params{0.0f};     // x: slot, y: intensity, z: 1 with box projection
};
static_assert(sizeof(GpuReflectionProbe) == 96);

// What a capture of a probe needs.
struct ReflectionProbeCapture
{
    Entity entity;
    u32 slot = 0;
    Vec3 position{0.0f};
    f32 nearPlane = 0.05f;
    u32 layers = ~0u;
};

class ReflectionProbeScheduler
{
public:
    // Sets the slot count (1 to 128) and the captures per frame (1 to 16); forgets every slot.
    void configure(u32 slots, u32 capturesPerFrame);

    // Starts a frame: forgets the probes added for the last one.
    void beginFrame();
    // Adds an active probe of this frame at the world Transform @p transform. Ignores probes beyond the slots
    // (counted in dropped()) and probes with non-finite values.
    void add(Entity entity, const Transform& transform, const ReflectionProbe& probe);
    // Chooses the captures of this frame (captures()): probes never captured, then those that changed or were
    // asked for, then Realtime ones by the age of their capture; nearest to @p camera first, ties by Entity
    // index.
    void schedule(Vec3 camera);
    // The probes chosen by schedule().
    [[nodiscard]] std::span<const ReflectionProbeCapture> captures() const noexcept { return m_captures; }
    // Records that the capture @p index of captures() was drawn into its slot.
    void markCaptured(usize index);
    // Writes the records of the probes with a capture whose box may reach into @p frustum, in blending order
    // (priority, then the smallest box, then Entity index), at most @p out.size(); returns how many.
    [[nodiscard]] u32 buildRecords(const Frustum& frustum, std::span<GpuReflectionProbe> out);

    // Asks for every slot to be captured again.
    void refreshAll() noexcept;
    // Asks for the probe of @p entity to be captured again (nothing if it has no slot).
    void refresh(Entity entity) noexcept;

    // Probes of this frame that wait for a capture after the chosen ones (never captured, changed or asked
    // for).
    [[nodiscard]] u32 pending() const noexcept { return m_pending; }
    // Probes of this frame without a slot, and beyond the record limit of the last buildRecords().
    [[nodiscard]] u32 dropped() const noexcept { return m_dropped; }
    // Whether a slot has ever been given out (the GPU array is needed).
    [[nodiscard]] bool used() const noexcept { return m_used; }
    [[nodiscard]] u32 slotCount() const noexcept { return static_cast<u32>(m_slots.size()); }

private:
    struct Slot
    {
        Entity entity;
        u64 hash = 0;
        u64 lastSeen = 0;
        u64 capturedFrame = 0;
        bool valid = false; // holds a capture of this entity
        bool dirty = true;  // wants a capture
    };
    struct Candidate
    {
        Entity entity;
        u32 slot = 0;
        Vec3 position{0.0f};
        Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
        Vec3 halfSize{0.0f};
        f32 blendDistance = 0.0f;
        f32 intensity = 1.0f;
        i32 priority = 0;
        f32 nearPlane = 0.05f;
        u32 layers = ~0u;
        bool boxProjection = true;
        bool realtime = false;
    };

    [[nodiscard]] u32 findSlot(Entity entity) noexcept;

    std::vector<Slot> m_slots;
    std::vector<Candidate> m_candidates;
    std::vector<u32> m_order;
    std::vector<ReflectionProbeCapture> m_captures;
    std::vector<u32> m_captureCandidates; // candidate index of each capture
    u32 m_capturesPerFrame = 1;
    u64 m_frame = 0;
    u32 m_pending = 0;
    u32 m_dropped = 0;
    bool m_used = false;
};

} // namespace illusion
