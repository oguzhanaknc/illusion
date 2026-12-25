#pragma once

// Irradiance volumes of the SceneRenderer (docs/adr/0073-reflection-and-irradiance-probes.md), the CPU side:
// which volumes are resident, where their probes live in the two atlases and the atlases' texels, the view's
// volume records and the volumes' average irradiance at a point, which normalises the reflection probes.
// Layouts must match IrradianceVolumeData in Common.slang and the atlas constants of IrradianceVolumes.slang.

#include <illusion/assets/ProbeData.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Entity.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/render/ProbeComponents.hpp>

#include <array>
#include <memory>
#include <span>
#include <vector>

namespace illusion
{

// A volume of the view (IrradianceVolumeData in Common.slang).
struct GpuIrradianceVolume
{
    Mat4 worldToBox{1.0f}; // rigid: world -> box space (metres), the box centre at the origin
    Vec4 halfSize{0.0f};   // xyz: half the box size, w: blend distance
    Vec4 counts{0.0f};     // xyz: probes per axis, w: first probe in the atlases
    Vec4 params{0.0f};     // x: intensity, y: normal bias, z: view bias
};
static_assert(sizeof(GpuIrradianceVolume) == 112);

// A resident volume that is lit while the scene runs (docs/adr/0077-live-irradiance-volumes.md).
struct LiveIrradianceVolume
{
    Entity entity;
    u32 record = 0;                       // its index in the records of buildAllRecords()
    u32 firstProbe = 0;                   // in the atlases
    u32 probes = 0;                       // of the volume
    Sphere bounds;                        // around its box
    const ProbeData* data = nullptr;      // with surface maps
    const ProbeData* alternate = nullptr; // the second state with surface maps, or null
};

class IrradianceVolumeSet
{
public:
    // Probes per row and rows per slice of the SH atlas (a 3D texture of kIrradianceShTexels texels a probe).
    static constexpr u32 kShProbesX = 64;
    static constexpr u32 kShProbesY = 64;
    // Distance maps per row of the distance atlas (a 2D texture).
    static constexpr u32 kDistanceTiles = 128;
    // Resident volumes at most (IrradianceVolumeSettings::volumes).
    static constexpr u32 kMaxVolumes = 8;

    // Sets the resident volumes at most (1 to kMaxVolumes) and forgets the atlases.
    void configure(u32 volumes);

    // Starts a frame: forgets the volumes added for the last one.
    void beginFrame();
    // Adds an active volume of this frame at the world Transform @p transform with its baked @p data. Ignores
    // volumes without data, with data that is not an irradiance volume of the same probe counts, and with
    // non-finite values; the same goes for @p alternate, the second state of a live volume.
    void add(Entity entity, const Transform& transform, const IrradianceVolume& volume,
             const std::shared_ptr<const ProbeData>& data,
             const std::shared_ptr<const ProbeData>& alternate = nullptr);
    // Chooses the resident volumes (by priority, then the smallest box, then Entity index, at most the
    // configured count; the rest are dropped()) and packs them into the atlases again when they or their data
    // changed. Returns true when the atlas texels changed.
    bool update();

    // Size in texels of the SH atlas (at least 1 x 1 x 1) and of the distance atlas.
    [[nodiscard]] UVec3 shAtlasSize() const noexcept { return m_shSize; }
    [[nodiscard]] UVec2 distanceAtlasSize() const noexcept { return m_distanceSize; }
    // The atlas texels after update(): RGBA16F rows of the SH atlas, slice after slice, and RG16F rows of the
    // distance atlas.
    [[nodiscard]] std::span<const u64> shTexels() const noexcept { return m_shTexels; }
    [[nodiscard]] std::span<const u32> distanceTexels() const noexcept { return m_distanceTexels; }

    // Writes the records of the resident volumes whose box may reach into @p frustum, in blending order, at
    // most @p out.size(); returns how many.
    [[nodiscard]] u32 buildRecords(const Frustum& frustum, std::span<GpuIrradianceVolume> out) const;
    // Writes the records of all resident volumes, in blending order; returns how many.
    [[nodiscard]] u32 buildAllRecords(std::span<GpuIrradianceVolume, kMaxVolumes> out) const;
    // Writes the resident volumes that are live and whose data holds surface maps; returns how many.
    [[nodiscard]] u32 liveVolumes(std::span<LiveIrradianceVolume, kMaxVolumes> out) const;
    // Average irradiance of the baked data (luminance of the SH's first coefficient) at @p point of the
    // resident volumes blended as the forward passes blend them, plus the sky's first coefficient @p sky for
    // the weight they leave; live probes are interpolated without visibility.
    [[nodiscard]] f32 averageIrradiance(Vec3 point, Vec3 sky) const noexcept;

    // Volumes resident after update().
    [[nodiscard]] u32 resident() const noexcept { return static_cast<u32>(m_resident.size()); }
    // Volumes of this frame with data beyond the resident count.
    [[nodiscard]] u32 dropped() const noexcept { return m_dropped; }
    // Probes in the atlases.
    [[nodiscard]] u32 probes() const noexcept { return m_probes; }

private:
    struct Volume
    {
        Entity entity;
        Vec3 position{0.0f};
        Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};
        Vec3 halfSize{0.0f};
        f32 blendDistance = 0.0f;
        f32 intensity = 1.0f;
        i32 priority = 0;
        f32 normalBias = 0.0f;
        f32 viewBias = 0.0f;
        std::array<u32, 3> counts{0, 0, 0};
        std::shared_ptr<const ProbeData> data;
        u32 firstProbe = 0;
        bool live = false;
        std::shared_ptr<const ProbeData> alternate; // of live volumes, fitting the data
    };
    struct Packed
    {
        Entity entity;
        const ProbeData* data = nullptr;
        const ProbeData* alternate = nullptr;
        bool live = false; // the atlases then hold relit light, not the data's
    };

    void pack();
    [[nodiscard]] static GpuIrradianceVolume record(const Volume& volume) noexcept;
    [[nodiscard]] Vec3 probeAverage(const Volume& volume, u32 probe) const noexcept;

    std::vector<Volume> m_candidates;
    std::vector<Volume> m_resident; // blending order
    std::vector<Packed> m_packed;   // what the atlases hold, in m_resident's order
    std::vector<u64> m_shTexels;
    std::vector<u32> m_distanceTexels;
    UVec3 m_shSize{1u};
    UVec2 m_distanceSize{1u};
    u32 m_maxVolumes = kMaxVolumes;
    u32 m_probes = 0;
    u32 m_dropped = 0;
};

} // namespace illusion
