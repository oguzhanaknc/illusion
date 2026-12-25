#pragma once

/// @file
/// Forward PBR renderer for ECS scenes: frustum culling (parallel on the Job System), sorting into
/// instanced batches, GPU skinning of animated meshes, cascaded soft shadows and cube shadow maps for point
/// lights, a depth prepass, decals projected into a decal buffer (ADR 0066), HDR shading (opaque, then
/// back-to-front transparent, then particles), reversed-Z depth, then ambient occlusion, TAA, depth of field
/// (docs/adr/0067-cinematic-post-effects.md), bloom and tonemapping.

#include <illusion/assets/Mesh.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/PostProcess.hpp>
#include <illusion/render/Shadows.hpp>

#include <nvrhi/nvrhi.h>

#include <array>
#include <memory>
#include <optional>
#include <span>

namespace illusion
{

class AnimationWorld;
class DecalPool;
class JobSystem;
class RenderDevice;
class RenderResources;
class World;

/// Camera matrices for one rendered view.
struct RenderView
{
    Mat4 view{1.0f};       ///< World to view.
    Mat4 projection{1.0f}; ///< View to clip (reversed-Z, see perspectiveReversedZ()).
    Vec3 position{0.0f};   ///< Camera position in world space.
    f32 exposure = 1.0f;   ///< Exposure multiplier.
    /// Seconds since this view's previous frame: automatic exposure (PostEffects::adaptationSpeed), level of
    /// detail fades, film grain and twinkling stars advance by it. 0 draws the same instant again, unchanged.
    f32 deltaSeconds = 1.0f / 60.0f;
    u32 layerMask = ~0u; ///< RenderMesh layer bits accepted by this view.
    /// Largest error, in pixels of the colour target's height, a coarser level of detail (Submesh::lods)
    /// may show; each instance draws the coarsest level within it, in the camera pass and its shadows.
    /// RenderMesh::lodBias scales it per instance. 0 always draws full detail.
    f32 lodPixelError = 1.0f;
    /// Seconds an instance takes to cross-fade (dithered) from one level of detail to the next; 0 switches at
    /// once. Uses deltaSeconds; a renderer keeps the fades of the views it draws per Entity.
    f32 lodFadeSeconds = 0.25f;
    /// Borrowed bitset indexed by Entity index (64 entities per word); set bits hide entities in all
    /// passes of this view. Missing words are zero. Keep alive until render() returns.
    std::span<const u64> hiddenEntities{};
    /// Borrowed poses of the rendered World (docs/adr/0059-skeletal-animation.md): skinned meshes whose
    /// AnimationPose this AnimationWorld wrote in its last update are skinned on the GPU; the others, and all
    /// of them when null, are drawn in their bind pose. Keep alive until render() returns.
    const AnimationWorld* animation = nullptr;
    /// Borrowed decals spawned at run time (docs/adr/0066-decals.md), drawn with the Decal Components: the
    /// live, visible ones whose material DecalPool::resolvedMaterial() has. Keep alive until render()
    /// returns.
    const DecalPool* decals = nullptr;
    /// The camera's lens, for a DepthOfField (fromCamera() fills it with thinLensOf()).
    ThinLens lens{};
    /// The camera's shutter angle in radians, for a MotionBlur (fromCamera() copies Camera::shutterAngle).
    f32 shutterAngle = 3.1415927f;
    /// The view jumped to another shot this frame: temporal history is dropped as after
    /// SceneRenderer::resetTemporalHistory(), the ScreenPoint focus of a DepthOfField snaps to its depth and
    /// a MotionBlur blurs nothing.
    bool cameraCut = false;

