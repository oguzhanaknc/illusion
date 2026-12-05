#pragma once

// Reflection probes of the SceneRenderer (docs/adr/0073-reflection-and-irradiance-probes.md), the CPU side:
// slots of the cube map array kept per Entity, which probes to capture or upload baked data for this frame
// and the view's probe records. Layouts must match ReflectionProbeData in Common.slang.

#include <illusion/assets/ProbeData.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Entity.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/render/ProbeComponents.hpp>

#include <memory>
#include <optional>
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

// Baked data to upload into a slot instead of a capture.
struct ReflectionProbeUpload
{
    Entity entity;
    u32 slot = 0;
    const ProbeData* data = nullptr; // valid until the next beginFrame()
};

// The box and capture fields of a probe at its last add(), for a bake's read-back.
struct ReflectionProbeState
{
    u32 slot = 0;
    Vec3 position{0.0f};
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
    Vec3 size{0.0f};
    f32 nearPlane = 0.05f;
    u32 layers = ~0u;
};

class ReflectionProbeScheduler
{
public:
    // Baked data uploaded per frame at most; more wait for the next frames.
    static constexpr u32 kUploadsPerFrame = 8;

    // Sets the slot count (1 to 128) and the captures per frame (1 to 16); forgets every slot.
    void configure(u32 slots, u32 capturesPerFrame);

    // Starts a frame: forgets the probes added for the last one.
    void beginFrame();
    // Adds an active probe of this frame at the world Transform @p transform, with its baked @p data (null:
    // none). Ignores probes beyond the slots (counted in dropped()) and probes with non-finite values.
    void add(Entity entity, const Transform& transform, const ReflectionProbe& probe,
             const std::shared_ptr<const ProbeData>& data = nullptr);
    // Chooses the uploads and captures of this frame (uploads(), captures()). A probe with data its slot does
    // not hold yet is uploaded unless a refresh asked for a capture; a probe with data is captured only when
    // refreshed or, in Realtime mode, in turn. Captures take probes never captured, then those that changed
    // or were asked for, then Realtime ones by the age of their capture; uploads and captures go nearest to
    // @p camera first, ties by Entity index.
    void schedule(Vec3 camera);
    // The probes chosen by schedule() for a capture.
    [[nodiscard]] std::span<const ReflectionProbeCapture> captures() const noexcept { return m_captures; }
    // The probes chosen by schedule() for an upload of their data.
    [[nodiscard]] std::span<const ReflectionProbeUpload> uploads() const noexcept { return m_uploads; }
    // Records that the capture @p index of captures() was drawn into its slot.
    void markCaptured(usize index);
    // Records that the data of upload @p index of uploads() is in its slot.
    void markUploaded(usize index);
    // Writes the records of the probes with a capture whose box may reach into @p frustum, in blending order
    // (priority, then the smallest box, then Entity index), at most @p out.size(); returns how many.
    [[nodiscard]] u32 buildRecords(const Frustum& frustum, std::span<GpuReflectionProbe> out);
    // buildRecords() without counting the probes beyond @p out in dropped(), with @p order as scratch: the
    // records of a capture renderer that samples these probes.
    [[nodiscard]] u32 writeRecords(const Frustum& frustum, std::span<GpuReflectionProbe> out,
                                   std::vector<u32>& order) const;

    // Asks for every slot to be captured again, also those first given out in the next frame.
    void refreshAll() noexcept;
    // Asks for the probe of @p entity to be captured again (nothing if it has no slot).
    void refresh(Entity entity) noexcept;

    // The probe of @p entity added in the last frame whose slot holds a capture or an upload, if any.
    [[nodiscard]] std::optional<ReflectionProbeState> state(Entity entity) const noexcept;

    // Probes of this frame that wait for a capture or an upload after the chosen ones (never captured,
    // changed, asked for, or with data not uploaded yet).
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
        std::shared_ptr<const ProbeData> data; // the baked data last uploaded (kept alive, so never reused)
        bool valid = false;                    // holds a capture or an upload of this entity
        bool dirty = true;                     // wants a capture: new, or its capture point changed
        bool refresh = false;                  // a capture was asked for (also with data)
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
        std::shared_ptr<const ProbeData> data;
    };
    // What a candidate needs this frame, most urgent first.
    enum class Need : u8
    {
        FirstCapture,
        Capture,
        Realtime,
        None,
        Upload,
    };

    [[nodiscard]] u32 findSlot(Entity entity) noexcept;
    [[nodiscard]] Need need(const Candidate& candidate) const noexcept;

    std::vector<Slot> m_slots;
    std::vector<Candidate> m_candidates;
    std::vector<u32> m_order;
    std::vector<ReflectionProbeCapture> m_captures;
    std::vector<u32> m_captureCandidates; // candidate index of each capture
    std::vector<ReflectionProbeUpload> m_uploads;
    std::vector<u32> m_uploadCandidates; // candidate index of each upload
    u32 m_capturesPerFrame = 1;
    u64 m_frame = 0;
    u32 m_pending = 0;
    u32 m_dropped = 0;
    bool m_used = false;
    bool m_refreshNew = false; // slots given out before the next schedule() start refreshed
};

} // namespace illusion
