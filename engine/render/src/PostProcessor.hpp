#pragma once

// Internal: post-processing passes of the SceneRenderer (GTAO, TAA, exposure, depth of field, motion blur,
// bloom, lens flares, tonemapping with lens dirt) and their size-dependent textures and cached binding sets.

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
        Mat4 unjitteredViewProjection;
        // The camera of the previous frame (unjittered), when cameraHistoryValid; for the motion blur.
        Mat4 cameraPreviousViewProjection;
        bool cameraHistoryValid = false;
        f32 exposure = 1.0f;
        bool historyValid = false;
        bool diagnostic = false;
        u32 frameIndex = 0;
        u32 noiseFrame = 0; // frames of the view's clock (RenderView::deltaSeconds), for the film grain
        f32 deltaSeconds = 1.0f / 60.0f;
        const PostEffects* effects = nullptr;       // the scene's, or none: manual exposure, ACES, no grading
        const DepthOfField* depthOfField = nullptr; // the scene's, or none: nothing blurs
        const MotionBlur* motionBlur = nullptr;     // the scene's, or none: nothing blurs
        nvrhi::ITexture* lensDirt = nullptr;        // the PostEffects' lens dirt, or none: no dirt
        ThinLens lens;
        f32 shutterAngle = 3.1415927f;
        bool cameraCut = false;             // the ScreenPoint focus snaps
        bool circleOfConfusionView = false; // the depth of field shows its circle of confusion
    };

    // @p constantVersions: writes of its volatile constant buffer that may be in flight at once.
    bool initialize(nvrhi::IDevice* device, nvrhi::Format outputFormat, u32 constantVersions = 16);

    // Recreates the size-dependent textures and binding sets for `hdr` and `depth` (both of the render
    // size). Call when they change.
    void resize(nvrhi::ITexture* hdr, nvrhi::ITexture* depth, nvrhi::ITexture* motion,
                const PostProcessSettings& settings);

    // Screen-space ambient occlusion texture read by the forward pass (RGBA16F): xyz the bent normal (world
    // space, the mean unoccluded direction), w the visibility (1 = unoccluded).
    [[nodiscard]] nvrhi::ITexture* ambientOcclusion() const noexcept { return m_ambientOcclusion; }

    // Writes the per-frame constants. Call before the passes below.
    void beginFrame(nvrhi::ICommandList* commands, const Frame& frame, const PostProcessSettings& settings);

    // GTAO from the depth buffer (after the depth prepass).
    void computeAmbientOcclusion(nvrhi::ICommandList* commands);

    // TAA (when enabled) and the exposure metered from its result.
    void resolveTemporal(nvrhi::ICommandList* commands, const PostProcessSettings& settings);

    // The depth of field of the DepthOfField given to beginFrame(), when it is drawn this frame.
    void resolveDepthOfField(nvrhi::ICommandList* commands);

    // The motion blur of the MotionBlur given to beginFrame(), when it is drawn this frame.
    void resolveMotionBlur(nvrhi::ICommandList* commands);

    // Bloom, lens flares and tonemapping of the image so far into `output`.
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
        Mat4 motionCurrent;  // jittered clip -> unjittered clip of this frame
        Mat4 motionPrevious; // jittered clip -> clip of the previous frame
        Vec4 motionBlur;  // x: radius per pixel of motion, y: camera share, z: largest radius (px), w: taps
        Vec4 motionTiles; // x: tile size in pixels, y: 8x8 blocks per tile side, zw: tiles
        Vec4 lens;        // x: dirt intensity (0: none), y: flare intensity (0: none), z: dirt mip
        Vec4 flare;       // x: threshold, y: ghosts, z: ghost spacing, w: halo radius (fraction of the half
                          // diagonal)
        Vec4 flareShift;  // x: red and blue offset (fraction of the width)
        Vec4 lift;        // rgb: lift of the colour grading
        Vec4 gamma;       // rgb: 1 / gamma of the colour grading
        Vec4 gain;        // rgb: gain of the colour grading
        Mat4 inverseView; // view -> world (jittered), for the bent normals of GTAO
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
        kMotionBlur = 4,   // the motion blur's output, from one of the sources before it
        kSourceCount = 5,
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
    // The tonemap's binding set of @p source, made again after the flares or the lens dirt changed.
    [[nodiscard]] nvrhi::IBindingSet* tonemapSetOf(Source source);
    // The depth of field's constants and mode for this frame.
    void prepareDepthOfField(Constants& constants, const Frame& frame, const PostProcessSettings& settings);
    // Creates the depth of field's textures and binding sets on the first frame that draws it.
    [[nodiscard]] bool ensureDepthOfField();
    // The lens flares' and lens dirt's constants and switches for this frame.
    void prepareLens(Constants& constants, const Frame& frame, const PostProcessSettings& settings);
    // Creates the flares' texture and binding set on the first frame that draws them.
    [[nodiscard]] bool ensureFlares();
    // The motion blur's constants and switch for this frame.
    void prepareMotionBlur(Constants& constants, const Frame& frame, const PostProcessSettings& settings);
    // Creates the motion blur's textures and binding sets on the first frame that draws it.
    [[nodiscard]] bool ensureMotionBlur();
    // The image of @p source; null for the depth of field's before it exists.
    [[nodiscard]] nvrhi::ITexture* sourceTexture(Source source) const noexcept;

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
    nvrhi::ComputePipelineHandle m_motionVelocity;
    nvrhi::ComputePipelineHandle m_motionTiles;
    nvrhi::ComputePipelineHandle m_motionReduce;
    nvrhi::ComputePipelineHandle m_motionNeighbour;
    nvrhi::ComputePipelineHandle m_motionGather;
    nvrhi::ComputePipelineHandle m_lensFlare;
    nvrhi::TextureHandle m_focusValue; // 1x1 R32F: the ScreenPoint focus in dioptres, kept between frames
    bool m_focusValid = false;         // m_focusValue holds last frame's focus (it adapts from it)
    DofMode m_dofMode = DofMode::Off;
    bool m_dofScreenPoint = false; // this frame meters the focus
    bool m_dofMedian = false;
    bool m_motionBlur = false;             // this frame blurs motion
    bool m_flares = false;                 // this frame draws lens flares
    u32 m_flareLevel = 0;                  // the bloom level the flares read
    nvrhi::ITexture* m_lensDirt = nullptr; // this frame's lens dirt texture (null: none)
    UVec2 m_motionTileCount{0};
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
    nvrhi::TextureHandle m_motion;
    // Depth of field: created by ensureDepthOfField(), dropped by resize().
    nvrhi::TextureHandle m_coc;                      // full resolution R16F, signed radius in pixels
    nvrhi::TextureHandle m_dofHalf;                  // half resolution: colour and circle of confusion
    nvrhi::TextureHandle m_dofTiles;                 // RG16F: largest near and far radius per 16x16 pixels
    nvrhi::TextureHandle m_dofDilatedTiles;          // the same over each tile's 3x3 neighbours
    std::array<nvrhi::TextureHandle, 2> m_dofFar{};  // half resolution: gathered, then median-filtered
    std::array<nvrhi::TextureHandle, 2> m_dofNear{}; // half resolution, a = coverage: the same
    nvrhi::TextureHandle m_dofOutput;                // full resolution RGBA16F
    // Motion blur: created by ensureMotionBlur(), dropped by resize(). The tile textures are sized for the
    // smallest tiles (8 pixels); larger tiles use their top left corner.
    nvrhi::TextureHandle m_motionVelocities;   // full resolution RGBA16F: radius (px), view depth (m)
    nvrhi::TextureHandle m_motionBlocks;       // RG16F: the longest radius of every 8x8 pixels
    nvrhi::TextureHandle m_motionTileMax;      // RG16F: the longest radius of every tile
    nvrhi::TextureHandle m_motionNeighbourMax; // RG16F: the same over each tile's 3x3 neighbours
    nvrhi::TextureHandle m_motionOutput;       // full resolution RGBA16F
    // Lens flares: created by ensureFlares(), dropped by resize().
    nvrhi::TextureHandle m_flareTexture; // RGBA16F at the size of bloom level m_flareLevel
    nvrhi::BindingSetHandle m_flareSet;
    // The flares and lens dirt the tonemap sets were made with: other ones make them again.
    nvrhi::ITexture* m_tonemapFlares = nullptr;
    nvrhi::ITexture* m_tonemapDirt = nullptr;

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
    nvrhi::BindingSetHandle m_motionVelocitySet;
    nvrhi::BindingSetHandle m_motionTilesSet;
    nvrhi::BindingSetHandle m_motionReduceSet;
    nvrhi::BindingSetHandle m_motionNeighbourSet;
    std::array<nvrhi::BindingSetHandle, kMotionBlur> m_motionGatherSets{}; // per source before it
};

} // namespace illusion