    /// View looking through @p camera placed at @p transform, for a target with @p aspect (width / height).
    [[nodiscard]] static RenderView fromCamera(const Transform& transform, const Camera& camera,
                                               f32 aspect) noexcept;
};

/// Highest-priority active Camera with a Transform; null when none exists. Ties use the lowest index.
[[nodiscard]] Entity findMainCamera(World& world);

/// Diagnostic shading modes; Lit is the normal physically based image.
enum class RenderDebugView : u32
{
    Lit,              ///< Normal shading.
    Unlit,            ///< Base colour plus emission.
    Albedo,           ///< Base colour.
    Normals,          ///< World normal mapped to [0, 1].
    Roughness,        ///< Material roughness.
    Metallic,         ///< Material metallic factor.
    AmbientOcclusion, ///< Combined material and screen-space occlusion.
    ShadowCascades,   ///< Colour of the shadow cascade covering each surface.
    MotionVectors,    ///< Screen-space velocity around neutral grey.
    LevelOfDetail,    ///< Colour of the level of detail drawn (green: full detail, then yellow, orange, red).
    /// Circle of confusion of the scene's DepthOfField: blue in front of the focus, orange behind it, black
    /// where sharp (black everywhere without a DepthOfField).
    CircleOfConfusion,
    /// Point and spot lights in each surface's light cluster: black none, then blue, green, yellow and red at
    /// 32 or more.
    LightComplexity,
    /// Reflection probes covering each surface: dark grey none, green one, yellow two, red three or more
    /// (the probes in the view's list).
    ReflectionProbes,
    /// The diffuse light the irradiance volumes give each surface (their probes' irradiance along the
    /// normal), tinted magenta where no volume covers it.
    IrradianceProbes,
    /// Light the surfaces give off themselves: their emission and, for unlit materials, their base colour.
    Emission,
};

/// Borrowed targets of the last render(), valid until resize or renderer destruction. Record overlays
/// after render(); sample depth instead of attaching it. Use outputSize for rasterization and map to
/// renderSize for depth/ID loads. IDs are live World handles, never persistent scene identifiers.
struct RenderViewTargets
{
    nvrhi::ITexture* depth = nullptr; ///< Reversed-Z depth, available as an SRV.
    nvrhi::ITexture* ids = nullptr; ///< Optional RG32_UINT (Entity index, generation); ~0u means background.
    nvrhi::ITexture* hdr = nullptr; ///< Linear HDR scene colour.
    nvrhi::ITexture* motion = nullptr;   ///< RG16F velocity in UV units.
    UVec2 renderSize{0};                 ///< Size of the internal targets.
    UVec2 outputSize{0};                 ///< Size of the caller's colour target.
    Mat4 viewProjection{1.0f};           ///< Jittered world-to-clip matrix.
    Mat4 unjitteredViewProjection{1.0f}; ///< Matrix used for culling and tool coordinates.
};

/// Counters from the last SceneRenderer::render() call.
struct RenderStats
{
    u32 candidates = 0;    ///< RenderMesh entities considered.
    u32 visible = 0;       ///< Entities that passed frustum culling.
    u32 drawCalls = 0;     ///< Instanced draw calls issued.
    u64 triangles = 0;     ///< Triangles submitted.
    u32 shadowCasters = 0; ///< Shadow-caster instances, summed over cascades.
    /// Casters whose shadows the cached cascades keep (ShadowSettings::caching).
    u32 cachedShadowCasters = 0;
    /// Of shadowCasters, those drawn into the cached cascades (what scrolled in or changed; 0 while nothing
    /// does).
    u32 shadowCacheCasters = 0;
    u32 shadowDrawCalls = 0;      ///< Instanced draw calls issued for the directional light's cascades.
    u32 shadowedPointLights = 0;  ///< Point lights that got a cube shadow map this frame (ADR 0051).
    u32 pointShadowCasters = 0;   ///< Shadow-caster instances, summed over the cube faces of point lights.
    u32 pointShadowDrawCalls = 0; ///< Instanced draw calls issued for point light shadows.
    /// Active lights beyond kMaxDirectionalLights, and visible point and spot lights beyond kMaxLocalLights.
    u32 lightsDropped = 0;
    /// Point and spot lights whose range reaches into the view (at most kMaxLocalLights).
    u32 localLights = 0;
    /// Light references left out of full light clusters (0 unless thousands of lights overlap one region).
    u32 clusterLightsDropped = 0;
    u32 particles = 0;         ///< Live particles drawn (ParticleEmitter, ADR 0047).
    u32 atmosphereUpdates = 0; ///< 1 when a SkyAtmosphere redrew its lighting cube map (it changed).
    u32 fogFroxels = 0;        ///< Froxels of the VolumetricFog lit this frame (0 without fog, ADR 0050).
    /// Camera-visible instances per level of detail (index 0: full detail; see RenderView::lodPixelError).
    /// An instance cross-fading between two levels counts at both.
    std::array<u32, kMaxSubmeshLods + 1> lodInstances{};
    u32 lodFades = 0; ///< Camera-visible instances cross-fading between two levels of detail.
    /// Skinned instances posed on the GPU (seen by the camera or a shadow view; RenderView::animation).
    u32 skinnedInstances = 0;
    u32 skinnedVertices = 0; ///< Vertices the skinning pass wrote.
    u32 terrainNodes = 0;    ///< CDLOD nodes of TerrainTiles drawn by the camera or a shadow view (ADR 0074).
    /// Of terrainNodes, those of tiles with holes, drawn through the masked variant of their terrain shader.
    u32 terrainMaskedNodes = 0;
    /// Of terrainNodes, those drawn from the overview of a streamed Terrain for tiles that are not resident.
    u32 terrainOverviewNodes = 0;
    /// Pipelines of material shaders built this frame: on a shader's first draw in a state, after a hot
    /// reload (RenderResources::updateShader()) or new shadow settings; 0 in steady state (ADR 0063).
    u32 pipelinesBuilt = 0;
    u32 grassFields = 0; ///< Grass Components whose ground is within reach of the view (ADR 0076).
    u32 decals = 0;      ///< Decals drawn (visible, resolved, within SceneRenderer::kMaxVisibleDecals).
    /// Instanced draw calls of the decal pass and the decal emission pass: one per run of decals with one
    /// material and one sort order, in each pass the material's shader writes.
    u32 decalDrawCalls = 0;
    u32 decalsDropped = 0; ///< Visible decals beyond SceneRenderer::kMaxVisibleDecals (the farthest).
    /// Compute dispatches of the cinematic effects (depth of field, motion blur, lens flares) recorded this
    /// frame; 0 without them.
    u32 cinematicPasses = 0;
    /// Captured ReflectionProbes whose box reaches into the view (at most kMaxVisibleReflectionProbes).
    u32 reflectionProbes = 0;
    u32 reflectionProbeCaptures = 0; ///< ReflectionProbes captured this frame (six views each).
    /// ReflectionProbes whose baked data (RenderReflectionProbe) was uploaded into their slot this frame.
    u32 reflectionProbeUploads = 0;
    /// ReflectionProbes still waiting for a capture or an upload of their baked data after this frame.
    u32 reflectionProbesPending = 0;
    /// Active ReflectionProbes without a slot (beyond ReflectionProbeSettings::slots) or beyond
    /// kMaxVisibleReflectionProbes in the view.
    u32 reflectionProbesDropped = 0;
    /// Resident IrradianceVolumes whose box reaches into the view (at most
    /// IrradianceVolumeSettings::volumes).
    u32 irradianceVolumes = 0;
    /// 1 when the irradiance volume atlases were filled again this frame (the resident volumes or their data
    /// changed).
    u32 irradianceVolumeUploads = 0;
    /// Active IrradianceVolumes with baked data beyond IrradianceVolumeSettings::volumes.
    u32 irradianceVolumesDropped = 0;
    /// Probes of live volumes lit again this frame (at most IrradianceVolumeSettings::liveProbesPerFrame).
    u32 irradianceProbesRelit = 0;
};

/// Completed GPU pass measurements in milliseconds, obtained without blocking the graphics queue.
struct RenderGpuTimings
{
    bool available = false;      ///< Requested at creation and supported by the GPU.
    bool valid = false;          ///< At least one complete frame has been measured.
    f32 shadows = 0.0f;          ///< Shadow maps.
    f32 depth = 0.0f;            ///< Depth/ID prepass and occlusion culling.
    f32 ambientOcclusion = 0.0f; ///< Screen-space ambient occlusion.
    /// Volumetric fog, lighting, decal emission, transparency, wireframe and transparent IDs.
    f32 shading = 0.0f;
    f32 post = 0.0f;         ///< Temporal resolve, exposure, bloom, lens flares and tonemapping.
    f32 skinning = 0.0f;     ///< Skinning of animated meshes.
    f32 decals = 0.0f;       ///< The decal pass and the decal emission pass together.
    f32 depthOfField = 0.0f; ///< The depth of field passes, with the ScreenPoint focus.
    f32 motionBlur = 0.0f;   ///< The motion blur passes.
};

/// Where the skinning pass of a SceneRenderer wrote the vertices of one skinned instance.
struct SkinnedVertexRange
{
    nvrhi::IBuffer* vertices = nullptr; ///< Posed vertices in the Vertex layout (null: no range).
    nvrhi::IBuffer* previousPositions =
        nullptr;         ///< One Vec4 per vertex: the positions under the previous pose.
    u32 firstVertex = 0; ///< Index of the instance's first vertex in both buffers.
    u32 vertexCount = 0; ///< Vertices of its mesh.
};

/// Reflection probes of a SceneRenderer (docs/adr/0073-reflection-and-irradiance-probes.md).
struct ReflectionProbeSettings
{
    bool enabled = true;  ///< Capture and sample ReflectionProbes; false shades with the sky alone.
    u32 resolution = 128; ///< Face size in texels of every probe's cube map: a power of two, 16 to 512.
    /// Probes kept on the GPU at once, 1 to 128; when all are taken, the slot unseen for longest is reused.
    u32 slots = 32;
    u32 capturesPerFrame = 1; ///< Probes captured per render() at most (six views each), 1 to 16.
    /// Captures sample the probes captured or uploaded before them, so light bounces between probes (the
    /// second bounce of bakeReflectionProbes()); false captures see the sky's reflections only.
    bool capturesSeeProbes = false;
};

/// Irradiance volumes of a SceneRenderer (docs/adr/0073-reflection-and-irradiance-probes.md).
struct IrradianceVolumeSettings
{
    /// Sample the baked IrradianceVolumes; false lights diffuse surfaces with the sky alone.
    bool enabled = true;
    /// Volumes kept on the GPU at once, 1 to 8: those of the highest priority, then the smallest.
    u32 volumes = 8;
    /// Probes of live volumes (IrradianceVolume::live) lit again per frame. When more are resident, each is
    /// lit every few frames. 0 shows live volumes with the light of their bake.
    u32 liveProbesPerFrame = 512;
    /// Seconds over which live volumes follow a change of the light (time constant); 0 follows at once.
    f32 liveSmoothing = 0.15f;
};

/// Creation parameters for SceneRenderer.
struct SceneRendererDesc
{
    nvrhi::Format colorFormat = nvrhi::Format::SBGRA8_UNORM; ///< Format of the targets passed to render().
    Vec3 ambient{0.03f}; ///< Uniform ambient radiance, used when the scene has no SkyLight.
    Vec4 clearColor{0.02f, 0.02f, 0.03f,
                    1.0f};        ///< Background radiance where nothing is drawn (before tonemapping).
    ShadowSettings shadows;       ///< Shadow quality.
    PostProcessSettings post;     ///< Ambient occlusion, bloom and anti-aliasing.
    bool occlusionCulling = true; ///< Skip opaque objects hidden behind others (GPU, two-phase Hi-Z).
    /// Use bindless materials and multi-draw indirect when the device supports them (GpuInfo::bindless and
    /// GpuInfo::multiDrawIndirect); otherwise, or when false, draw each batch with its material's bindings.
    bool bindless = true;
    bool entityIds = false; ///< Allocate and write an RG32_UINT Entity ID attachment.
    bool gpuTimers = false; ///< Measure GPU passes when timestamp queries are available.
    /// Draw Decal Components (ADR 0066). False creates neither the receiver mask the depth prepass writes nor
    /// the decal buffer, for views that never show decals.
    bool decals = true;
    /// Build the pipelines of material shaders on background jobs of the Job System given to render() (ADR
    /// 0071): a surface whose pipelines are not built yet is not drawn (in no pass) until they are, so no
    /// frame waits for a pipeline compile. False builds them when first drawn, for views that must show every
    /// surface in their first frame (tests, thumbnails, fixed-step runs).
    bool backgroundPipelines = false;
    /// ReflectionProbe capture and sampling; the cube map array is created when the first probe is seen.
    ReflectionProbeSettings reflectionProbes;
    /// IrradianceVolume sampling; the atlases are created when the first volume with baked data is seen.
    IrradianceVolumeSettings irradianceVolumes;
    /// Room for tufts of Grass (ADR 0076) in one view, 208 bytes each, allocated when a view has some. When
    /// the grass around the camera would need more, all of it grows evenly thinner. 0 draws no grass.
    u32 maxGrassInstances = 131072;
    /// Draw back faces of one-sided surfaces too, black with alpha -1 in the HDR colour, so that a capture
    /// can tell that it looks at the inside of geometry (bakeIrradianceVolumes()).
    bool backFaceMask = false;
};

/// Renders World entities that have Transform + RenderMesh, lit by DirectionalLight, PointLight, SpotLight
/// and SkyLight (+ RenderSky) entities, with the SkyLight's environment as background, reflections from
/// the ReflectionProbes it captures (or whose baked RenderReflectionProbe data it uploads) and diffuse light
/// from the baked RenderIrradianceVolume data of IrradianceVolumes, and projects the Decals with a
/// RenderDecal onto them. A RenderAssetResolver turns the saved MeshRenderer, SkyLight, Decal,
/// ReflectionProbe and IrradianceVolume Components into RenderMesh, RenderSky, RenderDecal,
/// RenderReflectionProbe and RenderIrradianceVolume. Use on the render thread.
class SceneRenderer : NonCopyable
{
public:
    /// Directional lights used per frame (the first ones found).
    static constexpr u32 kMaxDirectionalLights = 4;
    /// Point and spot lights used per view: those whose range reaches into the view, the first ones found.
    /// Each surface pays only for the lights of its cluster (docs/adr/0072-clustered-lights-reflections-and-
    /// sky-lighting.md).
    static constexpr u32 kMaxLocalLights = 1024;
    /// Decals drawn per view; beyond it the nearest are kept (RenderStats::decalsDropped).
    static constexpr u32 kMaxVisibleDecals = 4096;
    /// ReflectionProbes sampled per view: the captured ones whose box reaches into it, by priority, then the
    /// smallest boxes.
    static constexpr u32 kMaxVisibleReflectionProbes = 64;

