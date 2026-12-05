#pragma once

// Internal: GPU compute passes that turn an equirectangular image into the cube maps used for
// image-based lighting, and bake the split-sum BRDF table. Used by RenderResources.

#include "RenderResourcesImpl.hpp"

#include <nvrhi/nvrhi.h>

#include <span>
#include <vector>

namespace illusion
{

class EnvironmentBaker
{
public:
    // Mips of a prefiltered specular cube map at most (roughness mip / (mips - 1)).
    static constexpr u32 kMaxSpecularMips = 6;

    // Creates shaders, the shared binding layout and pipelines. Returns false on failure.
    bool initialize(nvrhi::IDevice* device);

    // Records the BRDF table bake (RGBA16F, x = scale, y = bias) into `commands`.
    [[nodiscard]] nvrhi::TextureHandle bakeBrdfLut(nvrhi::ICommandList* commands, u32 size);

    // Records the cube map bakes from `equirect` (a 2D texture) into `commands`.
    [[nodiscard]] RenderResources::GpuEnvironment bake(nvrhi::ICommandList* commands,
                                                       nvrhi::ITexture* equirect, const EnvironmentDesc& desc,
                                                       const char* debugName);

    // An environment whose cube maps redrawAtmosphere() redraws in place; its sky constants and binding sets
    // are made here, once.
    [[nodiscard]] RenderResources::GpuEnvironment createAtmosphere(u32 cubeSize, u32 specularSize,
                                                                   const char* debugName);

    // Records the redraw of an environment made by createAtmosphere() from `atmosphere`: the sky into the
    // background's mip 0, its mip chain, and the prefiltered reflections with `sampleCount` samples. Does not
    // allocate.
    void redrawAtmosphere(nvrhi::ICommandList* commands, const RenderResources::GpuEnvironment& environment,
                          const GpuAtmosphere& atmosphere, u32 sampleCount);

    // Reflection probe captures (docs/adr/0073-reflection-and-irradiance-probes.md). The binding sets are
    // made once per texture; the recording functions do not allocate. Set that copies the 2D texture `source`
    // into a face of mip 0 of the cube map `cube`, mirrored horizontally.
    [[nodiscard]] nvrhi::BindingSetHandle createCaptureFaceSet(nvrhi::ITexture* source,
                                                               nvrhi::ITexture* cube) const;
    // Records that copy into face `face` (`size` texels square).
    static void captureFace(nvrhi::ICommandList* commands, nvrhi::IComputePipeline* pipeline,
                            nvrhi::IBindingSet* set, u32 size, u32 face);
    // Sets that fill mips 1 and up of `cube` from mip 0, one per mip.
    [[nodiscard]] std::vector<nvrhi::BindingSetHandle> createDownsampleSets(nvrhi::ITexture* cube) const;
    // Sets that prefilter the cube map `source` into the cube at layers [firstLayer, firstLayer + 6) of the
    // cube map array `target`, one per mip of `target`.
    [[nodiscard]] std::vector<nvrhi::BindingSetHandle>
    createPrefilterSets(nvrhi::ITexture* source, nvrhi::ITexture* target, u32 firstLayer) const;
    // Records the mips of a captured cube (from `downsampleSets`) and its prefilter into a probe slot.
    void prefilterCapture(nvrhi::ICommandList* commands,
                          std::span<const nvrhi::BindingSetHandle> downsampleSets,
                          std::span<const nvrhi::BindingSetHandle> prefilterSets, u32 sourceSize,
                          u32 targetSize, u32 sampleCount);
    // The pipeline of captureFace().
    [[nodiscard]] nvrhi::IComputePipeline* captureFacePipeline() const noexcept { return m_captureFace; }
    // Sets that copy baked probe data (`source`: a 2D array texture of six faces) into the cube at layers
    // [firstLayer, firstLayer + 6) of the cube map array `target`, one per mip of `target`.
    [[nodiscard]] std::vector<nvrhi::BindingSetHandle>
    createProbeUploadSets(nvrhi::ITexture* source, nvrhi::ITexture* target, u32 firstLayer) const;
    // Records that copy: each target mip reads the source mip of the same roughness (mip / (mips - 1)),
    // resampled when the face sizes differ.
    void uploadProbe(nvrhi::ICommandList* commands, std::span<const nvrhi::BindingSetHandle> sets,
                     u32 targetSize, u32 sourceSize, u32 sourceMips);

    // A black 1x1 environment, cleared in `commands`.
    [[nodiscard]] RenderResources::GpuEnvironment makeBlack(nvrhi::ICommandList* commands);

private:
    struct Params
    {
        u32 size;
        f32 roughness;
        f32 sourceSize;
        u32 sampleCount;
    };

    [[nodiscard]] nvrhi::TextureHandle createCube(u32 size, u32 mips, const char* debugName) const;
    void dispatch(nvrhi::ICommandList* commands, nvrhi::IComputePipeline* pipeline,
                  nvrhi::BindingSetItem source, nvrhi::BindingSetItem output, const Params& params,
                  u32 faces);
    [[nodiscard]] nvrhi::BindingSetHandle passSet(nvrhi::BindingSetItem source,
                                                  nvrhi::BindingSetItem output) const;
    static void run(nvrhi::ICommandList* commands, nvrhi::IComputePipeline* pipeline, nvrhi::IBindingSet* set,
                    const Params& params, u32 faces);

    nvrhi::IDevice* m_device = nullptr;
    nvrhi::BindingLayoutHandle m_layout;
    nvrhi::SamplerHandle m_sampler; // linear, wraps horizontally (equirect seam), clamps vertically
    nvrhi::ComputePipelineHandle m_equirectToCube;
    nvrhi::ComputePipelineHandle m_downsample;
    nvrhi::ComputePipelineHandle m_prefilter;
    nvrhi::ComputePipelineHandle m_brdfLut;
    nvrhi::ComputePipelineHandle m_captureFace;
    nvrhi::ComputePipelineHandle m_copyProbe;
    nvrhi::BindingLayoutHandle m_atmosphereLayout; // b0 sky constants, u0 output, push constants
    nvrhi::ComputePipelineHandle m_atmosphereCube;
    nvrhi::TextureHandle m_dummySource; // bound to t0 by passes without a source
};

} // namespace illusion
