#pragma once

// Internal: the GPU passes of bakeIrradianceVolumes() (docs/adr/0073-reflection-and-irradiance-probes.md).
// The six views of a probe are copied into a capture (colour with a back-face flag, and distances), which is
// then projected into the probe's SH and resampled into its octahedral distance map; both land in output
// buffers in the layout of a `.probes` payload (as floats), read back once per volume.

#include <illusion/core/Base.hpp>

#include <nvrhi/nvrhi.h>

#include <optional>
#include <vector>

namespace illusion
{

class IrradianceBaker
{
public:
    // Face size in texels of a probe's capture.
    static constexpr u32 kCaptureSize = 32;

    // Creates the pipelines. Returns false on failure.
    bool initialize(nvrhi::IDevice* device);
    // Makes the capture and output buffers for a volume of @p probes probes. Returns false on failure.
    bool prepare(u32 probes);

    // Records the copy of a view (@p color: the HDR colour, @p depth: its reversed-Z depth, both kCaptureSize
    // square) into face @p face of the capture; distances are clamped to @p maxDistance.
    void captureFace(nvrhi::ICommandList* commands, nvrhi::ITexture* color, nvrhi::ITexture* depth, u32 face,
                     f32 nearPlane, f32 maxDistance);
    // Records the SH projection and the distance map of the capture into the outputs of probe @p probe.
    void finishProbe(nvrhi::ICommandList* commands, u32 probe);

    // Reads the outputs of the prepared volume back from the GPU (submits its own copy and waits for the
    // device to be idle) and packs them as an irradiance payload of ProbeData (RGBA16F SH texels, then RG16F
    // distance maps).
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

    [[nodiscard]] nvrhi::BindingSetHandle captureSet(nvrhi::ITexture* color, nvrhi::ITexture* depth);

    nvrhi::IDevice* m_device = nullptr;
    nvrhi::BindingLayoutHandle m_captureLayout;
    nvrhi::BindingLayoutHandle m_resolveLayout;
    nvrhi::ComputePipelineHandle m_capture;
    nvrhi::ComputePipelineHandle m_project;
    nvrhi::ComputePipelineHandle m_distance;
    nvrhi::TextureHandle m_captureColor;
    nvrhi::TextureHandle m_captureDistance;
    nvrhi::BufferHandle m_sh;
    nvrhi::BufferHandle m_distances;
    nvrhi::BindingSetHandle m_projectSet;
    nvrhi::BindingSetHandle m_distanceSet;
    nvrhi::BindingSetHandle m_captureSet;
    nvrhi::ITexture* m_captureSetColor = nullptr;
    nvrhi::ITexture* m_captureSetDepth = nullptr;
    u32 m_probes = 0;
};

} // namespace illusion