    /// Creates the renderer. Returns nullptr (and logs why) on failure.
    [[nodiscard]] static std::unique_ptr<SceneRenderer>
    create(RenderDevice& device, RenderResources& resources, const SceneRendererDesc& desc = {});
    ~SceneRenderer();

    /// Clears @p colorTarget and renders @p world into it as seen from @p view. Culling runs on @p jobs
    /// when given. The renderer owns a matching depth buffer, resized automatically.
    void render(nvrhi::ICommandList* commandList, nvrhi::ITexture* colorTarget, World& world,
                const RenderView& view, JobSystem* jobs = nullptr);

    /// Counters from the last render() call.
    [[nodiscard]] const RenderStats& stats() const noexcept;
    /// Whether the last render() left out surfaces whose pipelines were still building on background jobs
    /// (SceneRendererDesc::backgroundPipelines); a later render() draws them.
    [[nodiscard]] bool buildingPipelines() const noexcept;
    /// Changes SceneRendererDesc::backgroundPipelines; turning it off waits for the builds in flight.
    void setBackgroundPipelines(bool enabled);
    /// Polls completed timestamp queries; never waits. Retains the last complete frame while GPU work runs.
    [[nodiscard]] const RenderGpuTimings& gpuTimings();

    /// Captures every ReflectionProbe again, within ReflectionProbeSettings::capturesPerFrame per render().
    void refreshReflectionProbes() noexcept;
    /// Captures the ReflectionProbe of @p entity again at the next opportunity; ignored for other entities.
    void refreshReflectionProbe(Entity entity);
    /// Reads the cube map in the slot of the ReflectionProbe of @p entity back from the GPU (RGBA16F, every
    /// mip), with the probe's box and capture fields of the last render(), for a bake. Submits its own copy
    /// and waits for the GPU, so call it between frames, after the command lists of render() were executed.
    /// std::nullopt when the probe has no capture or upload in a slot, or on a GPU failure.
    [[nodiscard]] std::optional<ProbeData> readReflectionProbe(Entity entity);

