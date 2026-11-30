#pragma once

// Internal: post-processing passes of the SceneRenderer (GTAO, TAA, exposure, depth of field, bloom,
// tonemapping) and their size-dependent textures and cached binding sets.

#include <illusion/render/PostProcess.hpp>
#include <illusion/render/SceneComponents.hpp>

#include <nvrhi/nvrhi.h>

#include <array>
#include <vector>

namespace illusion
{

class PostProcessor
{
public:
    // Per-frame inputs.
    struct Frame
    {
        Mat4 projection;             // jittered
        Mat4 viewProjection;         // jittered
        Mat4 previousViewProjection; // unjittered
        f32 exposure = 1.0f;
        bool historyValid = false;
        bool diagnostic = false;
        u32 frameIndex = 0;
        f32 deltaSeconds = 1.0f / 60.0f;
        const PostEffects* effects = nullptr;       // the scene's, or none: manual exposure, ACES, no grading
        const DepthOfField* depthOfField = nullptr; // the scene's, or none: nothing blurs
        ThinLens lens;
        bool cameraCut = false;             // the ScreenPoint focus snaps
        bool circleOfConfusionView = false; // the depth of field shows its circle of confusion
    };

    bool initialize(nvrhi::IDevice* device, nvrhi::Format outputFormat);

    // Recreates the size-dependent textures and binding sets for `hdr` and `depth` (both of the render
    // size). Call when they change.
    void resize(nvrhi::ITexture* hdr, nvrhi::ITexture* depth, nvrhi::ITexture* motion,
                const PostProcessSettings& settings);

    // Screen-space ambient occlusion texture (R32F, 1 = unoccluded) read by the forward pass.
    [[nodiscard]] nvrhi::ITexture* ambientOcclusion() const noexcept { return m_ambientOcclusion; }

    // Writes the per-frame constants. Call before the passes below.
    void beginFrame(nvrhi::ICommandList* commands, const Frame& frame, const PostProcessSettings& settings);

    // GTAO from the depth buffer (after the depth prepass).
    void computeAmbientOcclusion(nvrhi::ICommandList* commands);

    // TAA (when enabled) and the exposure metered from its result.
    void resolveTemporal(nvrhi::ICommandList* commands, const PostProcessSettings& settings);

    // The depth of field of the DepthOfField given to beginFrame(), when it is drawn this frame.
    void resolveDepthOfField(nvrhi::ICommandList* commands);

    // Bloom and tonemapping of the image so far into `output`.
    void resolveOutput(nvrhi::ICommandList* commands, nvrhi::IFramebuffer* output,
                       const PostProcessSettings& settings);

    // Compute dispatches of the cinematic effects recorded by this frame's resolve.
    [[nodiscard]] u32 cinematicPasses() const noexcept { return m_cinematicPasses; }

    // Forgets the ScreenPoint focus, which then snaps to the depth in the next frame.
    void invalidateHistory() noexcept { m_focusValid = false; }

private:
    struct Constants
    {
        Mat4 inverseProjection;
        Mat4 inverseViewProjection;
        Mat4 previousViewProjection;
        Vec4 size;
        Vec4 ao;
        Vec4 temporal;
        Vec4 bloom;
        Vec4 output;
        Vec4 exposure; // x: 1 for automatic, y: compensation, z: minimum, w: maximum (linear multipliers)
        Vec4 adapt;    // x: blend towards the metered exposure (1 snaps), y: grain seed
        Vec4 grading;  // x: contrast, y: saturation, z: vignette, w: grain
        Vec4 balance;  // rgb: white balance multipliers, w: chromatic aberration in pixels
        Vec4 dofLens;  // x: focal length (m), y: f-number, z: sensor height (m), w: image height in pixels
        Vec4 dofFocus; // x: manual focus distance (m), y: 1 to read the metered ScreenPoint focus
        Vec4 dofBlur;  // x: near scale, y: far scale, z: largest radius in pixels, w: gather rings
        Vec4 dofBokeh; // x: blades, y: blade rotation, z: aspect, w: 1 for the circle of confusion view
        Vec4 dofMeter; // xy: focus point (uv), z: metering window in pixels, w: blend (1 snaps)
    };
    struct Push
    {
        u32 level;
        u32 firstPass;
        u32 padding[2];
    };
    // Which image feeds bloom and tonemapping.
    enum Source : u32
    {
        kHdr = 0,
        kHistory0 = 1,
        kHistory1 = 2,
        kDepthOfField = 3, // the depth of field's output, from one of the sources before it
        kSourceCount = 4,
    };
    // What the depth of field does this frame.
    enum class DofMode : u8
    {
        Off,
        Blur,
        CircleOfConfusion, // the circle of confusion view
    };

    [[nodiscard]] nvrhi::BindingSetHandle
    computeSet(nvrhi::ITexture* t0, nvrhi::TextureSubresourceSet t0Range, nvrhi::ITexture* t1,
               nvrhi::ITexture* t2, nvrhi::ITexture* output, nvrhi::TextureSubresourceSet outputRange,
               nvrhi::ITexture* t3 = nullptr) const;
    void dispatch(nvrhi::ICommandList* commands, nvrhi::IComputePipeline* pipeline, nvrhi::IBindingSet* set,
                  const Push& push, u32 width, u32 height) const;
    [[nodiscard]] nvrhi::BindingSetHandle tonemapSet(nvrhi::ITexture* source) const;
    // The depth of field's constants and mode for this frame.
    void prepareDepthOfField(Constants& constants, const Frame& frame, const PostProcessSettings& settings);
    // Creates the depth of field's textures and binding sets on the first frame that draws it.
    [[nodiscard]] bool ensureDepthOfField();

