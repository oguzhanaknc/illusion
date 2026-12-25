#pragma once

// Internal: the GPU passes of bakeIrradianceVolumes() (docs/adr/0073-reflection-and-irradiance-probes.md).
// The six views of a probe are copied into a capture (colour with a back-face flag, and distances), which is
// then projected into the probe's SH and resampled into its octahedral distance map; both land in output
// buffers in the layout of a `.probes` payload (as floats), read back once per volume. For live volumes
// (docs/adr/0077-live-irradiance-volumes.md) the colours, emission and normals the views see are
// captured too and resampled into the probe's surface map.

#include <illusion/core/Base.hpp>

#include <nvrhi/nvrhi.h>

#include <array>
#include <optional>
#include <vector>

namespace illusion
{

class IrradianceBaker
{
public:
    // Face size in texels of a probe's capture.
    static constexpr u32 kCaptureSize = 32;

    // Metres beyond which a surface map holds sky.
    static constexpr f32 kSurfaceReach = 1000.0f;

    // What a captured view shows: the lit scene, or the RenderDebugView of the same name.
    enum class Layer : u32
    {
        Lit,
        Unlit,
        Emission,
        Normals,
    };

    // Creates the pipelines. Returns false on failure.
    bool initialize(nvrhi::IDevice* device);
    // Makes the capture and output buffers for a volume of @p probes probes, with surface maps if @p
    // surfaces. Returns false on failure.
    bool prepare(u32 probes, bool surfaces);

    // Records the copy of a view (@p color: the HDR colour, @p depth: its reversed-Z depth, both kCaptureSize
    // square) into face @p face of layer @p layer of the capture; the distances of the lit layer are clamped
    // to
    // @p maxDistance, those of the others to kSurfaceReach.
    void captureFace(nvrhi::ICommandList* commands, nvrhi::ITexture* color, nvrhi::ITexture* depth,
                     Layer layer, u32 face, f32 nearPlane, f32 maxDistance);
    // Records the SH projection, the distance map and, after prepare() with surfaces, the surface map of the
    // capture into the outputs of probe @p probe.
    void finishProbe(nvrhi::ICommandList* commands, u32 probe);

    // Reads the outputs of the prepared volume back from the GPU (submits its own copy and waits for the
    // device to be idle) and packs them as an irradiance payload of ProbeData (RGBA16F SH texels, then RG16F
    // distance maps, then the surface maps).
    [[nodiscard]] std::optional<std::vector<std::byte>> readPayload();

private:
    struct Push
    {
        u32 size;
        u32 face;
        u32 probe;
        f32 nearPlane;
        f32 maxDistance;
        f32 padding[3];
    };

    static constexpr usize kLayers = 4;

    [[nodiscard]] nvrhi::BindingSetHandle captureSet(nvrhi::ITexture* color, nvrhi::ITexture* depth,
                                                     Layer layer);

    nvrhi::IDevice* m_device = nullptr;
    nvrhi::BindingLayoutHandle m_captureLayout;
    nvrhi::BindingLayoutHandle m_resolveLayout;
    nvrhi::BindingLayoutHandle m_surfaceLayout;
    nvrhi::ComputePipelineHandle m_capture;
    nvrhi::ComputePipelineHandle m_project;
    nvrhi::ComputePipelineHandle m_distance;
    nvrhi::ComputePipelineHandle m_surface;
    std::array<nvrhi::TextureHandle, kLayers> m_captureColors;
    nvrhi::TextureHandle m_captureDistance;
    nvrhi::TextureHandle m_surfaceDistance;
    nvrhi::BufferHandle m_sh;
    nvrhi::BufferHandle m_distances;
    nvrhi::BufferHandle m_surfaces; // null without surface maps
    nvrhi::BindingSetHandle m_projectSet;
    nvrhi::BindingSetHandle m_distanceSet;
    nvrhi::BindingSetHandle m_surfaceSet;
    std::array<nvrhi::BindingSetHandle, kLayers> m_captureSets;
    nvrhi::ITexture* m_captureSetColor = nullptr;
    nvrhi::ITexture* m_captureSetDepth = nullptr;
    u32 m_probes = 0;
};

} // namespace illusion