    /// Changes the ambient radiance used without a SkyLight.
    void setAmbient(Vec3 ambient) noexcept;
    /// Changes the background radiance used without a sky.
    void setClearColor(Vec4 color) noexcept;
    /// Targets for readback and overlays recorded after render().
    [[nodiscard]] const RenderViewTargets& viewTargets() const noexcept;
    /// Selects diagnostic shading (disables temporal accumulation, bloom and exposure for diagnostics).
    void setDebugView(RenderDebugView mode) noexcept;
    /// Enables the opaque wireframe overlay; returns false if non-solid fill is unsupported.
    bool setWireframeOverlay(bool enabled) noexcept;
    /// Current diagnostic mode.
    [[nodiscard]] RenderDebugView debugView() const noexcept;

    /// Current shadow settings.
    [[nodiscard]] const ShadowSettings& shadowSettings() const noexcept;

    /// Changes the shadow settings; GPU resources are recreated at the next render() if needed.
    void setShadowSettings(const ShadowSettings& settings) noexcept;

    /// Current post-processing settings.
    [[nodiscard]] const PostProcessSettings& postProcessSettings() const noexcept;

    /// Changes the post-processing settings; textures are recreated at the next render() if needed.
    void setPostProcessSettings(const PostProcessSettings& settings) noexcept;