    nvrhi::IDevice* m_device = nullptr;
    bool m_encodeSrgb = false;
    nvrhi::BindingLayoutHandle m_computeLayout;
    nvrhi::BindingLayoutHandle m_tonemapLayout;
    nvrhi::BufferHandle m_constants;
    nvrhi::SamplerHandle m_linearClamp;
    nvrhi::TextureHandle m_dummy;
    nvrhi::ComputePipelineHandle m_gtao;
    nvrhi::ComputePipelineHandle m_gtaoBlur;
    nvrhi::ComputePipelineHandle m_taa;
    nvrhi::ComputePipelineHandle m_bloomDownsample;
    nvrhi::ComputePipelineHandle m_bloomUpsample;
    nvrhi::ComputePipelineHandle m_exposure;
    nvrhi::TextureHandle m_exposureValue; // 1x1 R32F: the adapted exposure, kept between frames
    bool m_exposureValid = false;         // m_exposureValue holds an exposure (it adapts from it)
    bool m_autoExposure = false;          // this frame meters the image
    nvrhi::ComputePipelineHandle m_dofFocus;
    nvrhi::ComputePipelineHandle m_dofCoc;
    nvrhi::ComputePipelineHandle m_dofTileReduce;
    nvrhi::ComputePipelineHandle m_dofDilate;
    nvrhi::ComputePipelineHandle m_dofPrefilter;
    nvrhi::ComputePipelineHandle m_dofGather;
    nvrhi::ComputePipelineHandle m_dofMedianFilter;
    nvrhi::ComputePipelineHandle m_dofComposite;
    nvrhi::TextureHandle m_focusValue; // 1x1 R32F: the ScreenPoint focus in dioptres, kept between frames
    bool m_focusValid = false;         // m_focusValue holds last frame's focus (it adapts from it)
    DofMode m_dofMode = DofMode::Off;
    bool m_dofScreenPoint = false; // this frame meters the focus
    bool m_dofMedian = false;
    u32 m_cinematicPasses = 0;
    Source m_source = kHdr; // the image the passes after the current one read
    nvrhi::ShaderHandle m_tonemapVertex;
    nvrhi::ShaderHandle m_tonemapFragment;
    nvrhi::GraphicsPipelineHandle m_tonemap;

    u32 m_width = 0;
    u32 m_height = 0;
    nvrhi::TextureHandle m_rawAmbientOcclusion;
    nvrhi::TextureHandle m_ambientOcclusion;
    std::array<nvrhi::TextureHandle, 2> m_history{};
    nvrhi::TextureHandle m_bloom; // half resolution, one mip per level
    u32 m_bloomLevels = 0;
    u32 m_historyIndex = 0; // history written this frame
    nvrhi::TextureHandle m_hdr;
    nvrhi::TextureHandle m_depth;
    // Depth of field: created by ensureDepthOfField(), dropped by resize().
    nvrhi::TextureHandle m_coc;                      // full resolution R16F, signed radius in pixels
    nvrhi::TextureHandle m_dofHalf;                  // half resolution: colour and circle of confusion
    nvrhi::TextureHandle m_dofTiles;                 // RG16F: largest near and far radius per 16x16 pixels
    nvrhi::TextureHandle m_dofDilatedTiles;          // the same over each tile's 3x3 neighbours
    std::array<nvrhi::TextureHandle, 2> m_dofFar{};  // half resolution: gathered, then median-filtered
    std::array<nvrhi::TextureHandle, 2> m_dofNear{}; // half resolution, a = coverage: the same
    nvrhi::TextureHandle m_dofOutput;                // full resolution RGBA16F

    nvrhi::BindingSetHandle m_gtaoSet;
    nvrhi::BindingSetHandle m_gtaoBlurSet;
    std::array<nvrhi::BindingSetHandle, 2> m_taaSets{};
    std::array<nvrhi::BindingSetHandle, kSourceCount> m_bloomFirstSets{};
    std::vector<nvrhi::BindingSetHandle> m_bloomDownsampleSets; // level i >= 1 from level i - 1
    std::vector<nvrhi::BindingSetHandle> m_bloomUpsampleSets;   // level i from level i + 1
    std::array<nvrhi::BindingSetHandle, kSourceCount> m_tonemapSets{};
    std::array<nvrhi::BindingSetHandle, kSourceCount> m_exposureSets{};
    nvrhi::BindingSetHandle m_dofFocusSet;
    nvrhi::BindingSetHandle m_dofCocSet;
    nvrhi::BindingSetHandle m_dofTilesSet;
    nvrhi::BindingSetHandle m_dofDilateSet;
    std::array<nvrhi::BindingSetHandle, kDepthOfField> m_dofPrefilterSets{};
    std::array<nvrhi::BindingSetHandle, 2> m_dofGatherSets{}; // far, near
    std::array<nvrhi::BindingSetHandle, 2> m_dofMedianSets{}; // far, near
    // Per source before the depth of field, without and with the median.
    std::array<std::array<nvrhi::BindingSetHandle, 2>, kDepthOfField> m_dofCompositeSets{};
};

} // namespace illusion