    /// Whether hidden opaque objects are culled on the GPU.
    [[nodiscard]] bool occlusionCulling() const noexcept;

    /// Turns GPU occlusion culling on or off.
    void setOcclusionCulling(bool enabled) noexcept;

    /// Opaque instances the GPU drew in the last render() (after occlusion culling). Maps a readback
    /// buffer, so call it only when the GPU has finished that frame (tools, tests, statistics overlays).
    [[nodiscard]] u32 readGpuDrawnInstances() const;

    /// Tufts of Grass (ADR 0076) the last finished frame drew. Maps a GPU buffer: call it when the GPU is
    /// idle.
    [[nodiscard]] u32 readGrassInstances() const;

    /// True if the last render() used bindless materials and multi-draw indirect.
    [[nodiscard]] bool usesBindless() const noexcept;

    /// Forgets camera, object-motion, occlusion and TAA history, for example after a camera cut or a
    /// World replacement. Use one renderer per view; each render() advances that renderer's history.
    void resetTemporalHistory() noexcept;

    /// Screen-space motion vectors written by the last render() (RG16F, UV units, current minus previous
    /// position; zero where nothing moved or nothing was drawn). For debug views and tools.
    [[nodiscard]] nvrhi::ITexture* motionVectors() const noexcept;

    /// Cascades used by the last render() call (count 0 when nothing cast shadows).
    [[nodiscard]] const ShadowCascades& shadowCascades() const noexcept;

    /// The range of @p entity in the skinned vertex buffers, kept while its pose lasts and written by the
    /// last render() that drew it; empty for other entities. For tools and tests: the buffers are replaced
    /// when they grow.
    [[nodiscard]] SkinnedVertexRange skinnedVertices(Entity entity) const noexcept;

private:
    SceneRenderer();
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace illusion
