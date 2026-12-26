#include "EnvironmentBaker.hpp"
#include "GpuCulling.hpp"
#include "GrassRenderer.hpp"
#include "IrradianceVolumes.hpp"
#include "LightClusters.hpp"
#include "ParticleRenderer.hpp"
#include "PostProcessor.hpp"
#include "ReflectionProbes.hpp"
#include "RenderResourcesImpl.hpp"
#include "ShadowCache.hpp"
#include "ShadowCaster.hpp"
#include "VolumetricFogRenderer.hpp"

#include <illusion/animation/AnimationComponents.hpp>
#include <illusion/animation/AnimationWorld.hpp>
#include <illusion/assets/ProbeData.hpp>
#include <illusion/assets/TextureCompression.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Memory.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Wind.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/BuiltinShaders.hpp>
#include <illusion/render/DecalPool.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/SceneRenderer.hpp>
#include <illusion/render/SkyAtmosphere.hpp>
#include <illusion/terrain/TerrainComponents.hpp>
#include <illusion/terrain/TerrainLod.hpp>
#include <illusion/terrain/TerrainStreaming.hpp>

#include <nvrhi/utils.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <numbers>
#include <numeric>
#include <optional>
#include <unordered_map>
#include <utility>
#include <vector>

namespace illusion
{
namespace
{

// GPU layouts; must match Common.slang (std140 for the constant buffer, std430 for instances).
struct GpuDirectionalLight
{
    Vec4 direction; // w: 1 with contact shadows
    Vec4 color;
};

// A point or spot light (LocalLightData in Common.slang).
struct GpuLocalLight
{
    Vec4 positionRange;
    Vec4 color;  // w: 1 + its slot in GpuViewConstants::pointShadows (0: none)
    Vec4 spot;   // xyz: direction, w: cosine of the outer angle (kPointLightCone for a point light)
    Vec4 params; // x: 1 / (cosine of the inner angle - cosine of the outer angle), y: 1 with contact shadows
};
static_assert(sizeof(GpuLocalLight) == 64);
constexpr f32 kPointLightCone = -2.0f;

struct GpuShadowCascade
{
    Mat4 viewProjection;
    Vec4 params; // x: split far, y: world size, z: depth range
};

struct GpuPointShadow
{
    Mat4 faces[kPointShadowFaces]; // world -> face clip (pointShadowFaceMatrix())
    Vec4 positionNear;             // xyz: light position, w: near distance
    Vec4 params;                   // x: depth bias, y: normal bias (texels), z: source radius, w: resolution
};
static_assert(sizeof(GpuPointShadow) == 416);

struct GpuViewConstants
{
    Mat4 viewProjection;
    Vec4 cameraPosition; // xyz
    Vec4 effects;        // x: AO enabled, y: debug view, z: orthographic projection, w: noise frame
    u32 directionalCount;
    u32 localLightCount;
    u32 decals; // 1 in frames with a decal pass
    u32 padding;
    GpuDirectionalLight directional[SceneRenderer::kMaxDirectionalLights];
    Mat4 inverseViewProjection;
    Mat4 skyRotation; // world direction -> environment direction
    Vec4 sky;         // x: specular intensity, y: last specular mip, z: background intensity
    Vec4 sh[9];       // diffuse irradiance, intensity applied
    GpuShadowCascade cascades[kMaxShadowCascades];
    Vec4 shadow;        // x: cascade count, y: shadowed light index, z: tan(angular radius), w: resolution
    Vec4 shadowBias;    // x: depth bias, y: normal bias (texels), z: max distance
    Vec4 cameraForward; // xyz
    Mat4 unjitteredViewProjection;
    Mat4 previousViewProjection; // unjittered, previous frame
    Vec4 wind;                   // xyz: normalized direction, w: speed (m/s; 0 without a Wind)
    Vec4 windGusts;              // x: gust strength, y: gust frequency, z: turbulence, w: time
    Vec4 windHistory;            // x: time of the previous frame
    GpuAtmosphere atmosphere;    // the SkyAtmosphere, when atmosphereLook.z is 1
    Vec4 atmosphereLook; // x: star brightness, y: seconds, z: 1 with a SkyAtmosphere, w: moon lit fraction
    Vec4 fog;            // x: 1 with VolumetricFog, y: near, z: slices / log(far / near), w: slices
    Vec4 fogScreen;      // xy: 1 / render size, zw: render size
    GpuPointShadow pointShadows[kMaxShadowedPointLights]; // the shadowed point lights (ADR 0051)
    Vec4 reflections;      // x: 1 with screen-space reflections, y: max roughness, z: max distance, w: steps
    Vec4 reflectionParams; // x: thickness, y: intensity, z: 1 when water reflects the screen
    Vec4 probes;           // x: reflection probe records, y: last mip of their cube maps
    Vec4 volumes;          // x: irradiance volume records, yz: 1 / distance atlas size
    Vec4 contactShadows;   // x: steps (0: off), y: length, z: thickness, w: max distance
    Vec4 pixelFootprint; // x: a pixel's size in metres per metre of view depth, y: its size in an ortho view
    std::array<Vec4, ShaderGlobals::kCount> shaderGlobals; // the scene's ShaderGlobals
};
static_assert(offsetof(GpuViewConstants, directional) == 112);
static_assert(offsetof(GpuViewConstants, inverseViewProjection) == 240);
static_assert(offsetof(GpuViewConstants, sh) == 384);
static_assert(offsetof(GpuViewConstants, cascades) == 528);
static_assert(offsetof(GpuViewConstants, cameraForward) == 880);
static_assert(offsetof(GpuViewConstants, previousViewProjection) == 960);
static_assert(offsetof(GpuViewConstants, wind) == 1024);
static_assert(offsetof(GpuViewConstants, pointShadows) % 16 == 0);
static_assert(offsetof(GpuViewConstants, shaderGlobals) % 16 == 0);
static_assert(ShaderGlobals::kCount == 8); // shaderGlobals in Common.slang

struct GpuInstance
{
    Mat4 world;
    Mat4 normalMatrix;
    Mat4 previousWorld;
    u32 extra[4]; // [0]: material table index
};

// Shadow views: the cascades, then the cube faces of each shadowed point light.
constexpr u32 kPointShadowViews = kMaxShadowedPointLights * kPointShadowFaces;
constexpr u32 kShadowViews = kMaxShadowCascades + kPointShadowViews;

// Distance below which every object draws at full detail (the camera is at or inside its bounds).
constexpr f32 kLodMinDistance = 1.0e-3f;

// GpuInstance::extra[3] (layout matches kLodFade* in Common.slang): the level of detail in bits 20-23 (for
// the debug view) and, while an instance cross-fades between two levels, the dither of this copy: bit 17
// set, bits 0-15 the fade threshold, bit 16 set for the outgoing level (it keeps the pixels whose noise is
// at or above the threshold; the incoming level keeps the others, so every pixel is covered once).
constexpr u32 kLodFadeActive = 1u << 17;
constexpr u32 kLodFadeOutgoing = 1u << 16;
constexpr u32 kLodFadeLevelShift = 20;

// The extra[3] code of one copy of an instance at level @p lod; @p fade in [0, 1) while cross-fading.
u32 lodFadeCode(u32 lod, f32 fade, bool fading, bool outgoing) noexcept
{
    u32 code = lod << kLodFadeLevelShift;
    if (fading)
    {
        code |= kLodFadeActive | static_cast<u32>(std::clamp(fade, 0.0f, 1.0f) * 65535.0f + 0.5f);
        code |= outgoing ? kLodFadeOutgoing : 0u;
    }
    return code;
}

// GpuInstance::extra[3] bits 24-31: the decal layers the instance receives on (kDecalLayerShift in
// Common.slang).
constexpr u32 kDecalLayerShift = 24;

// The cosines of a SpotLight's angles, kept valid: the outer angle within (0, pi / 2) and the inner one below
// it.
struct SpotCone
{
    f32 cosInner;
    f32 cosOuter;
};

SpotCone spotCone(const SpotLight& light) noexcept
{
    constexpr f32 kMaxOuter = 1.5533430f; // 89 degrees
    const f32 outer = std::clamp(std::isfinite(light.outerAngle) ? light.outerAngle : 0.6f, 1e-3f, kMaxOuter);
    const f32 inner = std::clamp(std::isfinite(light.innerAngle) ? light.innerAngle : 0.0f, 0.0f, outer);
    const f32 cosOuter = std::cos(outer);
    return SpotCone{std::max(std::cos(inner), cosOuter + 1e-4f), cosOuter};
}

// The smallest sphere around a cone from @p apex along @p direction of length @p range and half-angle with
// cosine @p cosAngle: the cap's circumsphere for wide cones, the sphere through the apex and the cap's rim
// for narrow ones.
Sphere spotBounds(Vec3 apex, Vec3 direction, f32 range, f32 cosAngle) noexcept
{
    constexpr f32 kCos45 = 0.70710678f;
    if (cosAngle < kCos45)
    {
        const f32 sinAngle = std::sqrt(std::max(1.0f - cosAngle * cosAngle, 0.0f));
        return Sphere{apex + direction * (range * cosAngle), range * sinAngle};
    }
    const f32 radius = range / (2.0f * cosAngle);
    return Sphere{apex + direction * radius, radius};
}

// One decal of the frame (docs/adr/0066-decals.md); must match DecalRecord in illusion/DecalPass.slang.
struct GpuDecalRecord
{
    std::array<Vec4, 3> decalToWorld; // rows of the 3x4 matrix from the unit box to world space
    std::array<Vec4, 3> worldToDecal; // rows of its inverse
    Vec4 color;
    Vec4 fades;              // x: cos(angleFadeStart), y: cos(angleFadeEnd), z: depthFade, w: drawDistance
    Vec4 state;              // x: age, y: life fraction, z: fade weight, w: opacity
    std::array<u32, 4> info; // x: receiver layers, y: material, z: variant
};
static_assert(sizeof(GpuDecalRecord) == 160);

// Must match DecalPush in illusion/DecalPass.slang.
struct DecalPush
{
    u32 firstDecal;
    std::array<u32, 3> padding;
};

// The unit box of a decal draw (illusion/DecalPass.slang): 12 triangles from SV_VertexID.
constexpr u32 kDecalBoxVertices = 36;

// Decals in a frame above which they are culled on the Job System.
constexpr u32 kParallelDecals = 256;

// A visible decal of the frame.
struct DecalItem
{
    GpuDecalRecord record;
    const RenderResources::GpuMaterial* material;
    DecalChannels channels;
    i32 sortOrder;
    u32 pooled; // 1 for a decal of RenderView::decals: drawn after the Decal Components of its sort order
    u64 order;  // Entity index, or spawn sequence when pooled: the draw order among equals
    f32 distanceSquared;
};

// What a Decal Component and a pooled decal give the renderer.
struct DecalSource
{
    Mat4 placement; // world placement of the box centre, without size
    Vec3 size;
    Vec4 color;
    f32 opacity;
    f32 angleFadeStart;
    f32 angleFadeEnd;
    f32 depthFade;
    f32 drawDistance;
    u32 receiverLayers;
    u32 variant;
    Vec3 life; // age, life fraction, fade weight
};

// Bit 0: visible to the camera; bit 1 + v: casts a shadow into shadow view v.
constexpr u32 kCameraPass = 1;
static_assert(kShadowViews + 1 <= 32);

// The bits of the six cube faces of shadowed point light @p light.
constexpr u32 pointPasses(u32 light) noexcept
{
    return ((1u << kPointShadowFaces) - 1u) << (1u + kMaxShadowCascades + light * kPointShadowFaces);
}

// DrawItem::skinned of an instance drawn from the shared vertex pool.
constexpr u32 kRigid = ~0u;

// DrawItem::pointLevels.
constexpr u32 kPointFading = 0x80;
static_assert(kMaxSubmeshLods < kPointFading);

struct DrawItem
{
    GpuInstance instance; // computed by the (parallel) culling jobs
    const RenderResources::GpuMesh* mesh;
    const RenderResources::GpuMaterial* material;
    u32 submesh;
    u32 lod; // level of detail (0: full detail), chosen from the camera for every pass
    u32 passes;
    // Drawn with dithering while it cross-fades between two levels (instance.extra[3], see kLodFadeActive).
    [[nodiscard]] bool fading() const noexcept { return (instance.extra[3] & kLodFadeActive) != 0; }
    f32 distanceSquared;
    Sphere bounds; // world space
    // First vertex of its range in the skinned vertex buffers (ADR 0059), or kRigid.
    u32 skinned = kRigid;
    [[nodiscard]] bool isSkinned() const noexcept { return skinned != kRigid; }
    // Per shadowed point light: the level its map draws, with kPointFading while that cross-fades too.
    std::array<u8, kMaxShadowedPointLights> pointLevels{};

    // The level of detail in a shadow view, and whether it cross-fades there.
    [[nodiscard]] u32 lodIn(u32 shadowView) const noexcept
    {
        return shadowView < kMaxShadowCascades
                   ? lod
                   : pointLevels[(shadowView - kMaxShadowCascades) / kPointShadowFaces] & ~kPointFading;
    }
    [[nodiscard]] bool fadingIn(u32 shadowView) const noexcept
    {
        return shadowView < kMaxShadowCascades
                   ? fading()
                   : (pointLevels[(shadowView - kMaxShadowCascades) / kPointShadowFaces] & kPointFading) != 0;
    }

    // The index range this item draws outside the shadow views.
    [[nodiscard]] SubmeshLod range() const noexcept { return mesh->submeshes[submesh].level(lod); }
};

struct ForwardPush
{
    u32 instanceOffset;
    u32 flags;          // kForward*
    u32 previousVertex; // kForwardSkinned: first vertex of the instance in the previous-position buffer
    u32 padding;
};

constexpr u32 kForwardAmbientOcclusion = 1;
constexpr u32 kForwardFog = 2;
constexpr u32 kForwardSkinned = 4;
constexpr u32 kForwardBackFaceMask = 8; // SceneRendererDesc::backFaceMask, on one-sided surfaces

// Must match SkinningPush in Skinning.slang.
struct SkinningPush
{
    u32 sourceVertex;
    u32 skinVertex;
    u32 vertexCount;
    u32 targetVertex;
    u32 matrices; // in rows (Vec4), three per joint
    u32 previousMatrices;
    u32 jointCount;
    u32 padding;
};

// A buffer bound as a storage buffer through windows, because one binding may cover at most
// GpuInfo::maxStorageBufferRange bytes: window k starts at element k * stride (an offset aligned for storage
// buffers) and covers up to `size` elements. Windows overlap, so a range of up to span() elements that starts
// at element `first` lies within window(first).
struct StorageWindows
{
    u64 size = 0;   // elements
    u64 stride = 1; // elements

    // The smallest number of elements of @p elementBytes whose byte size is a multiple of @p alignment.
    [[nodiscard]] static u64 alignedElements(u64 elementBytes, u64 alignment) noexcept
    {
        return alignment / std::gcd(elementBytes, alignment);
    }

    StorageWindows() = default;
    // @p unit: window starts are multiples of it (see alignedElements()).
    StorageWindows(u64 elementBytes, u64 unit, u64 maxRange) noexcept
        : size(maxRange / elementBytes)
        , stride(std::max(unit, size / 4 / unit * unit))
    {
    }

    [[nodiscard]] u64 span() const noexcept { return size > stride ? size - stride : 0; }
    [[nodiscard]] u32 window(u64 first) const noexcept { return static_cast<u32>(first / stride); }
    // The first element of window @p index.
    [[nodiscard]] u64 start(u32 index) const noexcept { return index * stride; }
    // The bytes window @p index binds of a buffer of @p bufferBytes holding elements of @p elementBytes.
    [[nodiscard]] nvrhi::BufferRange range(u32 index, u64 elementBytes, u64 bufferBytes) const noexcept
    {
        const u64 offset = start(index) * elementBytes;
        return {offset, std::min(size * elementBytes, bufferBytes - offset)};
    }
};

constexpr u32 kSkinningGroupSize = 64;
static_assert(offsetof(Vertex, normal) == 12 && offsetof(Vertex, tangent) == 24 && offsetof(Vertex, uv) == 40,
              "Skinning.slang reads and writes this layout");

// What the shadow filter of ShadowReceiver.slang reads around a receiver, which must match it: the largest
// blocker search as a fraction of a cascade, where a cascade starts to blend into the next one, and the
// border of a point light's cube face.
constexpr f32 kMaxShadowFilter = 0.05f;
constexpr f32 kCascadeBlendStart = 0.9f;
constexpr f32 kPointShadowBorder = 1.0f / 32.0f;
constexpr f32 kFogNear = 0.1f; // of the near plane

// Frames a caster must not change before its shadow is cached.
constexpr u32 kStillFrames = 8;
constexpr u32 kNotStill = ~0u;
constexpr u32 kMinCachedResolution = 64;
// Cached casters choose their level of detail by its error in texels of the cascade, not by the camera, which
// would change it as the camera moves. The receivers' normal bias hides this much.
constexpr f32 kCachedLodTexels = 0.5f;

struct ShadowPush
{
    u32 instanceOffset;
    u32 cascade; // shadow view
};

// The pipelines a SceneRenderer builds for each material shader (ADR 0063), on first use.
enum class MaterialPipeline : u8
{
    Prepass,           // depth, motion vectors and Entity ids, bound material resources
    PrepassBindless,   // the same for the opaque surfaces of multi-draws (the forward bindless vertex shader)
    Forward,           // lit colour, bound material resources
    ForwardBindless,   // lit colour of multi-draws, materials from the material table
    Shadow,            // a cascade of the directional light's shadow map
    PointShadow,       // a cube face of a point light's shadow map (reversed depth)
    EntityIds,         // Entity ids of blended surfaces
    Wireframe,         // the wireframe overlay
    WireframeBindless, // the wireframe overlay of multi-draws
    Decal,             // decal boxes into the decal buffer (decal shaders only)
    DecalEmission,     // decal boxes adding their emission to the HDR colour (decal shaders only)
};
constexpr u32 kMaterialPipelineKinds = 11;

// The fragment stage of a material pipeline: the engine's (the prepass without alpha test, the wireframe, or
// none for shadow casters) or the material shader's variant for an alpha mode.
enum class MaterialFragment : u8
{
    Engine,
    Opaque,
    Mask,
    Blend,
};
constexpr u32 kMaterialFragments = 4;
constexpr u32 kMaterialPipelines = kMaterialPipelineKinds * kMaterialFragments * 2; // also by two-sidedness

[[nodiscard]] constexpr MaterialFragment materialFragment(AlphaMode mode) noexcept
{
    return mode == AlphaMode::Mask    ? MaterialFragment::Mask
           : mode == AlphaMode::Blend ? MaterialFragment::Blend
                                      : MaterialFragment::Opaque;
}

// GGX samples per texel of a reflection probe's prefilter.
constexpr u32 kProbePrefilterSamples = 64;
constexpr nvrhi::Format kDepthFormat = nvrhi::Format::D32;
constexpr nvrhi::Format kHdrFormat = nvrhi::Format::RGBA16_FLOAT;
constexpr nvrhi::Format kMotionFormat = nvrhi::Format::RG16_FLOAT;
constexpr nvrhi::Format kReceiverMaskFormat = nvrhi::Format::R8_UINT;
// The decal buffer: premultiplied base colour, world normal and occlusion-roughness-metallic, each with the
// weight the surface keeps in alpha.
constexpr std::array<nvrhi::Format, 3> kDecalBufferFormats{
    nvrhi::Format::SRGBA8_UNORM, nvrhi::Format::RGBA8_UNORM, nvrhi::Format::RGBA8_UNORM};

nvrhi::ShaderHandle createShader(nvrhi::IDevice* device, nvrhi::ShaderType type,
                                 std::span<const std::byte> code, const char* name)
{
    return device->createShader(nvrhi::ShaderDesc().setShaderType(type).setDebugName(name), code.data(),
                                code.size());
}

} // namespace

RenderView RenderView::fromCamera(const Transform& transform, const Camera& camera, f32 aspect) noexcept
{
    Transform unscaled = transform;
    unscaled.scale = Vec3(1.0f);
    RenderView view;
    view.view = glm::inverse(unscaled.matrix());
    view.projection =
        camera.projection == CameraProjection::Orthographic
            ? orthographicReversedZ(-camera.orthoHeight * aspect * 0.5f, camera.orthoHeight * aspect * 0.5f,
                                    -camera.orthoHeight * 0.5f, camera.orthoHeight * 0.5f, camera.nearPlane,
                                    std::max(camera.farPlane, camera.nearPlane + 0.001f))
            : perspectiveReversedZ(camera.fovY, aspect, camera.nearPlane);
    view.position = transform.position;
    view.exposure = camera.exposure;
    view.lens = thinLensOf(camera);
    view.shutterAngle = camera.shutterAngle;
    return view;
}

Entity findMainCamera(World& world)
{
    Entity best;
    i32 priority = 0;
    world.query<const Transform, const Camera>().without<Inactive>().each(
        [&](Entity entity, const Transform&, const Camera& camera) {
            if (best.isNull() || camera.priority > priority ||
                (camera.priority == priority && entity.index < best.index))
            {
                best = entity;
                priority = camera.priority;
            }
        });
    return best;
}

struct SceneRenderer::Impl
{
    RenderDevice* renderDevice = nullptr;
    nvrhi::IDevice* device = nullptr;
    RenderResources* resources = nullptr;
    SceneRendererDesc desc;

    nvrhi::ShaderHandle shadowClearShader;
    nvrhi::ShaderHandle skyboxVertexShader;
    nvrhi::ShaderHandle skyboxFragmentShader;
    // The engine's fragment shaders that run with a material shader's vertex shader (MaterialPrepass.slang).
    nvrhi::ShaderHandle prepassShader; // opaque surfaces that do not cross-fade, with Entity ids if enabled
    nvrhi::ShaderHandle wireframeShader;
    bool wireframeSupported = false;
    bool wireframe = false;
    // Bindless rendering (material table + texture descriptor array, multi-draw indirect).
    bool multiDrawIndirect = false;
    // Pipelines of each material shader by MaterialPipeline, MaterialFragment and two-sidedness, indexed by
    // shader slot; made again when the shader's revision changes (hot reload, a reused slot).
    struct ShaderPipelines
    {
        u64 revision = 0;
        std::array<nvrhi::GraphicsPipelineHandle, kMaterialPipelines> pipelines{};
        std::array<bool, kMaterialPipelines> failed{}; // logged once, then skipped
    };
    std::vector<ShaderPipelines> shaderPipelines;
    nvrhi::FramebufferInfo colorInfo;
    nvrhi::FramebufferInfo prepassInfo;
    nvrhi::FramebufferInfo idInfo;
    nvrhi::FramebufferInfo shadowInfo;
    nvrhi::FramebufferInfo decalInfo; // the decal buffer
    nvrhi::FramebufferInfo hdrInfo;   // HDR colour without depth (decal emission)
    // The pipeline of material shader slot @p shader (the standard shader's for a released slot), built on
    // first use; nullptr when it cannot be built (the draw is skipped).
    nvrhi::IGraphicsPipeline* materialPipeline(u32 shader, MaterialPipeline kind, MaterialFragment fragment,
                                               bool doubleSided);
    nvrhi::GraphicsPipelineHandle buildMaterialPipeline(const RenderResources::GpuShader& shader,
                                                        MaterialPipeline kind, MaterialFragment fragment,
                                                        bool doubleSided) const;
    // The pipeline of the decal shader @p shader for ShaderPass::Decal or ShaderPass::DecalEmission.
    nvrhi::GraphicsPipelineHandle buildDecalPipeline(const RenderResources::GpuShader& shader,
                                                     ShaderPass pass) const;

    // Pipelines built ahead on background jobs (SceneRendererDesc::backgroundPipelines, ADR 0071), per key
    // shader slot * kWarmKeys + alpha mode * 2 + two-sidedness. Surfaces whose key is not warm are not drawn,
    // so no frame waits for a pipeline compile.
    enum class Warmth : u8
    {
        Cold,
        Building,
        Warm,
    };
    struct PipelineWarmup
    {
        const Impl* impl = nullptr;
        u32 shader = 0;
        AlphaMode mode = AlphaMode::Opaque;
        bool doubleSided = false;
        RenderResources::GpuShader gpu; // a copy: the job must not read the shader table
        u32 generation = 0;
        std::array<bool, kMaterialPipelines> wanted{};
        std::array<nvrhi::GraphicsPipelineHandle, kMaterialPipelines> built{};
        JobCounter done;
    };
    static constexpr u32 kWarmKeys = 6;
    std::vector<Warmth> warmth;
    std::vector<u64> warmthRevision; // per shader slot
    std::vector<std::unique_ptr<PipelineWarmup>> warmups;
    JobSystem* warmupJobs = nullptr;
    u32 warmGeneration = 0; // changes when cached pipelines are dropped (shadow settings)
    [[nodiscard]] static u32 warmKey(u32 shader, AlphaMode mode, bool doubleSided) noexcept
    {
        return shader * kWarmKeys + static_cast<u32>(mode) * 2u + (doubleSided ? 1u : 0u);
    }
    [[nodiscard]] static usize pipelineIndex(MaterialPipeline kind, MaterialFragment fragment,
                                             bool doubleSided) noexcept
    {
        return (static_cast<usize>(kind) * kMaterialFragments + static_cast<usize>(fragment)) * 2 +
               (doubleSided ? 1u : 0u);
    }
    // The shader slot materialPipeline() draws a surface of @p shader with (not a decal kind).
    [[nodiscard]] u32 surfaceShader(u32 shader) const noexcept;
    // The set that a surface of @p material binds with the pipelines of materialPipeline(). Surfaces of a
    // decal shader draw with the error shader, whose binding layout the decal's own set may not have.
    [[nodiscard]] nvrhi::IBindingSet*
    surfaceBindingSet(const RenderResources::GpuMaterial& material) const noexcept
    {
        return material.decal ? resources->defaultBindingSet(resources->errorShader())
                              : material.bindingSet.Get();
    }
    // Calls @p visit(kind, fragment, doubleSided) for the pipelines every frame draws a surface with.
    template <class F>
    void forEachSurfacePipeline(AlphaMode mode, bool doubleSided, F&& visit) const;
    // Starts the warm-ups of the materials of @p world's renderers that are cold, finishes those that are
    // done. Main thread, before culling.
    void updateWarmups(World& world, JobSystem* jobs);
    // Waits for the warm-ups in flight (they read the renderer's settings); updateWarmups() installs them.
    void waitWarmups();
    // Forgets the warm-ups: their pipelines are not installed and every surface warms up again.
    void resetWarmups()
    {
        ++warmGeneration;
        std::fill(warmth.begin(), warmth.end(), Warmth::Cold);
    }
    [[nodiscard]] bool surfaceWarm(const RenderResources::GpuMaterial& material) const noexcept
    {
        if (!desc.backgroundPipelines)
        {
            return true;
        }
        const u32 key = warmKey(surfaceShader(material.shader), material.alphaMode, material.doubleSided);
        return key < warmth.size() && warmth[key] == Warmth::Warm;
    }
    u32 resourceGeneration = ~0u;
    nvrhi::GraphicsPipelineHandle skyboxPipeline;
    nvrhi::GraphicsPipelineHandle shadowClearPipeline;
    nvrhi::SamplerHandle clampSampler;
    nvrhi::SamplerHandle shadowSampler;
    nvrhi::InputLayoutHandle inputLayout; // Vertex in slot 0, the vertex colours in slot 1
    nvrhi::BindingLayoutHandle viewLayout;
    nvrhi::BindingLayoutHandle shadowLayout;
    nvrhi::BufferHandle viewConstants;
    nvrhi::BufferHandle instanceBuffer;
    u32 instanceCapacity = 0;
    // View binding sets by environment index (0 = no sky) in the low 32 bits and the window of the
    // previous positions they bind (previousWindows) in the high ones; rebuilt when the instance buffer or
    // the shadow map changes.
    std::unordered_map<u64, nvrhi::BindingSetHandle> viewSets;
    nvrhi::BindingSetHandle shadowSet;

    // Shadow map: one array layer per cascade (a 1x1 placeholder while shadows are off).
    nvrhi::TextureHandle shadowMap;
    std::array<nvrhi::FramebufferHandle, kMaxShadowCascades> shadowFramebuffers{};
    bool shadowResourcesDirty = true;
    ShadowCascades cascades;
    // Cached cascades (ADR 0075): the casters that did not change for kStillFrames frames, drawn into a map
    // per cascade that scrolls with the camera. A frame copies the cascade out of it and draws the moving
    // casters on top.
    struct StillCaster
    {
        GpuInstance instance;
        MeshHandle mesh;
        MaterialHandle material;
        u32 submesh = 0;
        f32 scale = 1.0f;   // of its bounds in the world
        f32 lodBias = 1.0f; // RenderMesh::lodBias
        Sphere bounds;
        u64 seen = 0;       // casterFrame of the last frame it was still in
        bool drawn = false; // in the caches that are valid
    };
    std::vector<StillCaster> stillCasters; // the first stillCount are used
    std::atomic<u32> stillCount{0};
    u64 casterFrame = 0; // counts rendered frames; unlike motionFrame, a camera cut does not restart it
    bool shadowCaching = false; // this frame draws the cascades from the caches
    std::array<ShadowCascadeCache, kMaxShadowCascades> shadowCaches;
    ShadowDirectionTracker shadowDirections;
    // The light direction each cascade was fitted for, and its size in the last frame.
    std::array<Vec3, kMaxShadowCascades> cascadeDirections{};
    std::array<f32, kMaxShadowCascades> cascadeSizes{};
    nvrhi::TextureHandle shadowCacheMap; // a layer per cascade; none while caching is off
    std::array<nvrhi::FramebufferHandle, kMaxShadowCascades> shadowCacheFramebuffers{};
    nvrhi::BufferHandle shadowCacheConstants; // the view constants with a cache's tile matrices as cascades
    nvrhi::BindingSetHandle shadowCacheSet;
    std::array<bool, kMaxShadowCascades>
        cascadeCopied{}; // the cascade's layer still equals its cache's window
    struct ShadowCacheDraw
    {
        ShadowCachePiece piece;
        u32 cascade = 0;
        bool clear = false; // draws the piece again; otherwise adds casters to it
        u32 begin = 0;      // range of shadowCacheOrder
        u32 end = 0;
    };
    std::vector<ShadowCacheDraw> shadowCacheDraws;
    usize shadowCacheItems = 0;        // items of the frame before those of the caches
    std::vector<u32> shadowCacheOrder; // items of the draws
    // Of each still caster in the cascade being gathered: its item and the texels it covers.
    std::vector<u32> stillItems;
    std::vector<ShadowTexelRect> stillCovers;
    // Point light shadows (ADR 0051): six layers (cube faces) per slot, reversed depth (a 1x1 placeholder
    // while point shadows are off).
    nvrhi::TextureHandle pointShadowMap;
    std::array<nvrhi::FramebufferHandle, kPointShadowViews> pointShadowFramebuffers{};
    u32 pointShadowSlots = 0;         // slots the map has room for
    bool pointShadowsCleared = false; // the new map has been cleared once (it is bound before it is drawn)
    // Point lights with castShadows gathered this frame (at most kMaxLocalLights), and the chosen ones.
    struct PointShadowCandidate
    {
        u32 light; // index in localLights
        f32 priority;
        Vec3 position;
        f32 range;
        f32 nearPlane;
        f32 bias;
        f32 sourceRadius;
    };
    std::array<PointShadowCandidate, kMaxLocalLights> pointCandidates{};
    u32 pointCandidateCount = 0;
    std::array<PointShadowCandidate, kMaxShadowedPointLights> pointShadows{};
    u32 pointShadowCount = 0;
    std::array<Frustum, kPointShadowViews> pointFaceFrusta{};
    // The casters each cascade and each shadowed point light need for this view, and how far beyond a
    // cascade's volume its filter reads (ADR 0075).
    std::array<ShadowCasterVolume, kMaxShadowCascades> cascadeCasters{};
    std::array<f32, kMaxShadowCascades> cascadeCasterMargin{};
    std::array<ShadowCasterVolume, kMaxShadowedPointLights> pointCasters{};
    // The point and spot lights of the frame that reach into the view, their bounding spheres and their
    // clustered lists (ADR 0072); the buffers hold kMaxLocalLights lights and the largest grid.
    std::vector<GpuLocalLight> localLights;
    std::vector<Sphere> localLightBounds;
    LightClusterBuilder lightClusters{kMaxLocalLights};
    nvrhi::BufferHandle localLightBuffer;
    nvrhi::BufferHandle lightGridBuffer;
    // Screen-space reflections (ADR 0072): a copy of the depth after the prepass, made at render size while
    // reflections or contact shadows (ADR 0073) are on or water is in view, and the HDR colour of the last
    // frame, made while reflections are on. For water (ADR 0078) the colour is replaced by this frame's
    // before the blended surfaces are drawn. 1x1 placeholders are bound otherwise.
    nvrhi::TextureHandle reflectionDepth;
    nvrhi::TextureHandle previousColor;
    nvrhi::TextureHandle reflectionPlaceholderDepth;
    nvrhi::TextureHandle reflectionPlaceholderColor;
    bool reflectionPlaceholdersCleared = false;
    bool previousColorValid = false; // previousColor holds the last frame of this view
    void ensureReflectionTargets(bool colorCopy, bool depthCopy);
    u32 contactShadowLights = 0; // lights of the frame that march contact shadows

    // Reflection probes (docs/adr/0073-reflection-and-irradiance-probes.md): the slots' prefiltered cube
    // maps, made when the first probe is seen (a black 1x1 placeholder before), and this view's records.
    ReflectionProbeScheduler probeScheduler;
    std::vector<GpuReflectionProbe> probeRecords; // kMaxVisibleReflectionProbes
    u32 probeRecordCount = 0;
    nvrhi::TextureHandle probeCubes;
    bool probeCubesCleared = false;
    nvrhi::BufferHandle probeBuffer;
    u32 probeMips = 1;
    bool probeResourcesFailed = false; // logged once, then probes are skipped
    // A capture renderer draws the six views of a capture and stops after shading; captureView marks it.
    bool captureView = false;
    // Writes of each volatile constant buffer that may be in flight at once: a capture renderer draws six
    // views per frame.
    u32 constantVersions = 16;
    std::unique_ptr<SceneRenderer> captureRenderer;
    nvrhi::TextureHandle captureTarget; // its output target (unused)
    nvrhi::TextureHandle captureCube;   // the capture with its full mip chain, the prefilter's source
    EnvironmentBaker probeBaker;
    nvrhi::BindingSetHandle captureFaceSet;
    nvrhi::ITexture* captureFaceSource = nullptr; // the capture renderer's HDR target captureFaceSet reads
    std::vector<nvrhi::BindingSetHandle> captureDownsampleSets;
    std::vector<std::vector<nvrhi::BindingSetHandle>>
        probePrefilterSets; // per slot, made on its first capture
    // Fills the fields create() takes and creates the GPU objects; false (logged) on failure.
    bool setup(RenderDevice& device, RenderResources& resources, const SceneRendererDesc& settings);
    // The capture renderer, made with its owner (creating a renderer uploads, which cannot happen while a
    // frame is recorded).
    bool createCaptureRenderer();
    bool ensureProbeResources();
    void gatherReflectionProbes(World& world, const RenderView& view);
    void uploadReflectionProbes(nvrhi::ICommandList* commandList);
    void captureReflectionProbes(nvrhi::ICommandList* commandList, World& world, const RenderView& view,
                                 JobSystem* jobs);
    // Irradiance volumes (docs/adr/0073-reflection-and-irradiance-probes.md): the resident volumes' atlases,
    // made when the first volume with data is seen (zero 1x1 placeholders before), and this view's records.
    IrradianceVolumeSet volumeSet;
    std::vector<GpuIrradianceVolume> volumeRecords; // IrradianceVolumeSet::kMaxVolumes
    u32 volumeRecordCount = 0;
    nvrhi::TextureHandle volumeSh;
    nvrhi::TextureHandle volumeDistance;
    nvrhi::BufferHandle volumeBuffer;
    bool volumePlaceholdersCleared = false;
    bool volumeResourcesFailed = false; // logged once, then volumes are skipped
    void updateIrradianceVolumes(World& world, nvrhi::ICommandList* commandList);
    // With ReflectionProbeSettings::capturesSeeProbes, the owner whose probes a capture renderer samples.
    const Impl* probeSource = nullptr;
    std::vector<u32> probeOrder; // scratch of the records written from probeSource
    bool probeUploadWarned = false;

    // Render-size targets: HDR colour and depth, with the forward and prepass framebuffers.
    nvrhi::TextureHandle hdr;
    nvrhi::TextureHandle depth;
    nvrhi::TextureHandle ids;
    nvrhi::TextureHandle idDepth;
    nvrhi::FramebufferHandle idFramebuffer;
    nvrhi::TextureHandle motion; // screen-space motion vectors written by the prepass
    nvrhi::FramebufferHandle sceneFramebuffer;
    nvrhi::FramebufferHandle prepassFramebuffer;
    // Decals (ADR 0066): the receiver mask the prepass writes (with SceneRendererDesc::decals), the decal
    // buffer made on the first frame with a decal that writes it, and what their passes bind.
    nvrhi::TextureHandle receiverMask;
    std::array<nvrhi::TextureHandle, 3> decalBuffer{};
    nvrhi::FramebufferHandle decalFramebuffer;
    nvrhi::FramebufferHandle hdrFramebuffer;
    nvrhi::TextureHandle decalPlaceholder; // bound in place of the decal buffer before it exists
    bool decalPlaceholderCleared = false;
    nvrhi::BindingLayoutHandle decalLayout;
    nvrhi::BindingSetHandle decalSet; // made again when the targets change
    nvrhi::BufferHandle decalRecords; // kMaxVisibleDecals records
    // Per-frame scratch: every Decal's item, the visible ones in draw order and their records.
    std::vector<DecalItem> decalItems;
    std::vector<u32> decalOrder;
    std::vector<GpuDecalRecord> decalRecordData;
    u32 decalCount = 0;
    bool decalBufferPass = false; // a visible decal writes the decal buffer this frame
    bool decalEmissionPass = false;
    void gatherDecals(World& world, const RenderView& view, JobSystem* jobs);
    void ensureDecalBuffer();
    nvrhi::IBindingSet* decalSetFor();
    // Output framebuffers by target texture (tonemapping writes the caller's target).
    std::unordered_map<nvrhi::ITexture*, nvrhi::FramebufferHandle> framebuffers;
    // Render-size targets replaced by a resize, kept until the GPU has finished the frames that used them:
    // clears do not keep their textures alive in NVRHI's command lists.
    struct RetiredTargets
    {
        std::array<nvrhi::TextureHandle, 11> textures;
        nvrhi::EventQueryHandle done;
    };
    std::vector<RetiredTargets> retired;

    PostProcessor post;
    bool postDirty = true;
    GpuCulling culling;
    ParticleRenderer particles;
    GrassRenderer grass;
    VolumetricFogRenderer fog;
    std::vector<GpuCulling::Candidate> cullCandidates;
    std::vector<GpuCulling::Batch> cullBatches;
    std::vector<u32> batchStarts; // first camera-order index of each opaque batch
    std::vector<u32> blendedSlots;
    u32 frameIndex = 0;
    // Frames and seconds of the view's clock: they advance only with RenderView::deltaSeconds, so that
    // drawing the same instant again (a paused game waiting for a load) keeps film grain and twinkling stars
    // as they were.
    u32 noiseFrame = 0;
    f64 viewSeconds = 0.0;
    void advanceClock(const RenderView& view) noexcept;
    Mat4 previousViewProjection{1.0f};
    bool historyValid = false;       // TAA history holds a valid image
    bool cameraHistoryValid = false; // previousViewProjection holds the last frame's camera

    // Per-frame scratch, kept across frames so steady state does not allocate.
    std::vector<DrawItem> items;
    std::vector<u32> cameraOrder;
    // A resolved TerrainTile of this frame and the Terrain it belongs to (ADR 0074).
    struct TerrainDrawTile
    {
        Entity terrainEntity;
        const Terrain* terrain = nullptr;
        Entity entity;
        Vec3 corner{0.0f};
        const TerrainTileData* data = nullptr;
        const RenderResources::GpuMaterial* material = nullptr;
    };
    std::vector<TerrainDrawTile> terrainTiles;
    std::vector<TerrainSelectionTile> terrainSelection;
    std::vector<TerrainNode> terrainNodes;
    // Appends the DrawItems of the terrain nodes the view draws from slot @p first; returns how many.
    u32 cullTerrain(World& world, const RenderView& view, const Frustum& frustum,
                    std::span<const Frustum, kShadowViews> shadowFrusta, u32 first);
    // Appends one DrawItem of its Terrain's overview per streamed tile that is not drawn, from slot @p first;
    // returns how many.
    u32 cullTerrainOverviews(World& world, const RenderView& view, const Frustum& frustum,
                             std::span<const Frustum, kShadowViews> shadowFrusta, u32 shadowViews, u32 first);
    // Appends the DrawItem of a terrain node to slot @p slot.
    void addTerrainNode(const RenderView& view, const Terrain& terrain, Entity entity, const Vec3& corner,
                        f32 tileSize, const TerrainTileData& data,
                        const RenderResources::GpuMaterial& material, const TerrainNode& node, u32 slot);
    std::array<std::vector<u32>, kShadowViews> shadowOrders; // casters per shadow view
    std::vector<GpuInstance> instances;
    // Per-view, dense by Entity index. No World mutation while drawing (ADR 0040).
    // Renderer-owned history keeps simultaneous views independent (ADR 0040).
    struct MotionEntry
    {
        Mat4 matrix{1.0f};
        u64 frame = 0;
        u32 generation = 0;
        // Level of detail drawn last frame; while `fade` < 1 it cross-fades in from `previousLod`.
        u32 lod = 0;
        u32 previousLod = 0;
        f32 fade = 1.0f;
        // As a shadow caster (ADR 0075): what it drew in frame `casterFrame`, how long that has not changed,
        // and its place in stillCasters.
        u64 casterKey = 0;
        u64 casterFrame = 0;
        u32 stillFrames = 0;
        u32 stillSlot = kNotStill;
    };
    std::vector<MotionEntry> motionHistory;
    u64 motionFrame = 0;
    const World* motionWorld = nullptr;
    RenderViewTargets targets;
    RenderDebugView debugView = RenderDebugView::Lit;
    RenderStats stats;
    struct Timers
    {
        // 6 and 7: the decal and decal emission passes; 8: depth of field; 9: post after it (4 is before it);
        // 10: motion blur.
        std::array<nvrhi::TimerQueryHandle, 11> passes;
        u64 sequence = 0;
    };
    std::array<Timers, 3> timerRing{};
    RenderGpuTimings timings;
    u64 timerSequence = 0;
    u64 resolvedTimer = 0;
    void pollTimers();

    // GPU skinning (ADR 0059): every skinned instance drawn this frame gets a range of vertices in the
    // skinned vertex buffers, kept while its pose lasts; the pass writes the posed vertices there.
    nvrhi::BindingLayoutHandle skinningLayout;
    nvrhi::ComputePipelineHandle skinningPipeline;
    // Binding sets by the windows they bind of the vertex pool, skin pool, skin matrices and skinned
    // buffers (SkinningWindows); dropped when a buffer they bind changes.
    using SkinningWindows = std::array<u32, 4>;
    struct SkinningSet
    {
        SkinningWindows windows{};
        nvrhi::BindingSetHandle set;
    };
    std::vector<SkinningSet> skinningSets;
    StorageWindows sourceWindows;   // vertex pool, Vertex
    StorageWindows skinWindows;     // skin pool, SkinVertex
    StorageWindows matrixWindows;   // skin matrices, rows (Vec4)
    StorageWindows targetWindows;   // skinned vertices (Vertex) and previous positions (Vec4) alike
    StorageWindows previousWindows; // previous positions read by the vertex shaders, Vec4
    u32 skinningChunk = 0;          // most vertices of one dispatch, so that each binding stays in a window
    bool skinningSetDirty = true;
    u32 skinningGeneration = ~0u;          // RenderResources::generation() the set was made for
    nvrhi::BufferHandle skinnedVertices;   // Vertex layout: a vertex buffer and a raw UAV
    nvrhi::BufferHandle previousPositions; // Vec4 per skinned vertex, under the previous frame's pose
    nvrhi::BufferHandle skinMatrixBuffer;  // this frame's skin matrices, current then previous per instance
    u32 skinnedCapacity = 0;               // vertices
    u32 skinMatrixCapacity = 0;            // SkinMatrix entries
    RangeAllocator skinnedRanges;
    struct SkinnedEntry
    {
        u32 generation = 0;
        u32 offset = 0;
        u32 count = 0; // 0: no range
        u64 seen = 0;  // skinningFrame of the last cull that found its pose
    };
    std::vector<SkinnedEntry> skinnedEntries; // by Entity index
    std::vector<u32> skinnedActive;           // Entity indices with a range
    std::vector<SkinningPush> skinningDispatches;
    std::vector<SkinMatrix> skinMatrices;
    u64 skinningFrame = 0;
    u32 acquireSkinned(Entity entity, u32 vertexCount);
    void releaseUnposed();
    void ensureSkinnedCapacity(u32 vertices);
    void setStorageLimits(const GpuInfo& gpu);
    // Whether an instance of @p vertices and @p joints can be skinned and drawn within the storage windows.
    [[nodiscard]] bool canSkin(u32 vertices, u32 joints) const noexcept
    {
        return vertices <= previousWindows.span() && static_cast<u64>(joints) * 6 <= matrixWindows.span();
    }
    nvrhi::IBindingSet* skinningSetFor(const SkinningWindows& windows);
    void skin(nvrhi::ICommandList* commandList);
    [[nodiscard]] nvrhi::VertexBufferBinding vertexBinding(const DrawItem& item) const noexcept
    {
        return item.isSkinned() ? nvrhi::VertexBufferBinding()
                                      .setBuffer(skinnedVertices)
                                      .setSlot(0)
                                      .setOffset(static_cast<u64>(item.skinned) * sizeof(Vertex))
                                : nvrhi::VertexBufferBinding().setBuffer(resources->vertexPool()).setSlot(0);
    }
    // The vertex colours of an item, read with the same vertex index as vertexBinding().
    [[nodiscard]] nvrhi::VertexBufferBinding colorBinding(const DrawItem& item) const noexcept
    {
        return nvrhi::VertexBufferBinding()
            .setBuffer(resources->colorPool())
            .setSlot(1)
            .setOffset(item.isSkinned() ? static_cast<u64>(item.mesh->vertexOffset) * sizeof(u32) : 0u);
    }
    // The vertex offset of an item's draw: skinned ranges are bound at their offset (see vertexBinding()).
    [[nodiscard]] static u32 baseVertex(const DrawItem& item) noexcept
    {
        return item.isSkinned() ? 0u : item.mesh->vertexOffset;
    }

    bool initialize();
    bool updateShadowResources();
    nvrhi::IFramebuffer* outputFramebufferFor(nvrhi::ITexture* color);
    void ensureInstanceCapacity(u32 count);
    void cull(World& world, const RenderView& view, f32 viewportHeight, JobSystem* jobs);
    i32 gatherLights(World& world, const RenderView& view, const ContactShadowSettings& contact,
                     GpuViewConstants& constants, f32& angularDiameter, const SkyAtmosphere* atmosphere,
                     const SkyAtmosphereState& sky);
    // The environment a SkyAtmosphere draws into, made on first use and redrawn when the sky changes.
    EnvironmentHandle atmosphereEnvironment;
    u32 atmosphereResolution = 0;
    bool atmosphereDrawn = false;
    AtmosphereDesc atmosphereLast;
    void updateAtmosphere(nvrhi::ICommandList* commandList, const SkyAtmosphere& atmosphere,
                          const SkyAtmosphereState& sky);
    ~Impl()
    {
        waitWarmups();
        if (resources != nullptr && atmosphereEnvironment.index != 0)
        {
            resources->releaseEnvironment(atmosphereEnvironment);
        }
    }
    // @p previousWindow: the window of previousWindows the set binds.
    nvrhi::IBindingSet* viewSetFor(EnvironmentHandle environment, u32 previousWindow = 0);
    [[nodiscard]] const RenderResources::GpuMaterial* shadowMaterial(const DrawItem& item) const noexcept;
    void selectPointShadows(const RenderView& view, GpuViewConstants& constants);
    // Fills the caster volumes of the frame's cascades and point lights; `pixelFootprint` as in the view
    // constants.
    void prepareCasterVolumes(const RenderView& view, const GpuViewConstants& constants);
    // `passes` without the shadow views in which the shadow of a caster with these bounds is not seen.
    [[nodiscard]] u32 dropUnseenShadows(u32 passes, const Sphere& bounds) const noexcept;
    // How far outside the volume of a point light's casters one that reaches @p reach from the light may be.
    [[nodiscard]] f32 pointCasterMargin(u32 light, f32 reach) const noexcept;
    // The cube faces of the shadowed point light @p light, as pass bits, that draw a caster whose shadow is
    // seen.
    [[nodiscard]] u32 pointCasterPasses(u32 light, const ShadowCasterBox& box) const noexcept;
    [[nodiscard]] bool shadowViewActive(u32 shadowView) const noexcept
    {
        return shadowView < kMaxShadowCascades
                   ? shadowView < cascades.count
                   : shadowView - kMaxShadowCascades < pointShadowCount * kPointShadowFaces;
    }
    void sortShadowCasters(std::span<u32> order, u32 shadowView) const;
    // The clusters of a caster in a point light's map; none when it is drawn whole.
    [[nodiscard]] std::span<const ShadowClusters::Cluster> pointClusters(const DrawItem& item,
                                                                         u32 shadowView) const noexcept;
    // Tests those clusters against the cube face and the volume of the light's casters.
    [[nodiscard]] ShadowClusterTest pointClusterTest(const DrawItem& item, u32 shadowView) const noexcept;
    // Draws the casters `order` (items), whose instances start at `instanceOffset`, into `framebuffer`
    // through `scissor`, with the matrix of `shadowView` in the view constants of `bindings`. Returns the
    // draw calls.
    u32 drawShadows(nvrhi::ICommandList* commandList, std::span<const u32> order, u32 instanceOffset,
                    u32 shadowView, nvrhi::IFramebuffer* framebuffer, nvrhi::IBindingSet* bindings,
                    const nvrhi::Rect* scissor);
    // Fits the cascades of the frame, through the caches when this frame uses them.
    void placeCascades(const RenderView& view, Vec3 lightDirection);
    // After cull(): lists what the caches draw this frame.
    void gatherShadowCacheDraws();
    void drawShadowCaches(nvrhi::ICommandList* commandList, const GpuViewConstants& constants,
                          u32 instanceOffset);
    void copyCachedCascade(nvrhi::ICommandList* commandList, u32 cascade);
    void forgetStillCasters() noexcept;
};

void SceneRenderer::Impl::pollTimers()
{
    if (!timings.available)
    {
        return;
    }
    for (Timers& frame : timerRing)
    {
        if (frame.sequence == 0)
        {
            continue;
        }
        bool ready = true;
        for (auto& query : frame.passes)
        {
            ready = device->pollTimerQuery(query) && ready;
        }
        if (!ready)
        {
            continue;
        }
        if (frame.sequence > resolvedTimer)
        {
            timings.valid = true;
            timings.shadows = device->getTimerQueryTime(frame.passes[0]) * 1000.0f;
            timings.depth = device->getTimerQueryTime(frame.passes[1]) * 1000.0f;
            timings.ambientOcclusion = device->getTimerQueryTime(frame.passes[2]) * 1000.0f;
            timings.shading = device->getTimerQueryTime(frame.passes[3]) * 1000.0f;
            timings.post =
                (device->getTimerQueryTime(frame.passes[4]) + device->getTimerQueryTime(frame.passes[9])) *
                1000.0f;
            timings.depthOfField = device->getTimerQueryTime(frame.passes[8]) * 1000.0f;
            timings.motionBlur = device->getTimerQueryTime(frame.passes[10]) * 1000.0f;
            timings.skinning = device->getTimerQueryTime(frame.passes[5]) * 1000.0f;
            timings.decals =
                (device->getTimerQueryTime(frame.passes[6]) + device->getTimerQueryTime(frame.passes[7])) *
                1000.0f;
            resolvedTimer = frame.sequence;
        }
        for (auto& query : frame.passes)
        {
            device->resetTimerQuery(query);
        }
        frame.sequence = 0;
    }
}

bool SceneRenderer::Impl::initialize()
{
    const RenderResources::GpuShader* standard = resources->shader(resources->standardShader().index);
    ILL_ASSERT(standard != nullptr, "RenderResources always has the standard shader");
    shadowClearShader =
        createShader(device, nvrhi::ShaderType::Vertex, shaders::shadowClearVertex(), "Shadow clear VS");
    skyboxVertexShader =
        createShader(device, nvrhi::ShaderType::Vertex, shaders::skyboxVertex(), "Skybox VS");
    skyboxFragmentShader =
        createShader(device, nvrhi::ShaderType::Pixel, shaders::skyboxFragment(), "Skybox FS");
    const std::span<const std::byte> prepass =
        desc.decals ? (desc.entityIds ? shaders::prepassIdsMaskFragment() : shaders::prepassMaskFragment())
                    : (desc.entityIds ? shaders::prepassIdsFragment() : shaders::prepassFragment());
    prepassShader = createShader(device, nvrhi::ShaderType::Pixel, prepass, "Prepass FS");
    if (!shadowClearShader || !skyboxVertexShader || !skyboxFragmentShader || !prepassShader)
    {
        return false;
    }
    if (wireframeSupported)
    {
        wireframeShader =
            createShader(device, nvrhi::ShaderType::Pixel, shaders::wireframeFragment(), "Wireframe FS");
        if (!wireframeShader)
        {
            return false;
        }
    }
    clampSampler = device->createSampler(
        nvrhi::SamplerDesc().setAllFilters(true).setAllAddressModes(nvrhi::SamplerAddressMode::Clamp));
    shadowSampler = device->createSampler(nvrhi::SamplerDesc()
                                              .setAllFilters(true)
                                              .setAllAddressModes(nvrhi::SamplerAddressMode::Clamp)
                                              .setReductionType(nvrhi::SamplerReductionType::Comparison));

    const auto attribute = [](const char* name, nvrhi::Format format, usize offset) {
        return nvrhi::VertexAttributeDesc()
            .setName(name)
            .setFormat(format)
            .setOffset(static_cast<u32>(offset))
            .setElementStride(sizeof(Vertex));
    };
    // Every material pass reads the same vertex input (illusion/MaterialVaryings.slang).
    const nvrhi::VertexAttributeDesc attributes[] = {
        attribute("POSITION", nvrhi::Format::RGB32_FLOAT, offsetof(Vertex, position)),
        attribute("NORMAL", nvrhi::Format::RGB32_FLOAT, offsetof(Vertex, normal)),
        attribute("TANGENT", nvrhi::Format::RGBA32_FLOAT, offsetof(Vertex, tangent)),
        attribute("TEXCOORD", nvrhi::Format::RG32_FLOAT, offsetof(Vertex, uv)),
        nvrhi::VertexAttributeDesc()
            .setName("COLOR")
            .setFormat(nvrhi::Format::RGBA8_UNORM)
            .setBufferIndex(1)
            .setElementStride(sizeof(u32)),
    };
    inputLayout = device->createInputLayout(attributes, static_cast<u32>(std::size(attributes)),
                                            standard->vertexShader(ShaderPass::Forward, AlphaMode::Opaque));

    nvrhi::BindingLayoutDesc layout;
    layout.visibility = nvrhi::ShaderType::All;
    layout.registerSpace = 0;
    layout.registerSpaceIsDescriptorSet = true;
    layout.bindings = {
        nvrhi::BindingLayoutItem::VolatileConstantBuffer(0),
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(0),
        nvrhi::BindingLayoutItem::Texture_SRV(1),           // specular cube map
        nvrhi::BindingLayoutItem::Texture_SRV(2),           // BRDF table
        nvrhi::BindingLayoutItem::Texture_SRV(3),           // background cube map
        nvrhi::BindingLayoutItem::Texture_SRV(4),           // shadow map
        nvrhi::BindingLayoutItem::Texture_SRV(5),           // screen-space ambient occlusion
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(6),  // draw list
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(7),  // point and spot lights
        nvrhi::BindingLayoutItem::Texture_SRV(8),           // volumetric fog
        nvrhi::BindingLayoutItem::Texture_SRV(9),           // point light shadow maps
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(10), // previous positions of skinned vertices
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(11), // material table (illusion/MaterialPass.slang)
        nvrhi::BindingLayoutItem::Texture_SRV(12),          // decal buffer: base colour
        nvrhi::BindingLayoutItem::Texture_SRV(13),          // decal buffer: normal
        nvrhi::BindingLayoutItem::Texture_SRV(14),          // decal buffer: occlusion, roughness, metallic
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(15), // light clusters (LightClusters.hpp)
        nvrhi::BindingLayoutItem::Texture_SRV(16), // screen-space reflections: depth after the prepass
        nvrhi::BindingLayoutItem::Texture_SRV(17), // screen-space reflections: the last frame's colour
        nvrhi::BindingLayoutItem::Texture_SRV(18), // reflection probes: cube map array
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(19), // reflection probes: the view's records
        nvrhi::BindingLayoutItem::Texture_SRV(20),          // irradiance volumes: SH atlas
        nvrhi::BindingLayoutItem::Texture_SRV(21),          // irradiance volumes: distance atlas
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(22), // irradiance volumes: the view's records
        nvrhi::BindingLayoutItem::Sampler(2).setSize(9),    // material samplers
        nvrhi::BindingLayoutItem::Sampler(0),
        nvrhi::BindingLayoutItem::Sampler(1), // shadow comparison
        // Push constants take a constant-buffer slot in NVRHI, so they cannot share b0 with the view.
        nvrhi::BindingLayoutItem::PushConstants(1, sizeof(ForwardPush)),
    };
    viewLayout = device->createBindingLayout(layout);
    nvrhi::BindingLayoutDesc shadowLayoutDesc;
    shadowLayoutDesc.visibility = nvrhi::ShaderType::All;
    shadowLayoutDesc.registerSpace = 0;
    shadowLayoutDesc.registerSpaceIsDescriptorSet = true;
    shadowLayoutDesc.bindings = {
        nvrhi::BindingLayoutItem::VolatileConstantBuffer(0),
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(0),
        nvrhi::BindingLayoutItem::PushConstants(1, sizeof(ShadowPush)),
    };
    shadowLayout = device->createBindingLayout(shadowLayoutDesc);
    if (!inputLayout || !viewLayout || !shadowLayout)
    {
        return false;
    }
    viewConstants = device->createBuffer(nvrhi::utils::CreateVolatileConstantBufferDesc(
        sizeof(GpuViewConstants), "View constants", constantVersions));
    shadowCacheConstants = device->createBuffer(nvrhi::utils::CreateVolatileConstantBufferDesc(
        sizeof(GpuViewConstants), "Shadow cache constants", constantVersions * kMaxShadowCascades));
    nvrhi::BufferDesc lightsDesc;
    lightsDesc.byteSize = static_cast<u64>(SceneRenderer::kMaxLocalLights) * sizeof(GpuLocalLight);
    lightsDesc.structStride = sizeof(GpuLocalLight);
    lightsDesc.debugName = "Local lights";
    lightsDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    localLightBuffer = device->createBuffer(lightsDesc);
    nvrhi::BufferDesc gridDesc;
    gridDesc.byteSize = static_cast<u64>(kClusterCount + kMaxClusterLightIndices) * sizeof(u32);
    gridDesc.structStride = sizeof(u32);
    gridDesc.debugName = "Light clusters";
    gridDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    lightGridBuffer = device->createBuffer(gridDesc);
    nvrhi::TextureDesc placeholder;
    placeholder.format = nvrhi::Format::R32_FLOAT;
    placeholder.isRenderTarget = true;
    placeholder.debugName = "Reflection depth placeholder";
    placeholder.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    reflectionPlaceholderDepth = device->createTexture(placeholder);
    placeholder.format = kHdrFormat;
    placeholder.debugName = "Reflection colour placeholder";
    reflectionPlaceholderColor = device->createTexture(placeholder);
    if (!reflectionPlaceholderDepth || !reflectionPlaceholderColor)
    {
        return false;
    }
    nvrhi::TextureDesc probePlaceholder;
    probePlaceholder.dimension = nvrhi::TextureDimension::TextureCubeArray;
    probePlaceholder.arraySize = 6;
    probePlaceholder.format = kHdrFormat;
    probePlaceholder.isUAV = true;
    probePlaceholder.debugName = "Reflection probe placeholder";
    probePlaceholder.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    probeCubes = device->createTexture(probePlaceholder);
    nvrhi::BufferDesc probeBufferDesc;
    probeBufferDesc.byteSize =
        static_cast<u64>(SceneRenderer::kMaxVisibleReflectionProbes) * sizeof(GpuReflectionProbe);
    probeBufferDesc.structStride = sizeof(GpuReflectionProbe);
    probeBufferDesc.debugName = "Reflection probes";
    probeBufferDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    probeBuffer = device->createBuffer(probeBufferDesc);
    if (!probeCubes || !probeBuffer)
    {
        return false;
    }
    nvrhi::TextureDesc volumeShDesc;
    volumeShDesc.dimension = nvrhi::TextureDimension::Texture3D;
    volumeShDesc.format = kHdrFormat;
    volumeShDesc.isUAV = true;
    volumeShDesc.debugName = "Irradiance volume SH placeholder";
    volumeShDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    volumeSh = device->createTexture(volumeShDesc);
    nvrhi::TextureDesc volumeDistanceDesc;
    volumeDistanceDesc.format = nvrhi::Format::RG16_FLOAT;
    volumeDistanceDesc.isUAV = true;
    volumeDistanceDesc.debugName = "Irradiance volume distance placeholder";
    volumeDistanceDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    volumeDistance = device->createTexture(volumeDistanceDesc);
    nvrhi::BufferDesc volumeBufferDesc;
    volumeBufferDesc.byteSize =
        static_cast<u64>(IrradianceVolumeSet::kMaxVolumes) * sizeof(GpuIrradianceVolume);
    volumeBufferDesc.structStride = sizeof(GpuIrradianceVolume);
    volumeBufferDesc.debugName = "Irradiance volumes";
    volumeBufferDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    volumeBuffer = device->createBuffer(volumeBufferDesc);
    if (!volumeSh || !volumeDistance || !volumeBuffer)
    {
        return false;
    }
    volumeRecords.resize(IrradianceVolumeSet::kMaxVolumes);
    volumeSet.configure(desc.irradianceVolumes.volumes);
    probeRecords.resize(SceneRenderer::kMaxVisibleReflectionProbes);
    probeScheduler.configure(desc.reflectionProbes.slots, desc.reflectionProbes.capturesPerFrame);
    localLights.reserve(SceneRenderer::kMaxLocalLights);
    localLightBounds.reserve(SceneRenderer::kMaxLocalLights);
    if (!localLightBuffer || !lightGridBuffer)
    {
        return false;
    }

    colorInfo = nvrhi::FramebufferInfo().addColorFormat(kHdrFormat).setDepthFormat(kDepthFormat);
    prepassInfo = nvrhi::FramebufferInfo().addColorFormat(kMotionFormat).setDepthFormat(kDepthFormat);
    if (desc.entityIds)
    {
        prepassInfo.addColorFormat(nvrhi::Format::RG32_UINT);
    }
    if (desc.decals)
    {
        prepassInfo.addColorFormat(kReceiverMaskFormat);
    }
    idInfo = nvrhi::FramebufferInfo().addColorFormat(nvrhi::Format::RG32_UINT).setDepthFormat(kDepthFormat);
    shadowInfo = nvrhi::FramebufferInfo().setDepthFormat(kDepthFormat);
    for (const nvrhi::Format format : kDecalBufferFormats)
    {
        decalInfo.addColorFormat(format);
    }
    hdrInfo = nvrhi::FramebufferInfo().addColorFormat(kHdrFormat);

    nvrhi::TextureDesc placeholderDesc;
    placeholderDesc.format = nvrhi::Format::RGBA8_UNORM;
    placeholderDesc.isRenderTarget = true;
    placeholderDesc.debugName = "Decal buffer placeholder";
    placeholderDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    decalPlaceholder = device->createTexture(placeholderDesc);
    if (!decalPlaceholder)
    {
        return false;
    }
    if (desc.decals)
    {
        nvrhi::BindingLayoutDesc decalLayoutDesc;
        decalLayoutDesc.visibility = nvrhi::ShaderType::All;
        decalLayoutDesc.registerSpace = 0;
        decalLayoutDesc.registerSpaceIsDescriptorSet = true;
        decalLayoutDesc.bindings = {
            nvrhi::BindingLayoutItem::VolatileConstantBuffer(0),
            nvrhi::BindingLayoutItem::StructuredBuffer_SRV(0), // decal records
            nvrhi::BindingLayoutItem::Texture_SRV(1),          // scene depth
            nvrhi::BindingLayoutItem::Texture_SRV(2),          // receiver mask
            nvrhi::BindingLayoutItem::PushConstants(1, sizeof(DecalPush)),
        };
        decalLayout = device->createBindingLayout(decalLayoutDesc);
        nvrhi::BufferDesc recordsDesc;
        recordsDesc.byteSize = static_cast<u64>(SceneRenderer::kMaxVisibleDecals) * sizeof(GpuDecalRecord);
        recordsDesc.structStride = sizeof(GpuDecalRecord);
        recordsDesc.debugName = "Decal records";
        recordsDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
        decalRecords = device->createBuffer(recordsDesc);
        decalRecordData.resize(SceneRenderer::kMaxVisibleDecals);
        decalOrder.reserve(SceneRenderer::kMaxVisibleDecals);
        if (!decalLayout || !decalRecords)
        {
            return false;
        }
    }

    nvrhi::GraphicsPipelineDesc shadowClear;
    shadowClear.primType = nvrhi::PrimitiveType::TriangleList;
    shadowClear.VS = shadowClearShader;
    shadowClear.renderState.rasterState.setCullNone();
    shadowClear.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(true).setDepthFunc(
        nvrhi::ComparisonFunc::Always);
    shadowClearPipeline = device->createGraphicsPipeline(shadowClear, shadowInfo);
    if (!shadowClearPipeline)
    {
        return false;
    }

    nvrhi::GraphicsPipelineDesc skybox;
    skybox.primType = nvrhi::PrimitiveType::TriangleList;
    skybox.VS = skyboxVertexShader;
    skybox.PS = skyboxFragmentShader;
    skybox.bindingLayouts = {viewLayout};
    skybox.renderState.rasterState.setCullNone();
    // Depth 0 is both the cleared value and infinity with reversed-Z, so only uncovered pixels pass.
    skybox.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthFunc(
        nvrhi::ComparisonFunc::GreaterOrEqual);
    skyboxPipeline = device->createGraphicsPipeline(skybox, colorInfo);
    if (!skyboxPipeline)
    {
        return false;
    }
    ensureInstanceCapacity(1024);

    nvrhi::BindingLayoutDesc skinning;
    skinning.visibility = nvrhi::ShaderType::Compute;
    skinning.bindings = {
        nvrhi::BindingLayoutItem::RawBuffer_SRV(0),        // vertex pool
        nvrhi::BindingLayoutItem::RawBuffer_SRV(1),        // skin pool
        nvrhi::BindingLayoutItem::StructuredBuffer_SRV(2), // skin matrices
        nvrhi::BindingLayoutItem::RawBuffer_UAV(0),        // skinned vertices
        nvrhi::BindingLayoutItem::StructuredBuffer_UAV(1), // previous positions
        nvrhi::BindingLayoutItem::PushConstants(0, sizeof(SkinningPush)),
    };
    skinningLayout = device->createBindingLayout(skinning);
    const nvrhi::ShaderHandle skinningShader =
        createShader(device, nvrhi::ShaderType::Compute, shaders::skinning(), "Skinning CS");
    if (!skinningLayout || !skinningShader)
    {
        return false;
    }
    skinningPipeline = device->createComputePipeline(
        nvrhi::ComputePipelineDesc().setComputeShader(skinningShader).addBindingLayout(skinningLayout));
    ensureSkinnedCapacity(1024);
    if (!skinningPipeline || !post.initialize(device, desc.colorFormat, constantVersions) ||
        !culling.initialize(device, constantVersions) || !grass.initialize(device, constantVersions) ||
        !particles.initialize(device, *resources, kHdrFormat, constantVersions) ||
        !fog.initialize(device, constantVersions))
    {
        return false;
    }
    return updateShadowResources();
}

nvrhi::IGraphicsPipeline* SceneRenderer::Impl::materialPipeline(u32 shader, MaterialPipeline kind,
                                                                MaterialFragment fragment, bool doubleSided)
{
    const RenderResources::GpuShader* gpu = resources->shader(shader);
    if (gpu == nullptr)
    {
        shader = resources->standardShader().index;
        gpu = resources->shader(shader);
    }
    const bool decalKind = kind == MaterialPipeline::Decal || kind == MaterialPipeline::DecalEmission;
    if (!decalKind && gpu->layout.decalChannels != DecalChannels::None)
    {
        // A decal shader on a surface draws as the error material (ADR 0066).
        shader = resources->errorShader().index;
        gpu = resources->shader(shader);
    }
    if (shaderPipelines.size() <= shader)
    {
        shaderPipelines.resize(static_cast<usize>(shader) + 1);
    }
    ShaderPipelines& cache = shaderPipelines[shader];
    if (cache.revision != gpu->revision)
    {
        cache = ShaderPipelines{};
        cache.revision = gpu->revision;
    }
    const usize index = (static_cast<usize>(kind) * kMaterialFragments + static_cast<usize>(fragment)) * 2 +
                        (doubleSided ? 1u : 0u);
    nvrhi::GraphicsPipelineHandle& pipeline = cache.pipelines[index];
    if (!pipeline && !cache.failed[index])
    {
        pipeline = buildMaterialPipeline(*gpu, kind, fragment, doubleSided);
        cache.failed[index] = !pipeline;
        if (pipeline)
        {
            ++stats.pipelinesBuilt;
        }
        else
        {
            ILL_LOG_ERROR("Render", "shader '{}': cannot build pipeline {} {}; its surfaces are not drawn",
                          gpu->layout.source, static_cast<u32>(kind), static_cast<u32>(fragment));
        }
    }
    return pipeline;
}

u32 SceneRenderer::Impl::surfaceShader(u32 shader) const noexcept
{
    const RenderResources::GpuShader* gpu = resources->shader(shader);
    if (gpu == nullptr)
    {
        return resources->standardShader().index;
    }
    return gpu->layout.decalChannels != DecalChannels::None ? resources->errorShader().index : shader;
}

template <class F>
void SceneRenderer::Impl::forEachSurfacePipeline(AlphaMode mode, bool doubleSided, F&& visit) const
{
    const MaterialFragment fragment = materialFragment(mode);
    const bool bindless = desc.bindless && resources->bindless() && multiDrawIndirect;
    if (mode != AlphaMode::Blend)
    {
        for (const MaterialFragment prepass : {MaterialFragment::Engine, fragment})
        {
            visit(MaterialPipeline::Prepass, prepass, doubleSided);
            if (bindless)
            {
                visit(MaterialPipeline::PrepassBindless, prepass, doubleSided);
            }
        }
        for (const MaterialFragment caster : {MaterialFragment::Engine, MaterialFragment::Opaque, fragment})
        {
            visit(MaterialPipeline::Shadow, caster, false);
            visit(MaterialPipeline::PointShadow, caster, false);
        }
    }
    visit(MaterialPipeline::Forward, fragment, doubleSided);
    if (bindless)
    {
        visit(MaterialPipeline::ForwardBindless, fragment, doubleSided);
    }
}

void SceneRenderer::Impl::updateWarmups(World& world, JobSystem* jobs)
{
    ILL_PROFILE_SCOPE_N("SceneRenderer::updateWarmups");
    // Finished warm-ups hand their pipelines to the cache, unless the shader changed meanwhile.
    for (usize i = 0; i < warmups.size();)
    {
        PipelineWarmup& warmup = *warmups[i];
        if (!warmup.done.isDone())
        {
            ++i;
            continue;
        }
        const RenderResources::GpuShader* gpu = resources->shader(warmup.shader);
        const u32 key = warmKey(warmup.shader, warmup.mode, warmup.doubleSided);
        if (gpu != nullptr && gpu->revision == warmup.gpu.revision && warmup.generation == warmGeneration &&
            key < warmth.size())
        {
            if (shaderPipelines.size() <= warmup.shader)
            {
                shaderPipelines.resize(static_cast<usize>(warmup.shader) + 1);
            }
            ShaderPipelines& cache = shaderPipelines[warmup.shader];
            if (cache.revision != gpu->revision)
            {
                cache = ShaderPipelines{};
                cache.revision = gpu->revision;
            }
            for (usize slot = 0; slot < kMaterialPipelines; ++slot)
            {
                if (warmup.built[slot] && !cache.pipelines[slot])
                {
                    cache.pipelines[slot] = warmup.built[slot];
                    ++stats.pipelinesBuilt;
                }
            }
            warmth[key] = Warmth::Warm;
        }
        else if (key < warmth.size() && warmth[key] == Warmth::Building &&
                 warmup.generation == warmGeneration)
        {
            warmth[key] = Warmth::Cold;
        }
        warmups[i] = std::move(warmups.back());
        warmups.pop_back();
    }

    const u32 slots = resources->shaderSlots();
    if (warmth.size() < static_cast<usize>(slots) * kWarmKeys)
    {
        warmth.resize(static_cast<usize>(slots) * kWarmKeys, Warmth::Cold);
        warmthRevision.resize(slots, 0);
    }
    for (u32 shader = 0; shader < slots; ++shader)
    {
        const RenderResources::GpuShader* gpu = resources->shader(shader);
        const u64 revision = gpu != nullptr ? gpu->revision : 0;
        if (warmthRevision[shader] != revision)
        {
            warmthRevision[shader] = revision;
            std::fill_n(warmth.begin() + static_cast<std::ptrdiff_t>(shader * kWarmKeys), kWarmKeys,
                        Warmth::Cold);
        }
    }

    const auto warm = [&](MaterialHandle handle) {
        const RenderResources::GpuMaterial* material = resources->material(handle);
        const u32 shader = surfaceShader(material->shader);
        const u32 key = warmKey(shader, material->alphaMode, material->doubleSided);
        if (key >= warmth.size() || warmth[key] != Warmth::Cold)
        {
            return;
        }
        const RenderResources::GpuShader* gpu = resources->shader(shader);
        if (gpu == nullptr)
        {
            return;
        }
        auto warmup = std::make_unique<PipelineWarmup>();
        warmup->impl = this;
        warmup->shader = shader;
        warmup->mode = material->alphaMode;
        warmup->doubleSided = material->doubleSided;
        warmup->gpu = *gpu;
        warmup->generation = warmGeneration;
        // Variants the cache already has are not built again.
        const ShaderPipelines* cached =
            shader < shaderPipelines.size() && shaderPipelines[shader].revision == gpu->revision
                ? &shaderPipelines[shader]
                : nullptr;
        forEachSurfacePipeline(material->alphaMode, material->doubleSided,
                               [&](MaterialPipeline kind, MaterialFragment fragment, bool sided) {
                                   const usize slot = pipelineIndex(kind, fragment, sided);
                                   warmup->wanted[slot] = cached == nullptr ||
                                                          (!cached->pipelines[slot] && !cached->failed[slot]);
                               });
        PipelineWarmup* raw = warmup.get();
        const auto build = [raw] {
            for (usize slot = 0; slot < kMaterialPipelines; ++slot)
            {
                if (raw->wanted[slot])
                {
                    raw->built[slot] = raw->impl->buildMaterialPipeline(
                        raw->gpu, static_cast<MaterialPipeline>(slot / 2 / kMaterialFragments),
                        static_cast<MaterialFragment>(slot / 2 % kMaterialFragments), slot % 2 != 0);
                }
            }
        };
        warmth[key] = Warmth::Building;
        warmupJobs = jobs;
        if (jobs != nullptr)
        {
            jobs->submitBackground(build, &raw->done);
        }
        else
        {
            build();
        }
        warmups.push_back(std::move(warmup));
    };
    world.query<const RenderMesh>().without<Inactive>().each(
        [&](const RenderMesh& renderer) { warm(renderer.material); });
    world.query<const RenderGrass>().without<Inactive>().each(
        [&](const RenderGrass& tuft) { warm(tuft.material); });
}

void SceneRenderer::Impl::waitWarmups()
{
    for (const std::unique_ptr<PipelineWarmup>& warmup : warmups)
    {
        if (warmupJobs != nullptr)
        {
            warmupJobs->wait(warmup->done);
        }
    }
}

nvrhi::GraphicsPipelineHandle
SceneRenderer::Impl::buildMaterialPipeline(const RenderResources::GpuShader& shader, MaterialPipeline kind,
                                           MaterialFragment fragment, bool doubleSided) const
{
    ILL_PROFILE_SCOPE();
    ShaderPass pass = ShaderPass::Forward;
    switch (kind)
    {
    case MaterialPipeline::Prepass:
        pass = desc.entityIds ? ShaderPass::EntityIds : ShaderPass::MotionVectors;
        break;
    case MaterialPipeline::PrepassBindless:
    case MaterialPipeline::ForwardBindless:
    case MaterialPipeline::WireframeBindless:
        pass = ShaderPass::ForwardBindless;
        break;
    case MaterialPipeline::Forward:
        pass = ShaderPass::Forward;
        break;
    case MaterialPipeline::Shadow:
    case MaterialPipeline::PointShadow:
        pass = ShaderPass::ShadowCaster;
        break;
    case MaterialPipeline::EntityIds:
        pass = ShaderPass::EntityIds;
        break;
    case MaterialPipeline::Wireframe:
        pass = ShaderPass::MotionVectors;
        break;
    case MaterialPipeline::Decal:
        pass = ShaderPass::Decal;
        break;
    case MaterialPipeline::DecalEmission:
        pass = ShaderPass::DecalEmission;
        break;
    }
    const AlphaMode mode = fragment == MaterialFragment::Mask    ? AlphaMode::Mask
                           : fragment == MaterialFragment::Blend ? AlphaMode::Blend
                                                                 : AlphaMode::Opaque;
    if (!shaderVariantExists(pass, mode, shader.layout.decalChannels, shader.layout.terrain))
    {
        return {};
    }
    if (kind == MaterialPipeline::Decal || kind == MaterialPipeline::DecalEmission)
    {
        return buildDecalPipeline(shader, pass);
    }
    const bool bindlessKind = pass == ShaderPass::ForwardBindless;
    const bool shadow = pass == ShaderPass::ShadowCaster;
    nvrhi::GraphicsPipelineDesc pipeline;
    pipeline.primType = nvrhi::PrimitiveType::TriangleList;
    pipeline.inputLayout = inputLayout;
    pipeline.VS = shader.vertexShader(pass, mode);
    pipeline.PS = fragment == MaterialFragment::Engine ? nullptr : shader.fragmentShader(pass, mode);
    pipeline.bindingLayouts = {shadow ? shadowLayout.Get() : viewLayout.Get(),
                               bindlessKind ? resources->bindlessLayout()
                                            : resources->materialBindingLayout(shader.layout)};
    if (bindlessKind)
    {
        pipeline.bindingLayouts.push_back(resources->bindlessArrayLayout());
    }
    pipeline.renderState.rasterState.setFrontCounterClockwise(true);
    if (doubleSided || (desc.backFaceMask && !shadow))
    {
        pipeline.renderState.rasterState.setCullNone();
    }
    else
    {
        pipeline.renderState.rasterState.setCullBack();
    }
    // Opaque colour takes its depth from the prepass (the same vertex shader, so equal depths pass).
    pipeline.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(false).setDepthFunc(
        nvrhi::ComparisonFunc::GreaterOrEqual); // reversed-Z
    const nvrhi::FramebufferInfo* framebuffer = &colorInfo;
    switch (kind)
    {
    case MaterialPipeline::Prepass:
    case MaterialPipeline::PrepassBindless:
        if (fragment == MaterialFragment::Engine)
        {
            pipeline.PS = prepassShader;
        }
        pipeline.renderState.depthStencilState.setDepthWriteEnable(true);
        framebuffer = &prepassInfo;
        break;
    case MaterialPipeline::Forward:
    case MaterialPipeline::ForwardBindless:
        if (fragment == MaterialFragment::Blend)
        {
            pipeline.renderState.blendState.targets[0]
                .setBlendEnable(true)
                .setSrcBlend(nvrhi::BlendFactor::SrcAlpha)
                .setDestBlend(nvrhi::BlendFactor::InvSrcAlpha)
                .setSrcBlendAlpha(nvrhi::BlendFactor::One)
                .setDestBlendAlpha(nvrhi::BlendFactor::InvSrcAlpha);
        }
        break;
    case MaterialPipeline::Shadow:
    case MaterialPipeline::PointShadow:
    {
        // Both faces cast: single-sided geometry must not leak light. Point light faces store reversed depth:
        // the nearest caster has the largest value, and the bias pushes casters away from the light, towards
        // 0.
        const bool point = kind == MaterialPipeline::PointShadow;
        pipeline.renderState.rasterState.setCullNone().setSlopeScaleDepthBias(point ? -desc.shadows.slopeBias
                                                                                    : desc.shadows.slopeBias);
        pipeline.renderState.depthStencilState.setDepthWriteEnable(true).setDepthFunc(
            point ? nvrhi::ComparisonFunc::GreaterOrEqual : nvrhi::ComparisonFunc::LessOrEqual);
        framebuffer = &shadowInfo;
        break;
    }
    case MaterialPipeline::EntityIds:
        pipeline.renderState.depthStencilState.setDepthWriteEnable(true);
        framebuffer = &idInfo;
        break;
    case MaterialPipeline::Wireframe:
    case MaterialPipeline::WireframeBindless:
        pipeline.PS = wireframeShader;
        pipeline.renderState.rasterState.setFillWireframe();
        break;
    case MaterialPipeline::Decal:
    case MaterialPipeline::DecalEmission:
        break; // built by buildDecalPipeline()
    }
    // Only shadow casters may go without a fragment shader.
    if (!pipeline.VS || (!pipeline.PS && !(shadow && fragment == MaterialFragment::Engine)))
    {
        return {};
    }
    return device->createGraphicsPipeline(pipeline, *framebuffer);
}

nvrhi::GraphicsPipelineHandle
SceneRenderer::Impl::buildDecalPipeline(const RenderResources::GpuShader& shader, ShaderPass pass) const
{
    if (!decalLayout)
    {
        return {};
    }
    nvrhi::GraphicsPipelineDesc pipeline;
    pipeline.primType = nvrhi::PrimitiveType::TriangleList;
    pipeline.VS = shader.vertexShader(pass, AlphaMode::Blend);
    pipeline.PS = shader.fragmentShader(pass, AlphaMode::Blend);
    pipeline.bindingLayouts = {decalLayout.Get(), resources->materialBindingLayout(shader.layout)};
    // The box's back faces only, without depth: a camera inside the box still sees the decal.
    pipeline.renderState.rasterState.setFrontCounterClockwise(true).setCullFront();
    pipeline.renderState.depthStencilState.setDepthTestEnable(false).setDepthWriteEnable(false);
    const nvrhi::FramebufferInfo* framebuffer = &hdrInfo;
    if (pass == ShaderPass::Decal)
    {
        // Colour: src x srcAlpha + dst x (1 - srcAlpha); alpha keeps the weight left to the surface. The same
        // state on every target: channels the shader does not write have coverage 0 (DecalPass.slang),
        // because per-target write masks are not kept by every driver (Mesa lavapipe applies the first
        // target's).
        for (usize target = 0; target < kDecalBufferFormats.size(); ++target)
        {
            pipeline.renderState.blendState.targets[target]
                .setBlendEnable(true)
                .setSrcBlend(nvrhi::BlendFactor::SrcAlpha)
                .setDestBlend(nvrhi::BlendFactor::InvSrcAlpha)
                .setSrcBlendAlpha(nvrhi::BlendFactor::Zero)
                .setDestBlendAlpha(nvrhi::BlendFactor::InvSrcAlpha);
        }
        framebuffer = &decalInfo;
    }
    else
    {
        pipeline.renderState.blendState.targets[0]
            .setBlendEnable(true)
            .setSrcBlend(nvrhi::BlendFactor::One)
            .setDestBlend(nvrhi::BlendFactor::One)
            .setSrcBlendAlpha(nvrhi::BlendFactor::Zero)
            .setDestBlendAlpha(nvrhi::BlendFactor::One);
    }
    if (!pipeline.VS || !pipeline.PS)
    {
        return {};
    }
    return device->createGraphicsPipeline(pipeline, *framebuffer);
}

bool SceneRenderer::Impl::updateShadowResources()
{
    if (!shadowResourcesDirty)
    {
        return true;
    }
    shadowResourcesDirty = false;
    const ShadowSettings& settings = desc.shadows;
    const u32 size = settings.enabled ? std::max(settings.resolution, 1u) : 1u;
    const u32 layers = settings.enabled ? std::clamp(settings.cascadeCount, 1u, kMaxShadowCascades) : 1u;

    nvrhi::TextureDesc mapDesc;
    mapDesc.dimension = nvrhi::TextureDimension::Texture2DArray;
    mapDesc.width = size;
    mapDesc.height = size;
    mapDesc.arraySize = layers;
    mapDesc.format = kDepthFormat;
    mapDesc.isRenderTarget = true;
    mapDesc.debugName = "Shadow map";
    mapDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    shadowMap = device->createTexture(mapDesc);
    shadowFramebuffers = {};
    for (u32 layer = 0; layer < layers; ++layer)
    {
        shadowFramebuffers[layer] = device->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(
            shadowMap, nvrhi::TextureSubresourceSet(0, 1, layer, 1)));
    }

    // Cascades of an odd size are not centred on a texel.
    const bool caching = settings.enabled && settings.caching &&
                         settings.resolution >= kMinCachedResolution && settings.resolution % 2 == 0;
    for (ShadowCascadeCache& cache : shadowCaches)
    {
        cache.configure(size, (std::max(settings.casterDistance, 0.0f) + settings.maxDistance) / 16.0f);
    }
    cascadeCopied = {};
    shadowCacheMap = nullptr;
    shadowCacheFramebuffers = {};
    if (caching)
    {
        nvrhi::TextureDesc cacheDesc = mapDesc;
        cacheDesc.width = ShadowCascadeCache::textureSize(size);
        cacheDesc.height = cacheDesc.width;
        cacheDesc.debugName = "Shadow cache";
        cacheDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::CopySource);
        shadowCacheMap = device->createTexture(cacheDesc);
        for (u32 layer = 0; shadowCacheMap && layer < layers; ++layer)
        {
            shadowCacheFramebuffers[layer] =
                device->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(
                    shadowCacheMap, nvrhi::TextureSubresourceSet(0, 1, layer, 1)));
        }
    }

    // Shadow caster pipelines carry the slope bias.
    for (ShaderPipelines& pipelines : shaderPipelines)
    {
        pipelines.revision = 0;
    }
    resetWarmups();

    pointShadowSlots = settings.enabled ? std::min(settings.pointLightCount, kMaxShadowedPointLights) : 0u;
    nvrhi::TextureDesc pointDesc = mapDesc;
    pointDesc.width = pointShadowSlots > 0 ? std::max(settings.pointResolution, 1u) : 1u;
    pointDesc.height = pointDesc.width;
    pointDesc.arraySize = std::max(pointShadowSlots * kPointShadowFaces, 1u);
    pointDesc.debugName = "Point light shadow maps";
    pointShadowMap = device->createTexture(pointDesc);
    pointShadowsCleared = false;
    pointShadowFramebuffers = {};
    for (u32 layer = 0; layer < pointShadowSlots * kPointShadowFaces; ++layer)
    {
        pointShadowFramebuffers[layer] =
            device->createFramebuffer(nvrhi::FramebufferDesc().setDepthAttachment(
                pointShadowMap, nvrhi::TextureSubresourceSet(0, 1, layer, 1)));
    }
    viewSets.clear();
    return shadowMap && pointShadowMap;
}

void SceneRenderer::Impl::ensureInstanceCapacity(u32 count)
{
    if (count <= instanceCapacity && instanceBuffer)
    {
        return;
    }
    instanceCapacity = std::max(count, instanceCapacity * 2);
    nvrhi::BufferDesc bufferDesc;
    bufferDesc.byteSize = static_cast<u64>(instanceCapacity) * sizeof(GpuInstance);
    bufferDesc.structStride = sizeof(GpuInstance);
    bufferDesc.canHaveUAVs = true; // the grass placement appends to it
    bufferDesc.debugName = "Instances";
    bufferDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    instanceBuffer = device->createBuffer(bufferDesc);
    viewSets.clear();

    nvrhi::BindingSetDesc shadowSetDesc;
    shadowSetDesc.bindings = {
        nvrhi::BindingSetItem::ConstantBuffer(0, viewConstants),
        nvrhi::BindingSetItem::StructuredBuffer_SRV(0, instanceBuffer),
        nvrhi::BindingSetItem::PushConstants(1, sizeof(ShadowPush)),
    };
    shadowSet = device->createBindingSet(shadowSetDesc, shadowLayout);
    shadowSetDesc.bindings[0] = nvrhi::BindingSetItem::ConstantBuffer(0, shadowCacheConstants);
    shadowCacheSet = device->createBindingSet(shadowSetDesc, shadowLayout);
}

void SceneRenderer::Impl::ensureSkinnedCapacity(u32 vertices)
{
    if (vertices <= skinnedCapacity && skinnedVertices)
    {
        return;
    }
    // The contents need not survive: every range drawn in a frame is skinned again in that frame.
    skinnedCapacity = std::max({vertices, skinnedCapacity * 2, 1024u});
    nvrhi::BufferDesc vertexDesc;
    vertexDesc.byteSize = static_cast<u64>(skinnedCapacity) * sizeof(Vertex);
    vertexDesc.isVertexBuffer = true;
    vertexDesc.canHaveUAVs = true;
    vertexDesc.canHaveRawViews = true;
    vertexDesc.debugName = "Skinned vertices";
    vertexDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::VertexBuffer);
    skinnedVertices = device->createBuffer(vertexDesc);
    nvrhi::BufferDesc previousDesc;
    previousDesc.byteSize = static_cast<u64>(skinnedCapacity) * sizeof(Vec4);
    previousDesc.structStride = sizeof(Vec4);
    previousDesc.canHaveUAVs = true;
    previousDesc.debugName = "Skinned previous positions";
    previousDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    previousPositions = device->createBuffer(previousDesc);
    skinningSetDirty = true;
    viewSets.clear();
}

u32 SceneRenderer::Impl::acquireSkinned(Entity entity, u32 vertexCount)
{
    if (skinnedEntries.size() <= entity.index)
    {
        skinnedEntries.resize(static_cast<usize>(entity.index) + 1);
    }
    SkinnedEntry& entry = skinnedEntries[entity.index];
    const bool listed = entry.count != 0;
    if (listed && (entry.generation != entity.generation || entry.count != vertexCount))
    {
        skinnedRanges.free(entry.offset, entry.count);
        entry.count = 0;
    }
    if (entry.count == 0)
    {
        entry.offset = skinnedRanges.allocate(vertexCount);
        entry.count = vertexCount;
        entry.generation = entity.generation;
        if (!listed)
        {
            skinnedActive.push_back(entity.index);
        }
    }
    entry.seen = skinningFrame;
    return entry.offset;
}

void SceneRenderer::Impl::releaseUnposed()
{
    for (usize i = 0; i < skinnedActive.size();)
    {
        SkinnedEntry& entry = skinnedEntries[skinnedActive[i]];
        if (entry.seen == skinningFrame)
        {
            ++i;
            continue;
        }
        skinnedRanges.free(entry.offset, entry.count);
        entry.count = 0;
        skinnedActive[i] = skinnedActive.back();
        skinnedActive.pop_back();
    }
}

void SceneRenderer::Impl::skin(nvrhi::ICommandList* commandList)
{
    ILL_PROFILE_SCOPE_N("SceneRenderer::skin");
    if (skinningDispatches.empty())
    {
        return;
    }
    if (skinMatrices.size() > skinMatrixCapacity || !skinMatrixBuffer)
    {
        skinMatrixCapacity = std::max({static_cast<u32>(skinMatrices.size()), skinMatrixCapacity * 2, 256u});
        nvrhi::BufferDesc matrixDesc;
        matrixDesc.byteSize = static_cast<u64>(skinMatrixCapacity) * sizeof(SkinMatrix);
        matrixDesc.structStride = sizeof(Vec4);
        matrixDesc.debugName = "Skin matrices";
        matrixDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
        skinMatrixBuffer = device->createBuffer(matrixDesc);
        skinningSetDirty = true;
    }
    if (skinningSetDirty || skinningGeneration != resources->generation())
    {
        skinningSets.clear();
        skinningSetDirty = false;
        skinningGeneration = resources->generation();
    }
    commandList->beginMarker("Skinning");
    commandList->writeBuffer(skinMatrixBuffer, skinMatrices.data(), skinMatrices.size() * sizeof(SkinMatrix));
    // Instances write disjoint ranges, so the dispatches need no barriers between them.
    commandList->setEnableUavBarriersForBuffer(skinnedVertices, false);
    commandList->setEnableUavBarriersForBuffer(previousPositions, false);
    nvrhi::ComputeState state;
    state.pipeline = skinningPipeline;
    SkinningWindows bound{~0u, ~0u, ~0u, ~0u};
    for (const SkinningPush& dispatch : skinningDispatches)
    {
        const u32 matrixWindow = matrixWindows.window(dispatch.matrices);
        const auto matrixStart = static_cast<u32>(matrixWindows.start(matrixWindow));
        // A dispatch is split into chunks so that each chunk's vertices lie within one window of every
        // buffer.
        for (u32 done = 0; done < dispatch.vertexCount; done += skinningChunk)
        {
            SkinningPush push = dispatch;
            push.vertexCount = std::min(skinningChunk, dispatch.vertexCount - done);
            const SkinningWindows windows{sourceWindows.window(dispatch.sourceVertex + done),
                                          skinWindows.window(dispatch.skinVertex + done), matrixWindow,
                                          targetWindows.window(dispatch.targetVertex + done)};
            push.sourceVertex += done - static_cast<u32>(sourceWindows.start(windows[0]));
            push.skinVertex += done - static_cast<u32>(skinWindows.start(windows[1]));
            push.matrices -= matrixStart;
            push.previousMatrices -= matrixStart;
            push.targetVertex += done - static_cast<u32>(targetWindows.start(windows[3]));
            if (windows != bound)
            {
                state.bindings = {skinningSetFor(windows)};
                commandList->setComputeState(state);
                bound = windows;
            }
            commandList->setPushConstants(&push, sizeof(push));
            commandList->dispatch((push.vertexCount + kSkinningGroupSize - 1) / kSkinningGroupSize);
        }
    }
    commandList->setEnableUavBarriersForBuffer(skinnedVertices, true);
    commandList->setEnableUavBarriersForBuffer(previousPositions, true);
    commandList->endMarker();
}

void SceneRenderer::Impl::setStorageLimits(const GpuInfo& gpu)
{
    const u64 alignment = gpu.storageBufferOffsetAlignment;
    const u64 maxRange = gpu.maxStorageBufferRange;
    const u64 rowUnit = StorageWindows::alignedElements(sizeof(Vec4), alignment);
    sourceWindows =
        StorageWindows(sizeof(Vertex), StorageWindows::alignedElements(sizeof(Vertex), alignment), maxRange);
    skinWindows = StorageWindows(sizeof(SkinVertex),
                                 StorageWindows::alignedElements(sizeof(SkinVertex), alignment), maxRange);
    matrixWindows = StorageWindows(sizeof(Vec4), rowUnit, maxRange);
    targetWindows = StorageWindows(
        sizeof(Vertex), std::lcm(StorageWindows::alignedElements(sizeof(Vertex), alignment), rowUnit),
        maxRange);
    previousWindows = StorageWindows(sizeof(Vec4), rowUnit, maxRange);
    skinningChunk = static_cast<u32>(
        std::clamp<u64>(std::min({sourceWindows.span(), skinWindows.span(), targetWindows.span()}), 1, ~0u));
}

nvrhi::IBindingSet* SceneRenderer::Impl::skinningSetFor(const SkinningWindows& windows)
{
    for (const SkinningSet& cached : skinningSets)
    {
        if (cached.windows == windows)
        {
            return cached.set;
        }
    }
    const auto bufferBytes = [](nvrhi::IBuffer* buffer) {
        return buffer->getDesc().byteSize;
    };
    nvrhi::IBuffer* vertexPool = resources->vertexPool();
    nvrhi::IBuffer* skinPool = resources->skinPool();
    nvrhi::BindingSetDesc setDesc;
    setDesc.bindings = {
        nvrhi::BindingSetItem::RawBuffer_SRV(
            0, vertexPool, sourceWindows.range(windows[0], sizeof(Vertex), bufferBytes(vertexPool))),
        nvrhi::BindingSetItem::RawBuffer_SRV(
            1, skinPool, skinWindows.range(windows[1], sizeof(SkinVertex), bufferBytes(skinPool))),
        nvrhi::BindingSetItem::StructuredBuffer_SRV(
            2, skinMatrixBuffer, nvrhi::Format::UNKNOWN,
            matrixWindows.range(windows[2], sizeof(Vec4), bufferBytes(skinMatrixBuffer))),
        nvrhi::BindingSetItem::RawBuffer_UAV(
            0, skinnedVertices,
            targetWindows.range(windows[3], sizeof(Vertex), bufferBytes(skinnedVertices))),
        nvrhi::BindingSetItem::StructuredBuffer_UAV(
            1, previousPositions, nvrhi::Format::UNKNOWN,
            targetWindows.range(windows[3], sizeof(Vec4), bufferBytes(previousPositions))),
        nvrhi::BindingSetItem::PushConstants(0, sizeof(SkinningPush)),
    };
    skinningSets.push_back({windows, device->createBindingSet(setDesc, skinningLayout)});
    return skinningSets.back().set;
}

nvrhi::IBindingSet* SceneRenderer::Impl::viewSetFor(EnvironmentHandle environment, u32 previousWindow)
{
    nvrhi::BindingSetHandle& set = viewSets[environment.index | (static_cast<u64>(previousWindow) << 32)];
    if (!set)
    {
        const RenderResources::GpuEnvironment& gpu = resources->environment(environment);
        nvrhi::BindingSetDesc setDesc;
        setDesc.bindings = {
            nvrhi::BindingSetItem::ConstantBuffer(0, viewConstants),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(0, instanceBuffer),
            nvrhi::BindingSetItem::Texture_SRV(1, gpu.specular),
            nvrhi::BindingSetItem::Texture_SRV(2, resources->brdfLut()),
            nvrhi::BindingSetItem::Texture_SRV(3, gpu.background),
            nvrhi::BindingSetItem::Texture_SRV(4, shadowMap),
            nvrhi::BindingSetItem::Texture_SRV(5, post.ambientOcclusion()),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(6, culling.drawList()),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(7, localLightBuffer),
            nvrhi::BindingSetItem::Texture_SRV(8, fog.volume()),
            nvrhi::BindingSetItem::Texture_SRV(9, pointShadowMap),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(
                10, previousPositions, nvrhi::Format::UNKNOWN,
                previousWindows.range(previousWindow, sizeof(Vec4), previousPositions->getDesc().byteSize)),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(11, resources->materialTable()),
            nvrhi::BindingSetItem::Texture_SRV(12, decalBuffer[0] ? decalBuffer[0] : decalPlaceholder),
            nvrhi::BindingSetItem::Texture_SRV(13, decalBuffer[1] ? decalBuffer[1] : decalPlaceholder),
            nvrhi::BindingSetItem::Texture_SRV(14, decalBuffer[2] ? decalBuffer[2] : decalPlaceholder),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(15, lightGridBuffer),
            nvrhi::BindingSetItem::Texture_SRV(16, reflectionDepth ? reflectionDepth
                                                                   : reflectionPlaceholderDepth),
            nvrhi::BindingSetItem::Texture_SRV(17,
                                               previousColor ? previousColor : reflectionPlaceholderColor),
            nvrhi::BindingSetItem::Texture_SRV(18, probeCubes),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(19, probeBuffer),
            nvrhi::BindingSetItem::Texture_SRV(20, volumeSh),
            nvrhi::BindingSetItem::Texture_SRV(21, volumeDistance),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(22, volumeBuffer),
            nvrhi::BindingSetItem::Sampler(0, clampSampler),
            nvrhi::BindingSetItem::Sampler(1, shadowSampler),
            nvrhi::BindingSetItem::PushConstants(1, sizeof(ForwardPush)),
        };
        for (u32 i = 0; i < 9; ++i)
        {
            setDesc.bindings.push_back(
                nvrhi::BindingSetItem::Sampler(2, resources->materialSampler(i)).setArrayElement(i));
        }
        set = device->createBindingSet(setDesc, viewLayout);
    }
    return set;
}

nvrhi::IFramebuffer* SceneRenderer::Impl::outputFramebufferFor(nvrhi::ITexture* color)
{
    const nvrhi::TextureDesc& colorDesc = color->getDesc();
    if (!depth || depth->getDesc().width != colorDesc.width || depth->getDesc().height != colorDesc.height)
    {
        if (depth)
        {
            // Everything submitted so far may still use the old targets.
            RetiredTargets old{{depth, hdr, motion, ids, idDepth, receiverMask, decalBuffer[0],
                                decalBuffer[1], decalBuffer[2], reflectionDepth, previousColor},
                               device->createEventQuery()};
            device->setEventQuery(old.done, nvrhi::CommandQueue::Graphics);
            retired.push_back(std::move(old));
        }
        nvrhi::TextureDesc depthDesc;
        depthDesc.width = colorDesc.width;
        depthDesc.height = colorDesc.height;
        depthDesc.format = kDepthFormat;
        depthDesc.isRenderTarget = true;
        depthDesc.debugName = "Scene depth";
        depthDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::DepthWrite);
        depth = device->createTexture(depthDesc);
        nvrhi::TextureDesc hdrDesc = depthDesc;
        hdrDesc.format = kHdrFormat;
        hdrDesc.debugName = "Scene HDR";
        hdrDesc.isUAV = true; // the volumetric fog is applied in a compute pass
        hdrDesc.setClearValue(nvrhi::Color(0.0f));
        hdrDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
        hdr = device->createTexture(hdrDesc);
        sceneFramebuffer = device->createFramebuffer(
            nvrhi::FramebufferDesc().addColorAttachment(hdr).setDepthAttachment(depth));
        nvrhi::TextureDesc motionDesc = hdrDesc;
        motionDesc.format = kMotionFormat;
        motionDesc.debugName = "Motion vectors";
        motionDesc.isUAV = false;
        motion = device->createTexture(motionDesc);
        auto prepassDesc = nvrhi::FramebufferDesc().addColorAttachment(motion).setDepthAttachment(depth);
        if (desc.entityIds)
        {
            auto idDesc = hdrDesc;
            idDesc.format = nvrhi::Format::RG32_UINT;
            idDesc.debugName = "Entity IDs";
            idDesc.isUAV = false;
            ids = device->createTexture(idDesc);
            depthDesc.debugName = "Entity ID depth";
            idDepth = device->createTexture(depthDesc);
            idFramebuffer = device->createFramebuffer(
                nvrhi::FramebufferDesc().addColorAttachment(ids).setDepthAttachment(idDepth));
            prepassDesc.addColorAttachment(ids);
        }
        decalBuffer = {};
        reflectionDepth = nullptr;
        previousColor = nullptr;
        previousColorValid = false;
        decalFramebuffer = nullptr;
        decalSet = nullptr;
        hdrFramebuffer = nullptr;
        receiverMask = nullptr;
        if (desc.decals)
        {
            auto maskDesc = hdrDesc;
            maskDesc.format = kReceiverMaskFormat;
            maskDesc.debugName = "Decal receiver mask";
            maskDesc.isUAV = false;
            receiverMask = device->createTexture(maskDesc);
            prepassDesc.addColorAttachment(receiverMask);
            hdrFramebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(hdr));
        }
        prepassFramebuffer = device->createFramebuffer(prepassDesc);
        framebuffers.clear();
        postDirty = true;
        culling.resize(depth);
    }
    if (postDirty)
    {
        post.resize(hdr, depth, motion, desc.post);
        fog.resize(hdr, depth);
        postDirty = false;
        historyValid = false;
        viewSets.clear();
    }
    // Swapchain recreation produces new textures; drop stale framebuffers before the cache grows.
    if (framebuffers.size() > 8)
    {
        framebuffers.clear();
    }
    nvrhi::FramebufferHandle& framebuffer = framebuffers[color];
    if (!framebuffer)
    {
        framebuffer = device->createFramebuffer(nvrhi::FramebufferDesc().addColorAttachment(color));
    }
    return framebuffer;
}

void SceneRenderer::Impl::cull(World& world, const RenderView& view, f32 viewportHeight, JobSystem* jobs)
{
    ILL_PROFILE_SCOPE_N("SceneRenderer::cull");
    const u32 candidates = world.query<const Transform, const RenderMesh>().without<Inactive>().count();
    stats.candidates = candidates;
    // An instance that cross-fades between two levels of detail is drawn twice.
    if (items.size() < static_cast<usize>(candidates) * 2)
    {
        items.resize(static_cast<usize>(candidates) * 2);
    }
    const Frustum frustum = Frustum::fromViewProjection(view.projection * view.view);
    std::array<Frustum, kMaxShadowCascades> cascadeFrusta{};
    for (u32 c = 0; c < cascades.count; ++c)
    {
        cascadeFrusta[c] = Frustum::fromViewProjection(cascades.cascades[c].viewProjection);
    }
    const u32 cascadeCount = cascades.count;
    const u32 pointCount = pointShadowCount;
    // Casters whose bounding sphere is narrower than a shadow-map texel cannot show in it (ADR 0071).
    std::array<f32, kMaxShadowCascades> minCasterRadius{};
    for (u32 c = 0; c < cascadeCount; ++c)
    {
        minCasterRadius[c] =
            0.5f * cascades.cascades[c].worldSize / static_cast<f32>(std::max(desc.shadows.resolution, 1u));
    }
    // A cube face spans 90 degrees: one texel at distance d is 2 d / resolution wide.
    const f32 pointTexelPerDistance = 2.0f / static_cast<f32>(std::max(desc.shadows.pointResolution, 1u));
    // Pixels covered by one world unit at distance 1 (perspective) or at any distance (orthographic).
    const bool orthographic = view.projection[3][3] == 1.0f;
    const f32 pixelsPerUnit = 0.5f * viewportHeight * std::abs(view.projection[1][1]);
    const f32 lodPixelError = view.lodPixelError;
    const f32 fadeStep =
        view.lodFadeSeconds > 0.0f ? std::max(view.deltaSeconds, 0.0f) / view.lodFadeSeconds : 1.0f;
    std::atomic<u32> count{0};
    usize historySize = 0;
    world.query<const Transform, const RenderMesh>().without<Inactive>().each(
        [&](Entity entity, const Transform&, const RenderMesh&) {
            historySize = std::max(historySize, static_cast<usize>(entity.index) + 1);
        });
    if (motionHistory.size() < historySize)
    {
        motionHistory.resize(historySize);
    }
    ++casterFrame;
    const bool keepStill = shadowCacheMap != nullptr && cascadeCount > 0;
    if (keepStill && stillCasters.size() < static_cast<usize>(stillCount.load()) + candidates)
    {
        stillCasters.resize(static_cast<usize>(stillCount.load()) + candidates);
    }
    // Follows how long a caster has not changed; true when the caches hold its shadow this frame. One that
    // has just been still for long enough is added to the caches in the next frame.
    const auto isStill = [&](Entity entity, const Mat4& matrix, const RenderMesh& renderer,
                             const RenderResources::GpuMesh& mesh,
                             const RenderResources::GpuMaterial& material, const Sphere& placed, f32 scale,
                             MotionEntry& state, bool posed) {
        const bool custom = material.shader != resources->standardShader().index;
        const bool changesShape = material.moves || (custom && material.alphaMode == AlphaMode::Mask);
        if (posed || (renderer.flags & RenderMesh::kShadowMoving) != 0 ||
            (changesShape && (renderer.flags & RenderMesh::kShadowStill) == 0))
        {
            state.stillFrames = 0;
            state.casterFrame = 0;
            state.stillSlot = kNotStill;
            return false;
        }
        u64 key = hashCombine((u64{renderer.mesh.index} << 32) | renderer.mesh.generation, renderer.submesh);
        key = hashCombine(key, (u64{mesh.vertexOffset} << 32) | mesh.indexOffset);
        key = hashCombine(key, std::bit_cast<u32>(renderer.lodBias));
        if (material.alphaMode == AlphaMode::Mask || material.moves)
        {
            key = hashCombine(key, (u64{material.index} << 32) | material.revision);
            key = hashCombine(key, resources->shader(material.shader)->revision);
            // Streaming the mask's texture changes its edge.
            key = hashCombine(key,
                              changesShape ? 0u : std::bit_cast<std::uintptr_t>(material.bindingSet.Get()));
        }
        const bool unchanged = state.casterFrame + 1 == casterFrame &&
                               state.generation == entity.generation && state.casterKey == key &&
                               state.matrix == matrix;
        state.casterKey = key;
        state.casterFrame = casterFrame;
        if (!unchanged)
        {
            state.stillFrames = 0;
            state.stillSlot = kNotStill;
            return false;
        }
        if (state.stillSlot != kNotStill)
        {
            StillCaster& caster = stillCasters[state.stillSlot];
            caster.seen = casterFrame;
            // The key leaves out materials that do not show in a shadow, so it may have another one by now.
            caster.material = renderer.material;
            caster.instance.extra[0] = material.index;
            return true;
        }
        if (++state.stillFrames >= kStillFrames)
        {
            state.stillSlot = stillCount.fetch_add(1, std::memory_order_relaxed);
            Mat4 normalMatrix = glm::transpose(glm::inverse(matrix));
            normalMatrix[3] = Vec4(0.0f);
            stillCasters[state.stillSlot] = StillCaster{
                GpuInstance{
                    matrix, normalMatrix, matrix, {material.index, entity.index, entity.generation, 0}},
                renderer.mesh,
                renderer.material,
                renderer.submesh,
                scale,
                renderer.lodBias,
                placed,
                casterFrame,
                false};
        }
        return false;
    };
    // Tests one entity; `previous` is its world matrix from the last frame (equal to `matrix` when new).
    // `state` holds its level of detail from the last frame (`known`: it was drawn then) and is updated.
    // A posed skinned instance is culled by the world bounds of its pose (`posed`). Returns the slot of its
    // first item, or kNoItem when it is not drawn.
    constexpr u32 kNoItem = ~0u;
    const auto test = [&](Entity entity, const Mat4& matrix, const Mat4& previous, const RenderMesh& renderer,
                          MotionEntry& state, bool known, const Aabb* posed) -> u32 {
        const RenderResources::GpuMesh* mesh = resources->mesh(renderer.mesh);
        if (mesh == nullptr || renderer.submesh >= mesh->submeshes.size() ||
            (renderer.flags & RenderMesh::kVisible) == 0 || (renderer.layers & view.layerMask) == 0 ||
            (entity.index / 64u < view.hiddenEntities.size() &&
             (view.hiddenEntities[entity.index / 64u] & (u64{1} << (entity.index % 64u))) != 0))
        {
            return kNoItem;
        }
        const RenderResources::GpuMaterial* material = resources->material(renderer.material);
        // Terrain materials draw only the nodes of TerrainTiles.
        if (!surfaceWarm(*material) || material->terrain)
        {
            return kNoItem;
        }
        const Submesh& submesh = mesh->submeshes[renderer.submesh];
        const Sphere local = Sphere::fromAabb(submesh.bounds);
        const Sphere placed = local.transformed(matrix);
        const Sphere bounds = posed != nullptr ? Sphere::fromAabb(*posed) : placed;
        const f32 scale = local.radius > 0.0f ? placed.radius / local.radius : 1.0f;
        u32 passes = frustum.intersects(bounds) ? kCameraPass : 0u;
        ShadowCasterBox box;
        bool boxed = false;
        const f32 moveReach = material->moves ? material->moveReach : 0.0f;
        if (material->alphaMode != AlphaMode::Blend && (renderer.flags & RenderMesh::kCastShadows) != 0)
        {
            const bool cached = keepStill && isStill(entity, matrix, renderer, *mesh, *material, placed,
                                                     scale, state, posed != nullptr);
            for (u32 c = 0; c < cascadeCount && !(cached && shadowCaching); ++c)
            {
                passes |= bounds.radius >= minCasterRadius[c] && cascadeFrusta[c].intersects(bounds)
                              ? (2u << c)
                              : 0u;
            }
            passes = dropUnseenShadows(passes, bounds);
            // Point light casters: within the light's range, then per cube face.
            for (u32 light = 0; light < pointCount; ++light)
            {
                const PointShadowCandidate& shadow = pointShadows[light];
                const Vec3 offset = bounds.center - shadow.position;
                const f32 reach = shadow.range + bounds.radius;
                const f32 distanceSquared = glm::dot(offset, offset);
                const f32 texel = 0.5f * pointTexelPerDistance;
                if (distanceSquared > reach * reach ||
                    bounds.radius * bounds.radius < texel * texel * distanceSquared)
                {
                    continue;
                }
                if (!boxed)
                {
                    // Vertices that a material moves may leave the box: by the distance its shader declares,
                    // or else the sphere has to give them room.
                    box = material->moves && material->moveReach <= 0.0f ? ShadowCasterBox::fromSphere(bounds)
                          : posed != nullptr ? ShadowCasterBox::fromAabb(*posed, Mat4(1.0f), moveReach)
                                             : ShadowCasterBox::fromAabb(submesh.bounds, matrix, moveReach);
                    boxed = true;
                }
                passes |= pointCasterPasses(light, box);
            }
        }
        const Vec3 offset = bounds.center - view.position;
        u32 lod = 0;
        if (submesh.lodCount != 0 && lodPixelError > 0.0f && renderer.lodBias > 0.0f)
        {
            const f32 distance = std::max(glm::length(offset) - bounds.radius, kLodMinDistance);
            lod = selectLod(submesh, scale * (orthographic ? pixelsPerUnit : pixelsPerUnit / distance),
                            lodPixelError * renderer.lodBias);
        }
        if (passes == 0)
        {
            // Not drawn: it reappears at its current level without a fade.
            state.lod = lod;
            state.previousLod = lod;
            state.fade = 1.0f;
            return kNoItem;
        }
        if (!known)
        {
            state.lod = lod;
            state.previousLod = lod;
            state.fade = 1.0f;
        }
        else if (lod != state.lod)
        {
            if (state.fade < 1.0f && lod == state.previousLod)
            {
                // Back to the level it was leaving: reverse the fade from where it is.
                std::swap(state.lod, state.previousLod);
                state.fade = 1.0f - state.fade;
            }
            else
            {
                state.previousLod = state.lod;
                state.lod = lod;
                state.fade = 0.0f;
            }
        }
        if (state.fade < 1.0f)
        {
            state.fade = std::min(state.fade + fadeStep, 1.0f);
        }
        const bool fading = state.fade < 1.0f && state.previousLod != state.lod;
        // The shaders read the normal matrix as 3x3; its fourth column carries the Entity's custom data
        // (SurfaceInput::customData), zero for now.
        Mat4 normalMatrix = glm::transpose(glm::inverse(matrix));
        normalMatrix[3] = Vec4(0.0f);
        // Blended surfaces never receive decals (ADR 0066).
        const u32 decalLayers =
            desc.decals && material->receiveDecals && material->alphaMode != AlphaMode::Blend
                ? (renderer.decalLayers & kAllDecalLayers) << kDecalLayerShift
                : 0u;
        const GpuInstance instance{matrix,
                                   normalMatrix,
                                   previous,
                                   {material->index, entity.index, entity.generation,
                                    lodFadeCode(state.lod, state.fade, fading, false) | decalLayers}};
        const f32 distanceSquared = glm::dot(offset, offset);
        const u32 slot = count.fetch_add(fading ? 2u : 1u, std::memory_order_relaxed);
        items[slot] = DrawItem{instance,        mesh,   material, renderer.submesh, state.lod, passes,
                               distanceSquared, bounds, kRigid};
        if (fading)
        {
            DrawItem& outgoing = items[slot + 1];
            outgoing = items[slot];
            outgoing.lod = state.previousLod;
            outgoing.instance.extra[3] = lodFadeCode(state.previousLod, state.fade, true, true) | decalLayers;
        }
        for (u32 light = 0; light < pointCount; ++light)
        {
            const u32 bits = pointPasses(light);
            if ((passes & bits) == 0)
            {
                continue;
            }
            // The light sees some casters from farther away, or in less detail, than the camera does. A
            // change of this level moves the shadow by less than a texel, so it needs no fade.
            const u32 coarsest = lodPixelError > 0.0f
                                     ? pointShadowLod(submesh, scale, box.gap(pointShadows[light].position),
                                                      desc.shadows.pointResolution,
                                                      desc.shadows.pointLodTexels * renderer.lodBias)
                                     : 0u;
            const u32 level = std::max(state.lod, coarsest);
            const bool fades = fading && std::max(state.previousLod, coarsest) != level;
            items[slot].pointLevels.at(light) = static_cast<u8>(level | (fades ? kPointFading : 0u));
            if (fades)
            {
                items[slot + 1].pointLevels.at(light) =
                    static_cast<u8>(std::max(state.previousLod, coarsest) | kPointFading);
            }
            else if (fading)
            {
                items[slot + 1].passes &= ~bits;
            }
        }
        return slot;
    };
    // Returns the item slot as test() does and updates the entity's motion history.
    const auto drawEntity = [&](Entity entity, const Transform& transform, const RenderMesh& renderer,
                                const Aabb* posed) {
        const Mat4 matrix = transform.matrix();
        MotionEntry& entry = motionHistory[entity.index];
        const bool known =
            entry.frame == motionFrame && motionFrame != 0 && entry.generation == entity.generation;
        const Mat4 previous = known ? entry.matrix : matrix;
        const u32 slot = test(entity, matrix, previous, renderer, entry, known, posed);
        entry.matrix = matrix;
        entry.frame = motionFrame + 1;
        entry.generation = entity.generation;
        return slot;
    };
    const auto drawRigid = [&](Entity entity, const Transform& transform, const RenderMesh& renderer) {
        static_cast<void>(drawEntity(entity, transform, renderer, nullptr));
    };
    auto rigid = world.query<const Transform, const RenderMesh>().without<Inactive, AnimationPose>();
    if (jobs != nullptr)
    {
        rigid.parallelEach(*jobs, drawRigid);
    }
    else
    {
        rigid.each(drawRigid);
    }
    // Entities with a pose, on this thread: they take ranges of the skinned vertex buffers. A skinned mesh
    // whose pose is not fresh (no AnimationWorld, still loading, not updated this frame) draws its bind pose.
    ++skinningFrame;
    skinningDispatches.clear();
    skinMatrices.clear();
    const AnimationWorld* animation = view.animation;
    world.query<const Transform, const RenderMesh, const AnimationPose>().without<Inactive>().each(
        [&](Entity entity, const Transform& transform, const RenderMesh& renderer,
            const AnimationPose& pose) {
            const RenderResources::GpuMesh* mesh = resources->mesh(renderer.mesh);
            const bool posed = animation != nullptr && mesh != nullptr && mesh->skinCount != 0 &&
                               pose.jointCount != 0 && pose.frame == animation->frame() &&
                               pose.bounds.isValid() &&
                               animation->skinMatrices(pose.slot).size() == pose.jointCount &&
                               animation->previousSkinMatrices(pose.slot).size() == pose.jointCount &&
                               canSkin(mesh->vertexCount, pose.jointCount);
            const u32 slot = drawEntity(entity, transform, renderer, posed ? &pose.bounds : nullptr);
            if (!posed)
            {
                return;
            }
            if (slot == kNoItem)
            {
                // Keeps its range while its pose lasts.
                if (entity.index < skinnedEntries.size() && skinnedEntries[entity.index].count != 0 &&
                    skinnedEntries[entity.index].generation == entity.generation)
                {
                    skinnedEntries[entity.index].seen = skinningFrame;
                }
                return;
            }
            const u32 target = acquireSkinned(entity, mesh->vertexCount);
            items[slot].skinned = target;
            if (items[slot].fading())
            {
                items[slot + 1].skinned = target;
            }
            const auto matrices = static_cast<u32>(skinMatrices.size());
            const std::span<const SkinMatrix> current = animation->skinMatrices(pose.slot);
            const std::span<const SkinMatrix> previous = animation->previousSkinMatrices(pose.slot);
            skinMatrices.insert(skinMatrices.end(), current.begin(), current.end());
            skinMatrices.insert(skinMatrices.end(), previous.begin(), previous.end());
            skinningDispatches.push_back(SkinningPush{mesh->vertexOffset, mesh->skinOffset, mesh->vertexCount,
                                                      target, matrices * 3, (matrices + pose.jointCount) * 3,
                                                      pose.jointCount, 0});
            stats.skinnedVertices += mesh->vertexCount;
        });
    releaseUnposed();
    ensureSkinnedCapacity(skinnedRanges.end());
    stats.skinnedInstances = static_cast<u32>(skinningDispatches.size());
    ++motionFrame;
    std::array<Frustum, kShadowViews> shadowFrusta{};
    std::copy(cascadeFrusta.begin(), cascadeFrusta.end(), shadowFrusta.begin());
    std::copy(pointFaceFrusta.begin(), pointFaceFrusta.end(), shadowFrusta.begin() + kMaxShadowCascades);
    const u32 itemCount = count.load() + cullTerrain(world, view, frustum, shadowFrusta, count.load());

    cameraOrder.clear();
    for (std::vector<u32>& order : shadowOrders)
    {
        order.clear();
    }
    for (u32 i = 0; i < itemCount; ++i)
    {
        const u32 passes = items[i].passes;
        if ((passes & kCameraPass) != 0)
        {
            cameraOrder.push_back(i);
        }
        for (u32 shadowView = 0; shadowView < kShadowViews; ++shadowView)
        {
            if ((passes & (2u << shadowView)) != 0)
            {
                shadowOrders[shadowView].push_back(i);
            }
        }
    }
    shadowCacheItems = itemCount;
    stats.visible = static_cast<u32>(cameraOrder.size());
    for (const u32 index : cameraOrder)
    {
        const DrawItem& item = items[index];
        ++stats.lodInstances[item.lod];
        stats.lodFades += item.fading() && (item.instance.extra[3] & kLodFadeOutgoing) == 0 ? 1u : 0u;
    }
}

u32 SceneRenderer::Impl::cullTerrain(World& world, const RenderView& view, const Frustum& frustum,
                                     std::span<const Frustum, kShadowViews> shadowFrusta, u32 first)
{
    ILL_PROFILE_SCOPE_N("SceneRenderer::cullTerrain");
    stats.terrainNodes = 0;
    stats.terrainMaskedNodes = 0;
    stats.terrainOverviewNodes = 0;
    terrainTiles.clear();
    world.query<const Transform, const RenderTerrainTile, const Hierarchy>().without<Inactive>().each(
        [&](Entity entity, const Transform& transform, const RenderTerrainTile& tile,
            const Hierarchy& hierarchy) {
            const RenderResources::GpuMaterial* material =
                tile.data != nullptr && resources->isValid(tile.material) ? resources->material(tile.material)
                                                                          : nullptr;
            const Terrain* terrain =
                world.isAlive(hierarchy.parent) ? world.tryGet<Terrain>(hierarchy.parent) : nullptr;
            if (material == nullptr || !material->terrain || terrain == nullptr || !surfaceWarm(*material) ||
                (terrain->layers & view.layerMask) == 0 ||
                (entity.index / 64u < view.hiddenEntities.size() &&
                 (view.hiddenEntities[entity.index / 64u] & (u64{1} << (entity.index % 64u))) != 0))
            {
                return;
            }
            terrainTiles.push_back(TerrainDrawTile{hierarchy.parent, terrain, entity, transform.position,
                                                   tile.data.get(), material});
        });
    u32 shadowViews = 0;
    for (u32 shadowView = 0; shadowView < kShadowViews; ++shadowView)
    {
        shadowViews |= shadowViewActive(shadowView) ? (1u << shadowView) : 0u;
    }
    if (terrainTiles.empty())
    {
        return cullTerrainOverviews(world, view, frustum, shadowFrusta, shadowViews, first);
    }
    // One selection per Terrain: its tiles side by side.
    std::sort(terrainTiles.begin(), terrainTiles.end(),
              [](const TerrainDrawTile& a, const TerrainDrawTile& b) {
                  return a.terrainEntity.index < b.terrainEntity.index ||
                         (a.terrainEntity.index == b.terrainEntity.index && a.entity.index < b.entity.index);
              });
    u32 added = 0;
    for (usize begin = 0; begin < terrainTiles.size();)
    {
        usize end = begin + 1;
        while (end < terrainTiles.size() &&
               terrainTiles[end].terrainEntity == terrainTiles[begin].terrainEntity)
        {
            ++end;
        }
        const Terrain& terrain = *terrainTiles[begin].terrain;
        terrainSelection.clear();
        for (usize i = begin; i < end; ++i)
        {
            terrainSelection.push_back(
                TerrainSelectionTile{terrainTiles[i].corner, terrainTiles[i].data, static_cast<u32>(i)});
        }
        const TerrainLodSettings settings{terrain.tileSize, terrain.resolution, terrain.lodDistance,
                                          terrain.morphRatio};
        const TerrainSelectionView selectionView{view.position, &frustum, shadowFrusta,
                                                 terrain.castShadows ? shadowViews : 0u};
        u32 nodeCount = selectTerrainNodes(settings, terrainSelection, selectionView, terrainNodes);
        if (nodeCount > terrainNodes.size())
        {
            terrainNodes.resize(nodeCount);
            nodeCount = selectTerrainNodes(settings, terrainSelection, selectionView, terrainNodes);
        }
        if (items.size() < static_cast<usize>(first) + added + nodeCount)
        {
            items.resize(static_cast<usize>(first) + added + nodeCount);
        }
        for (u32 n = 0; n < nodeCount; ++n)
        {
            const TerrainNode& node = terrainNodes[n];
            const TerrainDrawTile& tile = terrainTiles[node.tile];
            addTerrainNode(view, terrain, tile.entity, tile.corner, terrain.tileSize, *tile.data,
                           *tile.material, node, first + added);
            ++added;
        }
        stats.terrainNodes += nodeCount;
        begin = end;
    }
    return added + cullTerrainOverviews(world, view, frustum, shadowFrusta, shadowViews, first + added);
}

void SceneRenderer::Impl::addTerrainNode(const RenderView& view, const Terrain& terrain, Entity entity,
                                         const Vec3& corner, f32 tileSize, const TerrainTileData& data,
                                         const RenderResources::GpuMaterial& material,
                                         const TerrainNode& node, u32 slot)
{
    const Mat4 matrix = glm::scale(glm::translate(Mat4(1.0f), node.origin), Vec3(node.size, 1.0f, node.size));
    // The vertex stage reads the node's tile, heights and morph range from the normal matrix's columns
    // (terrainColumn() in MaterialPass.slang).
    Mat4 nodeData(0.0f);
    nodeData[0] = Vec4(corner, tileSize);
    nodeData[1] = Vec4(data.minHeight, data.maxHeight - data.minHeight, static_cast<f32>(data.resolution),
                       static_cast<f32>(node.level));
    nodeData[2] = Vec4(node.morphStart, node.morphEnd, node.morphHeight, 0.0f);
    const u32 decalLayers = desc.decals && material.receiveDecals && material.alphaMode != AlphaMode::Blend
                                ? (terrain.decalLayers & kAllDecalLayers) << kDecalLayerShift
                                : 0u;
    const GpuInstance instance{
        matrix,
        nodeData,
        matrix,
        {material.index, entity.index, entity.generation, lodFadeCode(0, 1.0f, false, false) | decalLayers}};
    const Sphere bounds = Sphere::fromAabb(node.bounds());
    const Vec3 offset = bounds.center - view.position;
    items[slot] = DrawItem{instance,
                           resources->mesh(resources->terrainPatch()),
                           &material,
                           0,
                           0,
                           dropUnseenShadows(node.passes, bounds),
                           glm::dot(offset, offset),
                           bounds,
                           kRigid};
    stats.terrainMaskedNodes += material.alphaMode == AlphaMode::Mask ? 1u : 0u;
}

u32 SceneRenderer::Impl::cullTerrainOverviews(World& world, const RenderView& view, const Frustum& frustum,
                                              std::span<const Frustum, kShadowViews> shadowFrusta,
                                              u32 shadowViews, u32 first)
{
    u32 added = 0;
    world.query<const Transform, const Hierarchy, const TerrainTileStreaming>().without<Inactive>().each(
        [&](Entity entity, const Transform& transform, const Hierarchy& hierarchy,
            const TerrainTileStreaming&) {
            if (const RenderTerrainTile* tile = world.tryGet<RenderTerrainTile>(entity);
                tile != nullptr && tile->data != nullptr && resources->isValid(tile->material) &&
                surfaceWarm(*resources->material(tile->material)))
            {
                return;
            }
            const Terrain* terrain =
                world.isAlive(hierarchy.parent) ? world.tryGet<Terrain>(hierarchy.parent) : nullptr;
            const RenderTerrainOverview* overview =
                terrain != nullptr ? world.tryGet<RenderTerrainOverview>(hierarchy.parent) : nullptr;
            if (overview == nullptr || overview->data == nullptr || !resources->isValid(overview->material) ||
                (terrain->layers & view.layerMask) == 0 ||
                (entity.index / 64u < view.hiddenEntities.size() &&
                 (view.hiddenEntities[entity.index / 64u] & (u64{1} << (entity.index % 64u))) != 0))
            {
                return;
            }
            const RenderResources::GpuMaterial* material = resources->material(overview->material);
            if (!material->terrain || !surfaceWarm(*material))
            {
                return;
            }
            const TerrainTileData& data = *overview->data;
            const f32 spacing = overview->size / static_cast<f32>(data.resolution - 1u);
            const f32 tileSize = terrain->tileSize;
            const Vec3& corner = transform.position;
            // Only tiles inside the covered square, on its sample grid, draw from the overview.
            const f32 fx = (corner.x - overview->corner.x) / spacing;
            const f32 fz = (corner.z - overview->corner.z) / spacing;
            const f32 span = tileSize / spacing;
            const f32 last = static_cast<f32>(data.resolution - 1u);
            if (!(fx >= -0.01f && fz >= -0.01f && fx + span <= last + 0.01f && fz + span <= last + 0.01f) ||
                span < 1.0f)
            {
                return;
            }
            const u32 x0 = static_cast<u32>(std::lround(fx));
            const u32 z0 = static_cast<u32>(std::lround(fz));
            const u32 x1 = std::min(static_cast<u32>(std::lround(fx + span)), data.resolution - 1u);
            const u32 z1 = std::min(static_cast<u32>(std::lround(fz + span)), data.resolution - 1u);
            u16 lowest = 0xFFFFu;
            u16 highest = 0;
            for (u32 z = z0; z <= z1; ++z)
            {
                for (u32 x = x0; x <= x1; ++x)
                {
                    const u16 sample = data.heights[static_cast<usize>(z) * data.resolution + x];
                    lowest = std::min(lowest, sample);
                    highest = std::max(highest, sample);
                }
            }
            const f32 scale = (data.maxHeight - data.minHeight) / 65535.0f;
            TerrainNode node;
            node.origin = Vec3(corner.x, overview->corner.y, corner.z);
            node.size = tileSize;
            node.minY = overview->corner.y + data.minHeight + static_cast<f32>(lowest) * scale;
            node.maxY = overview->corner.y + data.minHeight + static_cast<f32>(highest) * scale;
            node.tile = 0;
            node.level = terrainLodLevels(data.resolution) - 1u;
            // The overview never morphs.
            node.morphStart = 3e38f;
            node.morphEnd = 3e38f;
            node.morphHeight = 0.0f;
            const Aabb box = node.bounds();
            node.passes = frustum.intersects(box) ? 1u : 0u;
            for (u32 shadowView = 0; shadowView < kShadowViews && terrain->castShadows; ++shadowView)
            {
                if ((shadowViews & (1u << shadowView)) != 0 && shadowFrusta[shadowView].intersects(box))
                {
                    node.passes |= 1u << (1u + shadowView);
                }
            }
            if (node.passes == 0)
            {
                return;
            }
            const usize slot = static_cast<usize>(first) + added;
            if (items.size() <= slot)
            {
                items.resize(slot + 1);
            }
            addTerrainNode(view, *terrain, entity, overview->corner, overview->size, data, *material, node,
                           static_cast<u32>(slot));
            ++added;
        });
    stats.terrainNodes += added;
    stats.terrainOverviewNodes += added;
    return added;
}

void SceneRenderer::Impl::gatherDecals(World& world, const RenderView& view, JobSystem* jobs)
{
    ILL_PROFILE_SCOPE_N("SceneRenderer::gatherDecals");
    decalCount = 0;
    decalBufferPass = false;
    decalEmissionPass = false;
    if (!desc.decals)
    {
        return;
    }
    auto query = world.query<const Transform, const Decal, const RenderDecal>().without<Inactive>();
    const u32 sceneCandidates = query.count();
    const DecalPool* pool = view.decals;
    const std::span<const PooledDecal> pooled =
        pool != nullptr ? pool->slots() : std::span<const PooledDecal>{};
    const u32 candidates = sceneCandidates + static_cast<u32>(pooled.size());
    if (decalItems.size() < candidates)
    {
        decalItems.resize(candidates);
    }
    const Frustum frustum = Frustum::fromViewProjection(view.projection * view.view);
    const auto hidden = [&view](Entity entity) {
        return !entity.isNull() && entity.index / 64u < view.hiddenEntities.size() &&
               (view.hiddenEntities[entity.index / 64u] & (u64{1} << (entity.index % 64u))) != 0;
    };
    // Fills @p item from @p source drawn with @p handle; false when it is not drawn.
    const auto build = [this, &frustum, &view](const DecalSource& source, MaterialHandle handle,
                                               DecalItem& item) {
        if (handle.index == 0 || !resources->isValid(handle))
        {
            return false;
        }
        const RenderResources::GpuMaterial* material = resources->material(handle);
        const RenderResources::GpuShader* shader = resources->shader(material->shader);
        if (shader == nullptr || shader->layout.decalChannels == DecalChannels::None)
        {
            return false;
        }
        const Vec3 size = source.size;
        if (!(size.x > 0.0f && size.y > 0.0f && size.z > 0.0f) || !std::isfinite(size.x + size.y + size.z))
        {
            return false;
        }
        const Mat4 box = source.placement * glm::scale(Mat4(1.0f), size);
        const Vec3 centre(box[3]);
        // Half the box's diagonal bounds it in any rotation.
        const f32 radius =
            0.5f * std::sqrt(glm::dot(Vec3(box[0]), Vec3(box[0])) + glm::dot(Vec3(box[1]), Vec3(box[1])) +
                             glm::dot(Vec3(box[2]), Vec3(box[2])));
        const f32 drawDistance =
            std::isfinite(source.drawDistance) ? std::max(source.drawDistance, 0.0f) : 0.0f;
        const Vec3 offset = centre - view.position;
        const f32 distanceSquared = glm::dot(offset, offset);
        if ((drawDistance > 0.0f && distanceSquared >= drawDistance * drawDistance) ||
            !frustum.intersects(Sphere{centre, radius}))
        {
            return false;
        }
        const Mat4 inverse = glm::inverse(box);
        if (!std::isfinite(inverse[0][0] + inverse[1][1] + inverse[2][2] + inverse[3][0] + inverse[3][1] +
                           inverse[3][2]) ||
            !std::isfinite(radius))
        {
            return false;
        }
        const auto finite = [](f32 value, f32 fallback) {
            return std::isfinite(value) ? value : fallback;
        };
        constexpr f32 kPi = 3.14159265f;
        const f32 fadeStart = std::clamp(finite(source.angleFadeStart, 0.0f), 0.0f, kPi);
        const f32 fadeEnd = std::clamp(finite(source.angleFadeEnd, kPi), fadeStart, kPi);
        for (glm::length_t row = 0; row < 3; ++row)
        {
            const auto at = static_cast<usize>(row);
            item.record.decalToWorld.at(at) = Vec4(box[0][row], box[1][row], box[2][row], box[3][row]);
            item.record.worldToDecal.at(at) =
                Vec4(inverse[0][row], inverse[1][row], inverse[2][row], inverse[3][row]);
        }
        item.record.color = source.color;
        item.record.fades = Vec4(std::cos(fadeStart), std::cos(fadeEnd),
                                 std::clamp(finite(source.depthFade, 0.0f), 0.0f, 1.0f), drawDistance);
        item.record.state = Vec4(source.life, std::clamp(finite(source.opacity, 0.0f), 0.0f, 1.0f));
        item.record.info = {source.receiverLayers & kAllDecalLayers, material->index, source.variant, 0u};
        item.material = material;
        item.channels = shader->layout.decalChannels;
        item.distanceSquared = distanceSquared;
        return true;
    };
    std::atomic<u32> count{0};
    const auto test = [&](Entity entity, const Transform& transform, const Decal& decal,
                          const RenderDecal& target) {
        if (!decal.visible || hidden(entity))
        {
            return;
        }
        const DecalSource source{
            transform.matrix(),   decal.size,         decal.color,           decal.opacity,
            decal.angleFadeStart, decal.angleFadeEnd, decal.depthFade,       decal.drawDistance,
            decal.receiverLayers, decal.variant,      Vec3(0.0f, 0.0f, 1.0f)};
        DecalItem item{};
        if (build(source, target.material, item))
        {
            item.sortOrder = decal.sortOrder;
            item.pooled = 0;
            item.order = entity.index;
            decalItems[count.fetch_add(1, std::memory_order_relaxed)] = item;
        }
    };
    if (jobs != nullptr && sceneCandidates > kParallelDecals)
    {
        query.parallelEach(*jobs, test);
    }
    else
    {
        query.each(test);
    }
    const auto testPooled = [&](u32 begin, u32 end) {
        for (u32 i = begin; i < end; ++i)
        {
            const PooledDecal& decal = pooled[i];
            if (!decal.alive || decal.hidden || !(decal.fade > 0.0f) || hidden(decal.attachTo))
            {
                continue;
            }
            const f32 life = decal.lifetime > 0.0f ? std::min(decal.age / decal.lifetime, 1.0f) : 0.0f;
            const DecalSource source{decal.world,
                                     decal.size,
                                     decal.color,
                                     decal.opacity,
                                     decal.angleFadeStart,
                                     decal.angleFadeEnd,
                                     decal.depthFade,
                                     0.0f,
                                     decal.receiverLayers,
                                     decal.variant,
                                     Vec3(decal.age, life, decal.fade)};
            DecalItem item{};
            if (build(source, pool->resolvedMaterial(decal.material), item))
            {
                item.sortOrder = decal.sortOrder;
                item.pooled = 1;
                item.order = decal.sequence;
                decalItems[count.fetch_add(1, std::memory_order_relaxed)] = item;
            }
        }
    };
    if (jobs != nullptr && pooled.size() > kParallelDecals)
    {
        jobs->parallelFor(static_cast<u32>(pooled.size()), kParallelDecals, testPooled);
    }
    else
    {
        testPooled(0, static_cast<u32>(pooled.size()));
    }
    const u32 visible = count.load();
    decalOrder.resize(visible);
    std::iota(decalOrder.begin(), decalOrder.end(), 0u);
    // Draw order: sort order, then Decal Components before pooled decals, then material, then Entity or
    // spawn sequence, so the order and the image do not depend on the jobs.
    const auto drawsBefore = [this](u32 a, u32 b) {
        const DecalItem& x = decalItems[a];
        const DecalItem& y = decalItems[b];
        if (x.sortOrder != y.sortOrder)
        {
            return x.sortOrder < y.sortOrder;
        }
        if (x.pooled != y.pooled)
        {
            return x.pooled < y.pooled;
        }
        if (x.material->index != y.material->index)
        {
            return x.material->index < y.material->index;
        }
        return x.order < y.order;
    };
    decalCount = std::min(visible, SceneRenderer::kMaxVisibleDecals);
    stats.decalsDropped = visible - decalCount;
    if (visible > decalCount)
    {
        // Keep the nearest; ties in the draw order.
        std::nth_element(decalOrder.begin(), decalOrder.begin() + static_cast<std::ptrdiff_t>(decalCount),
                         decalOrder.end(), [&](u32 a, u32 b) {
                             const f32 x = decalItems[a].distanceSquared;
                             const f32 y = decalItems[b].distanceSquared;
                             return x != y ? x < y : drawsBefore(a, b);
                         });
        decalOrder.resize(decalCount);
    }
    std::sort(decalOrder.begin(), decalOrder.end(), drawsBefore);
    for (u32 i = 0; i < decalCount; ++i)
    {
        const DecalItem& item = decalItems[decalOrder[i]];
        decalRecordData[i] = item.record;
        decalBufferPass =
            decalBufferPass || hasDecalChannel(item.channels, DecalChannels::BaseColor |
                                                                  DecalChannels::Normal | DecalChannels::ORM);
        decalEmissionPass = decalEmissionPass || hasDecalChannel(item.channels, DecalChannels::Emission);
    }
    stats.decals = decalCount;
}

void SceneRenderer::Impl::ensureReflectionTargets(bool colorCopy, bool depthCopy)
{
    const nvrhi::TextureDesc& size = hdr->getDesc();
    nvrhi::TextureDesc depthDesc;
    depthDesc.width = size.width;
    depthDesc.height = size.height;
    depthDesc.format = kDepthFormat;
    depthDesc.isRenderTarget = true;
    depthDesc.debugName = "Depth copy";
    depthDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    if (depthCopy && !reflectionDepth)
    {
        reflectionDepth = device->createTexture(depthDesc);
        viewSets.clear();
    }
    if (colorCopy && !previousColor)
    {
        nvrhi::TextureDesc colorDesc = depthDesc;
        colorDesc.format = kHdrFormat;
        colorDesc.debugName = "Previous colour";
        previousColor = device->createTexture(colorDesc);
        previousColorValid = false;
        viewSets.clear();
    }
}

void SceneRenderer::Impl::ensureDecalBuffer()
{
    if (decalBuffer[0])
    {
        return;
    }
    const nvrhi::TextureDesc& size = hdr->getDesc();
    auto framebufferDesc = nvrhi::FramebufferDesc();
    constexpr std::array<const char*, 3> kNames{"Decal buffer: base colour", "Decal buffer: normal",
                                                "Decal buffer: occlusion, roughness, metallic"};
    for (usize i = 0; i < decalBuffer.size(); ++i)
    {
        nvrhi::TextureDesc textureDesc;
        textureDesc.width = size.width;
        textureDesc.height = size.height;
        textureDesc.format = kDecalBufferFormats.at(i);
        textureDesc.isRenderTarget = true;
        textureDesc.debugName = kNames.at(i);
        textureDesc.setClearValue(nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
        textureDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
        decalBuffer.at(i) = device->createTexture(textureDesc);
        framebufferDesc.addColorAttachment(decalBuffer.at(i));
    }
    decalFramebuffer = device->createFramebuffer(framebufferDesc);
    viewSets.clear();
}

nvrhi::IBindingSet* SceneRenderer::Impl::decalSetFor()
{
    if (!decalSet)
    {
        nvrhi::BindingSetDesc setDesc;
        setDesc.bindings = {
            nvrhi::BindingSetItem::ConstantBuffer(0, viewConstants),
            nvrhi::BindingSetItem::StructuredBuffer_SRV(0, decalRecords),
            nvrhi::BindingSetItem::Texture_SRV(1, depth),
            nvrhi::BindingSetItem::Texture_SRV(2, receiverMask),
            nvrhi::BindingSetItem::PushConstants(1, sizeof(DecalPush)),
        };
        decalSet = device->createBindingSet(setDesc, decalLayout);
    }
    return decalSet;
}

namespace
{

// The first active Wind of the World, or calm air (ADR 0048).
void setWind(World& world, GpuViewConstants& constants)
{
    bool found = false;
    world.query<const Wind>().without<Inactive>().each([&](Entity entity, const Wind& wind) {
        if (found)
        {
            return;
        }
        found = true;
        const f32 length = glm::length(wind.direction);
        const bool valid = length > 1e-6f && std::isfinite(length) && std::isfinite(wind.speed);
        const WindState* state = world.tryGet<WindState>(entity);
        const f32 time = state != nullptr ? state->time : 0.0f;
        constants.wind = valid ? Vec4(wind.direction / length, std::max(wind.speed, 0.0f)) : Vec4(0.0f);
        constants.windGusts = Vec4(std::clamp(wind.gustStrength, 0.0f, 1.0f),
                                   std::max(wind.gustFrequency, 0.0f), std::max(wind.turbulence, 0.0f), time);
        constants.windHistory = Vec4(state != nullptr ? state->previousTime : time, 0.0f, 0.0f, 0.0f);
    });
}

// The values of the first active ShaderGlobals of the World, or zeros (ADR 0079).
void setShaderGlobals(World& world, GpuViewConstants& constants)
{
    constants.shaderGlobals.fill(Vec4(0.0f));
    bool found = false;
    world.query<const ShaderGlobals>().without<Inactive>().each([&](const ShaderGlobals& globals) {
        if (!found)
        {
            found = true;
            constants.shaderGlobals = globals.values;
        }
    });
}

} // namespace

i32 SceneRenderer::Impl::gatherLights(World& world, const RenderView& view,
                                      const ContactShadowSettings& contact, GpuViewConstants& constants,
                                      f32& angularDiameter, const SkyAtmosphere* atmosphere,
                                      const SkyAtmosphereState& sky)
{
    i32 shadowed = -1;
    contactShadowLights = 0;
    const auto contactShadowFlag = [&](bool wanted) {
        if (!contact.enabled || !wanted)
        {
            return 0.0f;
        }
        ++contactShadowLights;
        return 1.0f;
    };
    // Point and spot lights march contact shadows within maxDistance of the camera (ADR 0073).
    const f32 contactDistance =
        std::isfinite(contact.maxDistance) ? std::max(contact.maxDistance, 0.0f) : 0.0f;
    const auto localContactShadowFlag = [&](bool wanted, const Vec3& position) {
        return contactShadowFlag(wanted && glm::length(position - view.position) <= contactDistance);
    };
    constants.directionalCount = 0;
    // The sun or moon of a SkyAtmosphere comes first and casts the shadows.
    if (atmosphere != nullptr && sky.light.intensity > 0.0f)
    {
        f32 contactShadows = 0.0f;
        if (atmosphere->castShadows)
        {
            shadowed = 0;
            angularDiameter = sky.light.moon ? 0.009f : 0.0093f;
            contactShadows = contactShadowFlag(atmosphere->contactShadows);
        }
        constants.directional[constants.directionalCount++] = GpuDirectionalLight{
            Vec4(sky.light.direction, contactShadows), Vec4(sky.light.color * sky.light.intensity, 0.0f)};
    }
    world.query<const Transform, const DirectionalLight>().without<Inactive>().each(
        [&](const Transform& transform, const DirectionalLight& light) {
            if (constants.directionalCount < kMaxDirectionalLights)
            {
                f32 contactShadows = 0.0f;
                if (shadowed < 0 && light.castShadows)
                {
                    shadowed = static_cast<i32>(constants.directionalCount);
                    angularDiameter = light.angularDiameter;
                    contactShadows = contactShadowFlag(light.contactShadows);
                }
                constants.directional[constants.directionalCount++] = GpuDirectionalLight{
                    Vec4(transform.forward(), contactShadows), Vec4(light.color * light.intensity, 0.0f)};
            }
            else
            {
                ++stats.lightsDropped;
            }
        });
    // Point and spot lights whose range reaches into the view (ADR 0072), the first kMaxLocalLights found.
    localLights.clear();
    localLightBounds.clear();
    pointCandidateCount = 0;
    const Frustum frustum = Frustum::fromViewProjection(view.projection * view.view);
    const auto addLight = [&](const Sphere& bounds, const GpuLocalLight& light) {
        if (!frustum.intersects(bounds))
        {
            return false;
        }
        if (localLights.size() >= kMaxLocalLights)
        {
            ++stats.lightsDropped;
            return false;
        }
        localLights.push_back(light);
        localLightBounds.push_back(bounds);
        return true;
    };
    world.query<const Transform, const PointLight>().without<Inactive>().each(
        [&](const Transform& transform, const PointLight& light) {
            const f32 range = std::max(light.range, 1e-3f);
            const auto index = static_cast<u32>(localLights.size());
            if (!addLight(Sphere{transform.position, range},
                          GpuLocalLight{Vec4(transform.position, range),
                                        Vec4(light.color * light.intensity, 0.0f),
                                        Vec4(0.0f, 0.0f, -1.0f, kPointLightCone), Vec4(0.0f)}))
            {
                return;
            }
            localLights.back().params.y = localContactShadowFlag(light.contactShadows, transform.position);
            if (light.castShadows && light.range > 0.0f)
            {
                pointCandidates[pointCandidateCount++] =
                    PointShadowCandidate{index,
                                         0.0f,
                                         transform.position,
                                         light.range,
                                         std::max(std::min(light.shadowNearPlane, light.range * 0.5f), 1e-4f),
                                         std::max(light.shadowBias, 0.0f),
                                         std::max(light.sourceRadius, 0.0f)};
            }
        });
    world.query<const Transform, const SpotLight>().without<Inactive>().each([&](const Transform& transform,
                                                                                 const SpotLight& light) {
        const f32 range = std::max(light.range, 1e-3f);
        const SpotCone cone = spotCone(light);
        const Vec3 direction = transform.forward();
        if (addLight(spotBounds(transform.position, direction, range, cone.cosOuter),
                     GpuLocalLight{Vec4(transform.position, range), Vec4(light.color * light.intensity, 0.0f),
                                   Vec4(direction, cone.cosOuter),
                                   Vec4(1.0f / (cone.cosInner - cone.cosOuter), 0.0f, 0.0f, 0.0f)}))
        {
            localLights.back().params.y = localContactShadowFlag(light.contactShadows, transform.position);
        }
    });
    constants.localLightCount = static_cast<u32>(localLights.size());
    stats.localLights = constants.localLightCount;
    return shadowed;
}

// Opaque rigid casters ignore their material and draw with the standard shader, so they batch by mesh alone;
// masked casters and casters whose vertices move (wind, worldOffset()) need their own.
const RenderResources::GpuMaterial* SceneRenderer::Impl::shadowMaterial(const DrawItem& item) const noexcept
{
    return item.material->alphaMode == AlphaMode::Mask || item.material->moves ? item.material : nullptr;
}

// Chooses the shadowed point lights: candidates whose range reaches into the view, nearest to the camera
// first (ties keep the gather order), up to the slots of the point shadow map.
void SceneRenderer::Impl::selectPointShadows(const RenderView& view, GpuViewConstants& constants)
{
    pointShadowCount = 0;
    if (pointShadowSlots == 0 || pointCandidateCount == 0)
    {
        return;
    }
    // gatherLights() kept only lights whose range reaches into the view.
    u32 visible = 0;
    for (u32 i = 0; i < pointCandidateCount; ++i)
    {
        PointShadowCandidate candidate = pointCandidates[i];
        candidate.priority =
            std::max(glm::length(candidate.position - view.position) - candidate.range, 0.0f);
        pointCandidates[visible++] = candidate;
    }
    // Insertion sort: stable, and it does not allocate (rarely more than a few dozen candidates).
    for (u32 i = 1; i < visible; ++i)
    {
        const PointShadowCandidate candidate = pointCandidates[i];
        u32 j = i;
        while (j > 0 && pointCandidates[j - 1].priority > candidate.priority)
        {
            pointCandidates[j] = pointCandidates[j - 1];
            --j;
        }
        pointCandidates[j] = candidate;
    }
    pointShadowCount = std::min(visible, pointShadowSlots);
    const f32 resolution = static_cast<f32>(std::max(desc.shadows.pointResolution, 1u));
    for (u32 slot = 0; slot < pointShadowCount; ++slot)
    {
        const PointShadowCandidate& candidate = pointCandidates[slot];
        pointShadows[slot] = candidate;
        GpuPointShadow& gpu = constants.pointShadows[slot];
        for (u32 face = 0; face < kPointShadowFaces; ++face)
        {
            gpu.faces[face] = pointShadowFaceMatrix(candidate.position, face, candidate.nearPlane);
            Frustum& frustum = pointFaceFrusta[slot * kPointShadowFaces + face];
            frustum = Frustum::fromViewProjection(gpu.faces[face]);
            // The projection has no far plane, but nothing beyond the light's range is lit.
            const Mat4& matrix = gpu.faces[face];
            const Vec4 along(matrix[0][3], matrix[1][3], matrix[2][3], matrix[3][3]);
            frustum.planes[5] = Vec4(-Vec3(along), candidate.range - along.w);
        }
        gpu.positionNear = Vec4(candidate.position, candidate.nearPlane);
        gpu.params = Vec4(candidate.bias, desc.shadows.normalBias, candidate.sourceRadius, resolution);
        localLights[candidate.light].color.w = static_cast<f32>(slot + 1);
    }
}

void SceneRenderer::Impl::prepareCasterVolumes(const RenderView& view, const GpuViewConstants& constants)
{
    cascadeCasters = {};
    pointCasters = {};
    if (!desc.shadows.casterCulling)
    {
        return;
    }
    const f32 resolution = static_cast<f32>(std::max(desc.shadows.resolution, 1u));
    const f32 tanHalfAngle = constants.shadow.z;
    f32 receiverNear = 0.0f; // where ShadowReceiver.slang starts to read the cascade
    for (u32 c = 0; c < cascades.count; ++c)
    {
        const ShadowCascade& cascade = cascades.cascades[c];
        // The volumetric fog reads the first cascade in front of the near plane too.
        const f32 nearest = c == 0 ? kFogNear * cascade.splitNear : receiverNear;
        cascadeCasters[c] = directionalCasterVolume(view.view, view.projection, nearest, cascade.splitFar,
                                                    cascadeDirections[c]);
        // The widest blocker search, the receiver's normal offset, a texel of rounding on each side and the
        // sub-pixel jitter of temporal anti-aliasing.
        const f32 search = std::min(tanHalfAngle * cascade.depthRange, kMaxShadowFilter * cascade.worldSize);
        const f32 texel = cascade.worldSize / resolution;
        cascadeCasterMargin[c] = search + (std::max(desc.shadows.normalBias, 0.0f) + 3.0f) * texel +
                                 constants.pixelFootprint.x * cascade.splitFar + constants.pixelFootprint.y;
        const f32 start = c == 0 ? 0.0f : cascade.splitNear;
        receiverNear = glm::mix(start, cascade.splitFar, kCascadeBlendStart);
    }
    for (u32 light = 0; light < pointShadowCount; ++light)
    {
        pointCasters[light] = pointCasterVolume(view.view, view.projection, pointShadows[light].position,
                                                pointShadows[light].range);
    }
}

u32 SceneRenderer::Impl::dropUnseenShadows(u32 passes, const Sphere& bounds) const noexcept
{
    for (u32 c = 0; c < cascades.count; ++c)
    {
        const u32 bit = 2u << c;
        if ((passes & bit) != 0 && !cascadeCasters[c].intersects(bounds, cascadeCasterMargin[c]))
        {
            passes &= ~bit;
        }
    }
    for (u32 light = 0; light < pointShadowCount; ++light)
    {
        const u32 bits = pointPasses(light);
        if ((passes & bits) != 0)
        {
            const f32 reach = glm::length(bounds.center - pointShadows[light].position) + bounds.radius;
            passes &= pointCasters[light].intersects(bounds, pointCasterMargin(light, reach)) ? ~0u : ~bits;
        }
    }
    return passes;
}

// The filter reads up to the border of a face around the receiver, which grows with the distance; the
// receiver's normal offset with its own, at most the light's range.
f32 SceneRenderer::Impl::pointCasterMargin(u32 light, f32 reach) const noexcept
{
    const f32 texel =
        2.0f * kPointShadowFaceScale / static_cast<f32>(std::max(desc.shadows.pointResolution, 1u));
    return reach * (kPointShadowBorder * 2.0f * kPointShadowFaceScale + 2.0f * texel) +
           pointShadows[light].range * (std::max(desc.shadows.normalBias, 0.0f) + 1.0f) * texel;
}

u32 SceneRenderer::Impl::pointCasterPasses(u32 light, const ShadowCasterBox& box) const noexcept
{
    const PointShadowCandidate& shadow = pointShadows[light];
    const Vec3 gap = box.gap(shadow.position);
    if (glm::dot(gap, gap) > shadow.range * shadow.range)
    {
        return 0;
    }
    const f32 reach = glm::length(glm::abs(box.center - shadow.position) + box.extents());
    if (!box.intersects(pointCasters[light], pointCasterMargin(light, reach)))
    {
        return 0;
    }
    u32 passes = 0;
    for (u32 face = 0; face < kPointShadowFaces; ++face)
    {
        const u32 index = light * kPointShadowFaces + face;
        passes |= box.intersects(pointFaceFrusta[index]) ? 2u << (kMaxShadowCascades + index) : 0u;
    }
    return passes;
}

bool SceneRenderer::Impl::createCaptureRenderer()
{
    // The capture views draw what the reflections show, without what needs the view's history or would
    // capture probes inside a capture.
    SceneRendererDesc views;
    views.colorFormat = kHdrFormat;
    views.ambient = desc.ambient;
    views.clearColor = desc.clearColor;
    views.shadows = desc.shadows;
    views.shadows.cascadeCount = std::min(views.shadows.cascadeCount, 2u);
    views.shadows.resolution = std::min(views.shadows.resolution, 1024u);
    views.shadows.caching = false; // the six views of a capture never follow each other
    views.shadows.pointLightCount = std::min(views.shadows.pointLightCount, 1u);
    views.shadows.pointResolution = std::min(views.shadows.pointResolution, 512u);
    views.post = desc.post;
    views.post.temporalAntiAliasing.enabled = false;
    views.post.bloom.enabled = false;
    views.post.reflections.enabled = false;
    views.post.contactShadows.enabled = false; // blockers across the edge of a face would leave seams
    views.post.depthOfField = false;
    views.post.motionBlur = false;
    views.occlusionCulling = false;
    views.bindless = desc.bindless;
    views.entityIds = false;
    views.gpuTimers = false;
    views.decals = desc.decals;
    views.backgroundPipelines = false;
    views.reflectionProbes.enabled = false;
    views.irradianceVolumes = desc.irradianceVolumes;
    views.backFaceMask = desc.backFaceMask;
    std::unique_ptr<SceneRenderer> renderer(new SceneRenderer());
    Impl& capture = *renderer->m_impl;
    capture.captureView = true;
    capture.constantVersions = 128;
    if (!capture.setup(*renderDevice, *resources, views))
    {
        return false;
    }
    captureRenderer = std::move(renderer);
    return true;
}

bool SceneRenderer::Impl::ensureProbeResources()
{
    if (captureCube)
    {
        return true;
    }
    if (probeResourcesFailed || !captureRenderer)
    {
        return false;
    }
    ILL_PROFILE_SCOPE();
    const u32 resolution = std::bit_floor(std::clamp(desc.reflectionProbes.resolution, 16u, 512u));
    const u32 slots = probeScheduler.slotCount();
    probeMips = std::min(fullMipCount(resolution, resolution), EnvironmentBaker::kMaxSpecularMips);

    nvrhi::TextureDesc cubesDesc;
    cubesDesc.dimension = nvrhi::TextureDimension::TextureCubeArray;
    cubesDesc.width = resolution;
    cubesDesc.height = resolution;
    cubesDesc.arraySize = 6 * slots;
    cubesDesc.mipLevels = probeMips;
    cubesDesc.format = kHdrFormat;
    cubesDesc.isUAV = true;
    cubesDesc.debugName = "Reflection probes";
    cubesDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    nvrhi::TextureHandle cubes = device->createTexture(cubesDesc);
    nvrhi::TextureDesc captureDesc = cubesDesc;
    captureDesc.dimension = nvrhi::TextureDimension::TextureCube;
    captureDesc.arraySize = 6;
    captureDesc.mipLevels = fullMipCount(resolution, resolution);
    captureDesc.debugName = "Reflection probe capture";
    captureCube = device->createTexture(captureDesc);
    nvrhi::TextureDesc targetDesc;
    targetDesc.width = resolution;
    targetDesc.height = resolution;
    targetDesc.format = kHdrFormat;
    targetDesc.isRenderTarget = true;
    targetDesc.debugName = "Reflection probe target";
    targetDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
    captureTarget = device->createTexture(targetDesc);

    if (!cubes || !captureCube || !captureTarget || !probeBaker.initialize(device))
    {
        ILL_LOG_ERROR("Render", "SceneRenderer: cannot create the reflection probe resources");
        probeResourcesFailed = true;
        captureCube = nullptr;
        captureTarget = nullptr;
        return false;
    }
    probeCubes = cubes;
    captureDownsampleSets = probeBaker.createDownsampleSets(captureCube);
    probePrefilterSets.assign(slots, {});
    viewSets.clear();
    if (desc.reflectionProbes.capturesSeeProbes)
    {
        // The capture views bind this array and take their records from this scheduler.
        Impl& capture = *captureRenderer->m_impl;
        capture.probeSource = this;
        capture.probeCubes = probeCubes;
        capture.probeMips = probeMips;
        capture.probeOrder.reserve(slots);
        capture.viewSets.clear();
    }
    return true;
}

void SceneRenderer::Impl::gatherReflectionProbes(World& world, const RenderView& view)
{
    ILL_PROFILE_SCOPE();
    probeScheduler.beginFrame();
    probeRecordCount = 0;
    if (!desc.reflectionProbes.enabled || captureView)
    {
        return;
    }
    world.query<const Transform, const ReflectionProbe>().without<Inactive>().each(
        [&](Entity entity, const Transform& transform, const ReflectionProbe& probe) {
            const RenderReflectionProbe* baked = world.tryGet<RenderReflectionProbe>(entity);
            probeScheduler.add(entity, transform, probe,
                               baked != nullptr ? baked->data : std::shared_ptr<const ProbeData>{});
        });
    probeScheduler.schedule(view.position);
}

void SceneRenderer::Impl::uploadReflectionProbes(nvrhi::ICommandList* commandList)
{
    const std::span<const ReflectionProbeUpload> uploads = probeScheduler.uploads();
    if (uploads.empty() || !ensureProbeResources())
    {
        return;
    }
    ILL_PROFILE_SCOPE();
    commandList->beginMarker("Reflection probe uploads");
    const u32 resolution = captureCube->getDesc().width;
    for (usize i = 0; i < uploads.size(); ++i)
    {
        const ReflectionProbeUpload& upload = uploads[i];
        const ProbeData* data = upload.data;
        // Devices without BC formats get BC6H data (only code adds it there) decoded on the CPU.
        std::optional<ProbeData> decoded;
        if (data->format == ProbeFormat::BC6H && !resources->compressedTextures())
        {
            decoded = decompressProbeData(*data);
            data = decoded ? &*decoded : nullptr;
        }
        nvrhi::TextureHandle source;
        if (data != nullptr)
        {
            nvrhi::TextureDesc sourceDesc;
            sourceDesc.dimension = nvrhi::TextureDimension::Texture2DArray;
            sourceDesc.width = data->faceSize;
            sourceDesc.height = data->faceSize;
            sourceDesc.arraySize = 6;
            sourceDesc.mipLevels = data->mipCount;
            sourceDesc.format = data->format == ProbeFormat::BC6H ? nvrhi::Format::BC6H_UFLOAT : kHdrFormat;
            sourceDesc.debugName = "Reflection probe upload";
            sourceDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
            source = device->createTexture(sourceDesc);
        }
        const nvrhi::TextureSubresourceSet slotLayers(0, probeMips, upload.slot * 6, 6);
        if (!source)
        {
            if (!std::exchange(probeUploadWarned, true))
            {
                ILL_LOG_WARN("Render", "SceneRenderer: cannot upload the baked data of a reflection probe");
            }
            commandList->clearTextureFloat(probeCubes, slotLayers, nvrhi::Color(0.0f));
        }
        else
        {
            usize offset = 0;
            for (u32 mip = 0; mip < data->mipCount; ++mip)
            {
                const u32 width = std::max(data->faceSize >> mip, 1u);
                const usize rowPitch = data->format == ProbeFormat::BC6H
                                           ? static_cast<usize>((width + 3) / 4) * 16
                                           : static_cast<usize>(width) * 8;
                for (u32 face = 0; face < 6; ++face)
                {
                    commandList->writeTexture(source, face, mip, data->payload.data() + offset, rowPitch);
                    offset += probeFaceBytes(data->format, data->faceSize, mip);
                }
            }
            const std::vector<nvrhi::BindingSetHandle> sets =
                probeBaker.createProbeUploadSets(source, probeCubes, upload.slot * 6);
            probeBaker.uploadProbe(commandList, sets, resolution, data->faceSize, data->mipCount);
        }
        probeScheduler.markUploaded(i);
        ++stats.reflectionProbeUploads;
    }
    commandList->endMarker();
}

void SceneRenderer::Impl::captureReflectionProbes(nvrhi::ICommandList* commandList, World& world,
                                                  const RenderView& view, JobSystem* jobs)
{
    const std::span<const ReflectionProbeCapture> captures = probeScheduler.captures();
    if (captures.empty() || !ensureProbeResources())
    {
        return;
    }
    ILL_PROFILE_SCOPE();
    commandList->beginMarker("Reflection probe captures");
    // Face order and up vectors of a cube map (+x, -x, +y, -y, +z, -z); the face copy mirrors each view.
    static constexpr std::array<Vec3, 6> kForward{Vec3(1, 0, 0),  Vec3(-1, 0, 0), Vec3(0, 1, 0),
                                                  Vec3(0, -1, 0), Vec3(0, 0, 1),  Vec3(0, 0, -1)};
    static constexpr std::array<Vec3, 6> kUp{Vec3(0, 1, 0), Vec3(0, 1, 0), Vec3(0, 0, -1),
                                             Vec3(0, 0, 1), Vec3(0, 1, 0), Vec3(0, 1, 0)};
    const u32 resolution = captureCube->getDesc().width;
    for (usize i = 0; i < captures.size(); ++i)
    {
        const ReflectionProbeCapture& capture = captures[i];
        for (u32 face = 0; face < 6; ++face)
        {
            RenderView faceView;
            faceView.view = glm::lookAt(capture.position, capture.position + kForward[face], kUp[face]);
            faceView.projection =
                perspectiveReversedZ(std::numbers::pi_v<f32> * 0.5f, 1.0f, capture.nearPlane);
            faceView.position = capture.position;
            faceView.deltaSeconds = view.deltaSeconds;
            faceView.layerMask = capture.layers;
            faceView.lodPixelError = view.lodPixelError;
            faceView.lodFadeSeconds = 0.0f;
            faceView.hiddenEntities = view.hiddenEntities;
            faceView.animation = view.animation;
            faceView.decals = view.decals;
            faceView.cameraCut = true;
            captureRenderer->render(commandList, captureTarget, world, faceView, jobs);
            nvrhi::ITexture* source = captureRenderer->viewTargets().hdr;
            if (source != captureFaceSource)
            {
                captureFaceSet = probeBaker.createCaptureFaceSet(source, captureCube);
                captureFaceSource = source;
            }
            EnvironmentBaker::captureFace(commandList, probeBaker.captureFacePipeline(), captureFaceSet,
                                          resolution, face);
        }
        std::vector<nvrhi::BindingSetHandle>& prefilterSets = probePrefilterSets[capture.slot];
        if (prefilterSets.empty())
        {
            prefilterSets = probeBaker.createPrefilterSets(captureCube, probeCubes, capture.slot * 6);
        }
        probeBaker.prefilterCapture(commandList, captureDownsampleSets, prefilterSets, resolution, resolution,
                                    kProbePrefilterSamples);
        probeScheduler.markCaptured(i);
        ++stats.reflectionProbeCaptures;
    }
    commandList->endMarker();
}

void SceneRenderer::Impl::updateIrradianceVolumes(World& world, nvrhi::ICommandList* commandList)
{
    ILL_PROFILE_SCOPE();
    volumeSet.beginFrame();
    if (desc.irradianceVolumes.enabled && !volumeResourcesFailed)
    {
        world.query<const Transform, const IrradianceVolume, const RenderIrradianceVolume>()
            .without<Inactive>()
            .each([&](Entity entity, const Transform& transform, const IrradianceVolume& volume,
                      const RenderIrradianceVolume& baked) {
                volumeSet.add(entity, transform, volume, baked.data);
            });
    }
    if (!volumeSet.update())
    {
        return;
    }
    const UVec3 shSize = volumeSet.shAtlasSize();
    const UVec2 distanceSize = volumeSet.distanceAtlasSize();
    if (volumeSet.probes() > 0 &&
        (volumeSh->getDesc().width != shSize.x || volumeSh->getDesc().height != shSize.y ||
         volumeSh->getDesc().depth != shSize.z || volumeDistance->getDesc().width != distanceSize.x ||
         volumeDistance->getDesc().height != distanceSize.y))
    {
        nvrhi::TextureDesc shDesc;
        shDesc.dimension = nvrhi::TextureDimension::Texture3D;
        shDesc.width = shSize.x;
        shDesc.height = shSize.y;
        shDesc.depth = shSize.z;
        shDesc.format = kHdrFormat;
        shDesc.debugName = "Irradiance volume SH";
        shDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
        nvrhi::TextureDesc distanceDesc;
        distanceDesc.width = distanceSize.x;
        distanceDesc.height = distanceSize.y;
        distanceDesc.format = nvrhi::Format::RG16_FLOAT;
        distanceDesc.debugName = "Irradiance volume distances";
        distanceDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
        nvrhi::TextureHandle sh = device->createTexture(shDesc);
        nvrhi::TextureHandle distances = device->createTexture(distanceDesc);
        if (!sh || !distances)
        {
            ILL_LOG_ERROR("Render", "SceneRenderer: cannot create the irradiance volume atlases");
            volumeResourcesFailed = true;
            volumeSet.beginFrame();
            static_cast<void>(volumeSet.update());
            return;
        }
        volumeSh = sh;
        volumeDistance = distances;
        volumePlaceholdersCleared = true;
        viewSets.clear();
    }
    if (volumeSet.probes() == 0)
    {
        return;
    }
    commandList->writeTexture(volumeSh, 0, 0, volumeSet.shTexels().data(), static_cast<usize>(shSize.x) * 8u,
                              static_cast<usize>(shSize.x) * shSize.y * 8u);
    commandList->writeTexture(volumeDistance, 0, 0, volumeSet.distanceTexels().data(),
                              static_cast<usize>(distanceSize.x) * 4u);
    ++stats.irradianceVolumeUploads;
}

void SceneRenderer::Impl::updateAtmosphere(nvrhi::ICommandList* commandList, const SkyAtmosphere& atmosphere,
                                           const SkyAtmosphereState& sky)
{
    ILL_PROFILE_SCOPE();
    const u32 resolution = std::bit_floor(std::clamp(atmosphere.lightingResolution, 16u, 256u));
    if (atmosphereEnvironment.index == 0 || resolution != atmosphereResolution)
    {
        if (atmosphereEnvironment.index != 0)
        {
            resources->releaseEnvironment(atmosphereEnvironment);
        }
        atmosphereEnvironment =
            resources->createAtmosphereEnvironment(resolution, resolution, "SkyAtmosphere");
        atmosphereResolution = resolution;
        atmosphereDrawn = false;
    }
    // A still sky is drawn once; a moving one every frame (a few small compute passes).
    if (atmosphereDrawn && sky.atmosphere == atmosphereLast)
    {
        return;
    }
    resources->updateAtmosphereEnvironment(commandList, atmosphereEnvironment, sky.atmosphere,
                                           atmosphereIrradiance(sky.atmosphere));
    atmosphereLast = sky.atmosphere;
    atmosphereDrawn = true;
    ++stats.atmosphereUpdates;
}

void SceneRenderer::Impl::sortShadowCasters(std::span<u32> order, u32 shadowView) const
{
    std::sort(order.begin(), order.end(), [&](u32 a, u32 b) {
        const DrawItem& x = items[a];
        const DrawItem& y = items[b];
        if (shadowMaterial(x) != shadowMaterial(y))
        {
            return shadowMaterial(x) < shadowMaterial(y);
        }
        if (x.mesh != y.mesh)
        {
            return x.mesh < y.mesh;
        }
        if (x.submesh != y.submesh)
        {
            return x.submesh < y.submesh;
        }
        if (x.lodIn(shadowView) != y.lodIn(shadowView))
        {
            return x.lodIn(shadowView) < y.lodIn(shadowView);
        }
        return x.fadingIn(shadowView) < y.fadingIn(shadowView);
    });
}

std::span<const ShadowClusters::Cluster> SceneRenderer::Impl::pointClusters(const DrawItem& item,
                                                                            u32 shadowView) const noexcept
{
    if (shadowView < kMaxShadowCascades || item.isSkinned() ||
        (item.material->moves && item.material->moveReach <= 0.0f))
    {
        return {};
    }
    return item.mesh->clusters.of(item.submesh, item.lodIn(shadowView));
}

ShadowClusterTest SceneRenderer::Impl::pointClusterTest(const DrawItem& item, u32 shadowView) const noexcept
{
    const u32 face = shadowView - kMaxShadowCascades;
    const u32 light = face / kPointShadowFaces;
    const f32 moveReach = item.material->moves ? item.material->moveReach : 0.0f;
    const f32 reach =
        glm::length(item.bounds.center - pointShadows[light].position) + item.bounds.radius + moveReach;
    return ShadowClusterTest(pointFaceFrusta[face], pointCasters[light], pointCasterMargin(light, reach),
                             item.instance.world, moveReach);
}

u32 SceneRenderer::Impl::drawShadows(nvrhi::ICommandList* commandList, std::span<const u32> order,
                                     u32 instanceOffset, u32 shadowView, nvrhi::IFramebuffer* framebuffer,
                                     nvrhi::IBindingSet* bindings, const nvrhi::Rect* scissor)
{
    u32 drawCalls = 0;
    const bool point = shadowView >= kMaxShadowCascades;
    const nvrhi::Viewport viewport = framebuffer->getFramebufferInfo().getViewport();
    const u32 count = static_cast<u32>(order.size());
    u32 begin = 0;
    while (begin < count)
    {
        const DrawItem& first = items[order[begin]];
        const RenderResources::GpuMaterial* own = shadowMaterial(first); // nullptr: any material will do
        u32 end = begin + 1;
        // A skinned caster draws alone, from its own vertices.
        while (end < count && !first.isSkinned())
        {
            const DrawItem& next = items[order[end]];
            if (shadowMaterial(next) != own || next.mesh != first.mesh || next.submesh != first.submesh ||
                next.lodIn(shadowView) != first.lodIn(shadowView) ||
                next.fadingIn(shadowView) != first.fadingIn(shadowView) || next.isSkinned())
            {
                break;
            }
            ++end;
        }
        // Cross-fading casters dither in the material's fragment shader; the others write depth only.
        const MaterialFragment fragment = own != nullptr && own->alphaMode == AlphaMode::Mask
                                              ? MaterialFragment::Mask
                                          : first.fadingIn(shadowView) ? MaterialFragment::Opaque
                                                                       : MaterialFragment::Engine;
        nvrhi::IGraphicsPipeline* pipeline = materialPipeline(
            own != nullptr ? own->shader : resources->standardShader().index,
            point ? MaterialPipeline::PointShadow : MaterialPipeline::Shadow, fragment, false);
        if (pipeline == nullptr)
        {
            begin = end;
            continue;
        }
        nvrhi::GraphicsState state;
        state.pipeline = pipeline;
        state.framebuffer = framebuffer;
        // The others draw with the standard shader's default parameters, without wind.
        state.bindings = {bindings, own != nullptr
                                        ? surfaceBindingSet(*own)
                                        : resources->defaultBindingSet(resources->standardShader())};
        state.vertexBuffers = {vertexBinding(first), colorBinding(first)};
        state.indexBuffer =
            nvrhi::IndexBufferBinding().setBuffer(resources->indexPool()).setFormat(nvrhi::Format::R32_UINT);
        state.viewport.addViewportAndScissorRect(viewport);
        if (scissor != nullptr)
        {
            state.viewport.scissorRects[0] = *scissor;
        }
        commandList->setGraphicsState(state);
        const SubmeshLod range = first.mesh->submeshes[first.submesh].level(first.lodIn(shadowView));
        const auto drawInstances = [&](u32 from, u32 to, u32 indexOffset, u32 indexCount) {
            const ShadowPush push{instanceOffset + from, shadowView};
            commandList->setPushConstants(&push, sizeof(push));
            commandList->drawIndexed(nvrhi::DrawArguments()
                                         .setVertexCount(indexCount)
                                         .setInstanceCount(to - from)
                                         .setStartIndexLocation(first.mesh->indexOffset + indexOffset)
                                         .setStartVertexLocation(baseVertex(first)));
            ++drawCalls;
            stats.pointShadowTriangles += point ? static_cast<u64>(indexCount / 3) * (to - from) : 0u;
        };
        // Of large casters of point lights only the clusters that the face and the view need are drawn, one
        // caster at a time; those that it saves little stay together.
        const std::span<const ShadowClusters::Cluster> clusters = pointClusters(first, shadowView);
        u32 whole = begin; // of the casters before i, those from here on are still to be drawn whole
        const auto drawWhole = [&](u32 to) {
            if (whole < to)
            {
                drawInstances(whole, to, range.indexOffset, range.indexCount);
            }
        };
        for (u32 i = begin; i < end && !clusters.empty(); ++i)
        {
            const ShadowClusterTest test = pointClusterTest(items[order[i]], shadowView);
            if (!countShadowRuns(clusters, test).worthwhile(range.indexCount))
            {
                continue;
            }
            drawWhole(i);
            whole = i + 1;
            forEachShadowRun(clusters, test, [&](u32 indexOffset, u32 indexCount) {
                drawInstances(i, i + 1, indexOffset, indexCount);
            });
        }
        drawWhole(end);
        begin = end;
    }
    return drawCalls;
}

void SceneRenderer::Impl::forgetStillCasters() noexcept
{
    stillCount = 0;
    for (MotionEntry& entry : motionHistory)
    {
        entry.stillSlot = kNotStill;
        entry.stillFrames = 0;
        entry.casterFrame = 0;
    }
    for (ShadowCascadeCache& cache : shadowCaches)
    {
        cache.invalidate();
    }
}

void SceneRenderer::Impl::placeCascades(const RenderView& view, Vec3 lightDirection)
{
    cascadeDirections.fill(lightDirection);
    cascades = computeShadowCascades(view.view, view.projection, lightDirection, desc.shadows);
    // While the light turns fast or a zoom changes the size of the cascades, the caches would be drawn whole
    // in every frame: that costs more than the casters over the view.
    bool steady = shadowDirections.follows(lightDirection, desc.shadows.cachedLightStep);
    for (u32 c = 0; c < kMaxShadowCascades; ++c)
    {
        const f32 size = c < cascades.count ? cascades.cascades[c].worldSize : 0.0f;
        steady = steady && size == cascadeSizes[c];
        cascadeSizes[c] = size;
    }
    shadowCaching = shadowCacheMap != nullptr && stillCount.load() > 0 && steady;
    if (!shadowCaching)
    {
        for (ShadowCascadeCache& cache : shadowCaches)
        {
            cache.invalidate();
        }
        return;
    }
    cascadeDirections = shadowDirections.update(std::span(shadowCaches).first(cascades.count), lightDirection,
                                                desc.shadows.cachedLightStep);
    for (u32 c = 0; c < cascades.count; ++c)
    {
        ShadowCascade& cascade = cascades.cascades[c];
        if (cascadeDirections[c] != lightDirection)
        {
            cascade = computeShadowCascades(view.view, view.projection, cascadeDirections[c], desc.shadows)
                          .cascades[c];
        }
        cascade = shadowCaches[c].place(cascade, cascadeDirections[c]);
    }
}

void SceneRenderer::Impl::gatherShadowCacheDraws()
{
    ILL_PROFILE_SCOPE_N("SceneRenderer::gatherShadowCacheDraws");
    shadowCacheDraws.clear();
    shadowCacheOrder.clear();
    // Casters that changed or left: their texels are drawn again without them.
    u32 used = stillCount.load();
    for (u32 i = 0; i < used;)
    {
        if (stillCasters[i].seen == casterFrame)
        {
            ++i;
            continue;
        }
        for (u32 c = 0; c < cascades.count && shadowCaching && stillCasters[i].drawn; ++c)
        {
            shadowCaches[c].markDirty(stillCasters[i].bounds);
        }
        --used;
        if (i != used)
        {
            stillCasters[i] = stillCasters[used];
            // The last one may itself have left; then its entry no longer refers to it.
            MotionEntry& entry = motionHistory[stillCasters[i].instance.extra[1]];
            if (entry.stillSlot == used)
            {
                entry.stillSlot = i;
            }
        }
    }
    stillCount = used;
    stats.cachedShadowCasters = shadowCaching ? used : 0u;
    if (!shadowCaching)
    {
        return;
    }
    usize itemCount = shadowCacheItems;
    for (u32 c = 0; c < cascades.count; ++c)
    {
        const ShadowCascadeCache& cache = shadowCaches[c];
        const auto firstDraw = static_cast<u32>(shadowCacheDraws.size());
        const auto addPieces = [&](const ShadowTexelRect& rect, bool clear) {
            std::array<ShadowCachePiece, ShadowCascadeCache::kTiles> pieces;
            const u32 count = cache.split(rect, pieces);
            for (u32 i = 0; i < count; ++i)
            {
                shadowCacheDraws.push_back(ShadowCacheDraw{pieces[i], c, clear, 0, 0});
            }
        };
        for (const ShadowTexelRect& rect : cache.rects())
        {
            addPieces(rect, true);
        }
        ShadowTexelRect added;
        for (u32 i = 0; i < used; ++i)
        {
            if (!stillCasters[i].drawn)
            {
                const ShadowTexelRect rect = cache.cover(stillCasters[i].bounds);
                added = rect.empty() ? added : (added.empty() ? rect : added.hull(rect));
            }
        }
        // Casters that have just become still are drawn over what is there, unless all of it is drawn anyway.
        const bool everything = !cache.rects().empty() && cache.rects().front().contains(cache.region());
        if (!added.empty() && !everything)
        {
            addPieces(added, false);
        }
        if (firstDraw == shadowCacheDraws.size())
        {
            continue;
        }
        stillItems.assign(used, kNotStill);
        stillCovers.resize(used);
        for (u32 i = 0; i < used; ++i)
        {
            stillCovers[i] = cache.cover(stillCasters[i].bounds);
        }
        for (usize d = firstDraw; d < shadowCacheDraws.size(); ++d)
        {
            ShadowCacheDraw& draw = shadowCacheDraws[d];
            draw.begin = static_cast<u32>(shadowCacheOrder.size());
            for (u32 i = 0; i < used; ++i)
            {
                const StillCaster& caster = stillCasters[i];
                if ((!draw.clear && caster.drawn) || stillCovers[i].intersection(draw.piece.light).empty())
                {
                    continue;
                }
                if (stillItems[i] == kNotStill)
                {
                    const RenderResources::GpuMesh* mesh = resources->mesh(caster.mesh);
                    const f32 error = kCachedLodTexels * caster.lodBias;
                    const u32 lod = error > 0.0f ? selectLod(mesh->submeshes[caster.submesh],
                                                             caster.scale / cache.texel(), error)
                                                 : 0u;
                    if (items.size() <= itemCount)
                    {
                        items.resize(itemCount + 1);
                    }
                    items[itemCount] = DrawItem{caster.instance,
                                                mesh,
                                                resources->material(caster.material),
                                                caster.submesh,
                                                lod,
                                                0u,
                                                0.0f,
                                                caster.bounds,
                                                kRigid};
                    items[itemCount].instance.extra[3] = lodFadeCode(lod, 1.0f, false, false);
                    stillItems[i] = static_cast<u32>(itemCount++);
                }
                shadowCacheOrder.push_back(stillItems[i]);
            }
            draw.end = static_cast<u32>(shadowCacheOrder.size());
            sortShadowCasters(std::span(shadowCacheOrder).subspan(draw.begin), 0);
        }
    }
    for (u32 i = 0; i < used; ++i)
    {
        stillCasters[i].drawn = true;
    }
    stats.shadowCacheCasters = static_cast<u32>(shadowCacheOrder.size());
    stats.shadowCasters += stats.shadowCacheCasters;
}

void SceneRenderer::Impl::drawShadowCaches(nvrhi::ICommandList* commandList,
                                           const GpuViewConstants& constants, u32 instanceOffset)
{
    u32 written = kMaxShadowCascades; // the cascade whose tile matrices are in the constants
    for (const ShadowCacheDraw& draw : shadowCacheDraws)
    {
        cascadeCopied[draw.cascade] = false;
        const ShadowTexelRect& pixels = draw.piece.pixels;
        const nvrhi::Rect scissor(static_cast<int>(pixels.left), static_cast<int>(pixels.right),
                                  static_cast<int>(pixels.top), static_cast<int>(pixels.bottom));
        nvrhi::IFramebuffer* framebuffer = shadowCacheFramebuffers[draw.cascade];
        if (draw.clear)
        {
            nvrhi::GraphicsState state;
            state.pipeline = shadowClearPipeline;
            state.framebuffer = framebuffer;
            state.viewport.addViewportAndScissorRect(framebuffer->getFramebufferInfo().getViewport());
            state.viewport.scissorRects[0] = scissor;
            commandList->setGraphicsState(state);
            commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
        }
        if (draw.begin == draw.end)
        {
            continue;
        }
        if (written != draw.cascade)
        {
            written = draw.cascade;
            GpuViewConstants tiles = constants;
            for (u32 tile = 0; tile < ShadowCascadeCache::kTiles; ++tile)
            {
                tiles.cascades[tile].viewProjection = shadowCaches[draw.cascade].tileMatrix(tile);
            }
            commandList->writeBuffer(shadowCacheConstants, &tiles, sizeof(tiles));
        }
        stats.shadowDrawCalls +=
            drawShadows(commandList, std::span(shadowCacheOrder).subspan(draw.begin, draw.end - draw.begin),
                        instanceOffset + draw.begin, draw.piece.tile, framebuffer, shadowCacheSet, &scissor);
    }
}

void SceneRenderer::Impl::copyCachedCascade(nvrhi::ICommandList* commandList, u32 cascade)
{
    const ShadowCascadeCache& cache = shadowCaches[cascade];
    if (!cascadeCopied[cascade] || cache.moved())
    {
        std::array<ShadowCachePiece, ShadowCascadeCache::kTiles> pieces;
        const u32 count = cache.split(cache.window(), pieces);
        for (u32 i = 0; i < count; ++i)
        {
            const ShadowCachePiece& piece = pieces[i];
            nvrhi::TextureSlice from;
            from.x = static_cast<u32>(piece.pixels.left);
            from.y = static_cast<u32>(piece.pixels.top);
            from.width = static_cast<u32>(piece.pixels.right - piece.pixels.left);
            from.height = static_cast<u32>(piece.pixels.bottom - piece.pixels.top);
            from.arraySlice = cascade;
            nvrhi::TextureSlice to = from;
            to.x = static_cast<u32>(piece.light.left - cache.window().left);
            to.y = static_cast<u32>(piece.light.top - cache.window().top);
            commandList->copyTexture(shadowMap, to, shadowCacheMap, from);
        }
    }
    // Moving casters are drawn on the copy next.
    cascadeCopied[cascade] = shadowOrders[cascade].empty();
}

SceneRenderer::SceneRenderer()
    : m_impl(std::make_unique<Impl>())
{
}

SceneRenderer::~SceneRenderer() = default;

bool SceneRenderer::Impl::setup(RenderDevice& renderDeviceRef, RenderResources& resourcesRef,
                                const SceneRendererDesc& settings)
{
    renderDevice = &renderDeviceRef;
    device = renderDeviceRef.device();
    resources = &resourcesRef;
    desc = settings;
    multiDrawIndirect = renderDeviceRef.gpu().multiDrawIndirect;
    wireframeSupported = renderDeviceRef.gpu().wireframe;
    timings.available = settings.gpuTimers && renderDeviceRef.gpu().timestamps;
    setStorageLimits(renderDeviceRef.gpu());
    if (timings.available)
    {
        for (auto& frame : timerRing)
        {
            for (auto& query : frame.passes)
            {
                query = device->createTimerQuery();
                timings.available = timings.available && query != nullptr;
            }
        }
    }
    if (!initialize())
    {
        ILL_LOG_ERROR("Render", "SceneRenderer: pipeline creation failed");
        return false;
    }
    return captureView || !settings.reflectionProbes.enabled || createCaptureRenderer();
}

std::unique_ptr<SceneRenderer> SceneRenderer::create(RenderDevice& device, RenderResources& resources,
                                                     const SceneRendererDesc& desc)
{
    std::unique_ptr<SceneRenderer> renderer(new SceneRenderer());
    if (!renderer->m_impl->setup(device, resources, desc))
    {
        return nullptr;
    }
    return renderer;
}

void SceneRenderer::render(nvrhi::ICommandList* commandList, nvrhi::ITexture* colorTarget, World& world,
                           const RenderView& view, JobSystem* jobs)
{
    ILL_PROFILE_SCOPE();
    Impl& impl = *m_impl;
    impl.stats = RenderStats{};
    impl.advanceClock(view);
    std::erase_if(impl.retired,
                  [&](const Impl::RetiredTargets& old) { return impl.device->pollEventQuery(old.done); });
    if (impl.motionWorld != &world || view.cameraCut)
    {
        resetTemporalHistory();
        if (impl.motionWorld != &world)
        {
            impl.forgetStillCasters();
        }
        impl.motionWorld = &world;
    }
    // Probe uploads come first, so captures that sample probes see them; captures draw whole views of their
    // own before this view starts.
    impl.gatherReflectionProbes(world, view);
    impl.uploadReflectionProbes(commandList);
    impl.captureReflectionProbes(commandList, world, view, jobs);
    impl.updateIrradianceVolumes(world, commandList);
    if (!impl.updateShadowResources())
    {
        ILL_LOG_ERROR("Render", "SceneRenderer: cannot create shadow resources");
        return;
    }
    nvrhi::IFramebuffer* outputFramebuffer = impl.outputFramebufferFor(colorTarget);
    nvrhi::IFramebuffer* framebuffer = impl.sceneFramebuffer;
    PostProcessSettings post = impl.desc.post;
    if (impl.debugView != RenderDebugView::Lit)
    {
        post.temporalAntiAliasing.enabled = false;
        post.bloom.enabled = false;
        post.reflections.enabled = false;
    }

    // With TAA the projection moves by a sub-pixel offset every frame; culling and shadows use the
    // unjittered one.
    const Vec2 size(static_cast<f32>(colorTarget->getDesc().width),
                    static_cast<f32>(colorTarget->getDesc().height));
    const Mat4 projection = post.temporalAntiAliasing.enabled
                                ? jitterProjection(view.projection, temporalJitter(impl.frameIndex), size)
                                : view.projection;

    GpuViewConstants constants{};
    constants.viewProjection = projection * view.view;
    constants.inverseViewProjection = glm::inverse(constants.viewProjection);
    constants.cameraPosition = Vec4(view.position, 0.0f);
    constants.cameraForward = Vec4(-view.view[0][2], -view.view[1][2], -view.view[2][2], 0.0f);
    constants.unjitteredViewProjection = view.projection * view.view;
    constants.previousViewProjection =
        impl.cameraHistoryValid ? impl.previousViewProjection : constants.unjitteredViewProjection;
    // The noise of soft shadows, contact shadows and reflections moves every frame only where temporal
    // anti-aliasing averages it; otherwise it stays still, as the ambient occlusion's does.
    const u32 noiseFrame = post.temporalAntiAliasing.enabled ? impl.frameIndex % 1024u : 0u;
    constants.effects = Vec4(post.ambientOcclusion.enabled ? 1.0f : 0.0f, static_cast<f32>(impl.debugView),
                             view.projection[3][3], static_cast<f32>(noiseFrame));
    // Screen-space reflections read the last frame's colour, so they start in the second frame of a view.
    const ScreenSpaceReflectionSettings& reflections = post.reflections;
    const bool reflecting = reflections.enabled && impl.previousColorValid;
    constants.reflections = Vec4(reflecting ? 1.0f : 0.0f, std::clamp(reflections.maxRoughness, 0.0f, 1.0f),
                                 std::max(reflections.maxDistance, 0.0f),
                                 static_cast<f32>(std::clamp(reflections.steps, 4u, 128u)));
    f32 reflectionIntensity = 1.0f;
    bool foundEffects = false;
    world.query<const PostEffects>().without<Inactive>().each([&](const PostEffects& effects) {
        if (!foundEffects)
        {
            foundEffects = true;
            reflectionIntensity = std::isfinite(effects.reflectionIntensity)
                                      ? std::clamp(effects.reflectionIntensity, 0.0f, 1.0f)
                                      : 1.0f;
        }
    });
    constants.reflectionParams = Vec4(std::max(reflections.thickness, 0.0f), reflectionIntensity,
                                      reflections.enabled ? 1.0f : 0.0f, 0.0f);
    // The first active SkyAtmosphere draws the sky and its sun or moon is the main light.
    const SkyAtmosphere* atmosphere = nullptr;
    world.query<const SkyAtmosphere>().without<Inactive>().each([&](const SkyAtmosphere& candidate) {
        if (atmosphere == nullptr)
        {
            atmosphere = &candidate;
        }
    });
    const SkyAtmosphereState sky =
        atmosphere != nullptr ? evaluateSkyAtmosphere(*atmosphere) : SkyAtmosphereState{};
    f32 angularDiameter = 0.0f;
    const i32 shadowedLight =
        impl.gatherLights(world, view, post.contactShadows, constants, angularDiameter, atmosphere, sky);
    const ContactShadowSettings& contact = post.contactShadows;
    const bool contactShadows = contact.enabled && impl.contactShadowLights > 0 && contact.length > 0.0f &&
                                std::isfinite(contact.length);
    // Infinity means no limit; the shader divides by the distance, so it must be finite.
    const f32 contactDistance =
        std::isnan(contact.maxDistance) ? 0.0f : std::clamp(contact.maxDistance, 0.0f, 1e30f);
    constants.contactShadows =
        contactShadows ? Vec4(static_cast<f32>(std::clamp(contact.steps, 8u, 32u)), contact.length,
                              std::isfinite(contact.thickness) ? std::max(contact.thickness, 0.0f) : 0.0f,
                              contactDistance)
                       : Vec4(0.0f);
    const f32 pixelSize = 2.0f / (std::max(std::abs(view.projection[1][1]), 1e-6f) * size.y);
    constants.pixelFootprint =
        view.projection[3][3] != 0.0f ? Vec4(0.0f, pixelSize, 0.0f, 0.0f) : Vec4(pixelSize, 0.0f, 0.0f, 0.0f);
    setWind(world, constants);
    setShaderGlobals(world, constants);
    // The first active VolumetricFog fills the air; diagnostic views show the surfaces without it.
    VolumetricFogRenderer::Frame fogFrame;
    if (impl.debugView == RenderDebugView::Lit)
    {
        world.query<const VolumetricFog>().without<Inactive>().each([&fogFrame](const VolumetricFog& fog) {
            if (fogFrame.fog == nullptr)
            {
                fogFrame.fog = &fog;
            }
        });
    }
    fogFrame.inverseViewProjection = glm::inverse(constants.unjitteredViewProjection);
    fogFrame.cameraPosition = view.position;
    fogFrame.cameraForward = Vec3(constants.cameraForward);
    fogFrame.frameIndex = impl.frameIndex;
    constants.fog = impl.fog.prepare(fogFrame);
    constants.fogScreen = Vec4(1.0f / size.x, 1.0f / size.y, size.x, size.y);
    impl.stats.fogFroxels = impl.fog.froxels();
    if (impl.fog.takeVolumeChanged())
    {
        impl.viewSets.clear();
    }

    // Particles face the camera: its right and up axes are the first two rows of the view matrix.
    ParticleRenderer::View particleView{.viewProjection = constants.viewProjection,
                                        .projection = projection,
                                        .position = view.position,
                                        .forward = Vec3(constants.cameraForward),
                                        .right = Vec3(view.view[0][0], view.view[1][0], view.view[2][0]),
                                        .up = Vec3(view.view[0][1], view.view[1][1], view.view[2][1])};
    particleView.fogVolume = impl.fog.volume();
    particleView.fog = constants.fog;
    particleView.fogScreen = constants.fogScreen;
    impl.stats.particles = impl.particles.prepare(world, particleView);

    // Shadow cascades for the first shadow-casting directional light.
    const ShadowSettings& shadowSettings = impl.desc.shadows;
    impl.cascades = ShadowCascades{};
    impl.shadowCaching = false;
    if (shadowSettings.enabled && shadowedLight >= 0)
    {
        const Vec3 lightDirection = Vec3(constants.directional[shadowedLight].direction);
        impl.placeCascades(view, lightDirection);
        for (u32 c = 0; c < impl.cascades.count; ++c)
        {
            const ShadowCascade& cascade = impl.cascades.cascades[c];
            constants.cascades[c] = GpuShadowCascade{
                cascade.viewProjection, Vec4(cascade.splitFar, cascade.worldSize, cascade.depthRange, 0.0f)};
        }
        constants.shadow =
            Vec4(static_cast<f32>(impl.cascades.count), static_cast<f32>(shadowedLight),
                 std::tan(angularDiameter * 0.5f), static_cast<f32>(std::max(shadowSettings.resolution, 1u)));
        constants.shadowBias = Vec4(shadowSettings.depthBias, shadowSettings.normalBias,
                                    std::max(shadowSettings.maxDistance, 1e-3f), 0.0f);
    }
    else
    {
        // No cascades; the light index is out of range so no light is treated as shadowed.
        constants.shadow = Vec4(0.0f, static_cast<f32>(kMaxDirectionalLights), 0.0f, 1.0f);
    }
    impl.selectPointShadows(view, constants);
    impl.stats.shadowedPointLights = impl.pointShadowCount;
    impl.prepareCasterVolumes(view, constants);
    impl.lightClusters.build(view.view, view.projection, impl.localLightBounds);
    impl.stats.clusterLightsDropped = impl.lightClusters.droppedIndices();

    impl.targets = RenderViewTargets{impl.depth,
                                     impl.ids,
                                     impl.hdr,
                                     impl.motion,
                                     UVec2(colorTarget->getDesc().width, colorTarget->getDesc().height),
                                     UVec2(colorTarget->getDesc().width, colorTarget->getDesc().height),
                                     constants.viewProjection,
                                     constants.unjitteredViewProjection};
    if (impl.desc.backgroundPipelines)
    {
        impl.updateWarmups(world, jobs);
    }
    impl.cull(world, view, size.y, jobs);
    const u32 visibleCount = impl.stats.visible;
    impl.gatherDecals(world, view, jobs);
    if (impl.decalBufferPass)
    {
        impl.ensureDecalBuffer();
    }
    constants.decals = impl.decalBufferPass ? 1u : 0u;

    // Bindless rendering draws the batches of each pipeline with one multi-draw; materials vary per instance.
    // The prepass of alpha-tested and cross-fading surfaces evaluates their material and binds it, so their
    // batches keep to one material.
    const bool bindless = impl.desc.bindless && impl.resources->bindless() && impl.multiDrawIndirect;
    const auto tested = [](const DrawItem& item) {
        return item.material->alphaMode == AlphaMode::Mask || item.fading();
    };
    const auto boundPrepass = [&](const DrawItem& item) {
        return !bindless || tested(item);
    };
    // Rigid opaque and masked items first, grouped by shader, pipeline state, material where it is bound, and
    // mesh; then skinned opaque ones, drawn one by one from their own vertices; then blended items back to
    // front.
    const auto region = [](const DrawItem& item) {
        return item.material->alphaMode == AlphaMode::Blend ? 2u : (item.isSkinned() ? 1u : 0u);
    };
    const auto pipelineKey = [&](const DrawItem& item) {
        return (static_cast<u64>(item.material->shader) << 8) | (item.material->doubleSided ? 16u : 0u) |
               (static_cast<u32>(item.material->alphaMode) << 1) | (tested(item) ? 1u : 0u);
    };
    std::sort(impl.cameraOrder.begin(), impl.cameraOrder.end(), [&](u32 a, u32 b) {
        const DrawItem& x = impl.items[a];
        const DrawItem& y = impl.items[b];
        if (region(x) != region(y))
        {
            return region(x) < region(y);
        }
        if (region(x) == 2)
        {
            return x.distanceSquared > y.distanceSquared;
        }
        if (pipelineKey(x) != pipelineKey(y))
        {
            return pipelineKey(x) < pipelineKey(y);
        }
        if (boundPrepass(x) && x.material != y.material)
        {
            return x.material < y.material;
        }
        if (x.mesh != y.mesh)
        {
            return x.mesh < y.mesh;
        }
        if (x.submesh != y.submesh)
        {
            return x.submesh < y.submesh;
        }
        if (x.lod != y.lod)
        {
            return x.lod < y.lod;
        }
        return x.fading() < y.fading();
    });

    // Instance data: the camera's instances, then each shadow view's casters.
    std::array<u32, kShadowViews> shadowOffsets{};
    u32 instanceCount = visibleCount;
    for (u32 v = 0; v < kShadowViews; ++v)
    {
        if (!impl.shadowViewActive(v))
        {
            continue;
        }
        impl.sortShadowCasters(impl.shadowOrders[v], v);
        shadowOffsets[v] = instanceCount;
        const auto casters = static_cast<u32>(impl.shadowOrders[v].size());
        instanceCount += casters;
        (v < kMaxShadowCascades ? impl.stats.shadowCasters : impl.stats.pointShadowCasters) += casters;
    }
    impl.gatherShadowCacheDraws();
    const u32 shadowCacheOffset = instanceCount;
    instanceCount += static_cast<u32>(impl.shadowCacheOrder.size());
    impl.instances.resize(instanceCount);
    for (usize i = 0; i < impl.shadowCacheOrder.size(); ++i)
    {
        impl.instances[shadowCacheOffset + i] = impl.items[impl.shadowCacheOrder[i]].instance;
    }
    for (u32 i = 0; i < visibleCount; ++i)
    {
        impl.instances[i] = impl.items[impl.cameraOrder[i]].instance;
    }
    for (u32 v = 0; v < kShadowViews; ++v)
    {
        if (!impl.shadowViewActive(v))
        {
            continue;
        }
        const std::vector<u32>& order = impl.shadowOrders[v];
        for (usize i = 0; i < order.size(); ++i)
        {
            const DrawItem& item = impl.items[order[i]];
            GpuInstance& instance = impl.instances[shadowOffsets[v] + i];
            instance = item.instance;
            if (item.fading() && !item.fadingIn(v))
            {
                instance.extra[3] = lodFadeCode(item.lodIn(v), 1.0f, false, false);
            }
        }
    }
    // Grass is placed by the GPU after them. Probe captures leave it out: its thinning follows one camera.
    if (!impl.captureView && impl.desc.maxGrassInstances > 0)
    {
        impl.grass.gather(
            world, *impl.resources, view, static_cast<f32>(size.y), impl.desc.maxGrassInstances,
            [&impl](const RenderResources::GpuMaterial& material) { return impl.surfaceWarm(material); });
    }
    impl.stats.grassFields = impl.grass.fields();
    impl.ensureInstanceCapacity(instanceCount + impl.grass.instances());

    // A SkyAtmosphere draws the sky and lights the scene with it, or with the first SkyLight whose
    // environment is loaded when its `lighting` says so (ADR 0072). Without a SkyAtmosphere that SkyLight
    // provides image-based lighting and the background; without either, the constant ambient light does.
    const SkyLight* skyLight = nullptr;
    EnvironmentHandle environment;
    Quat skyOrientation(1.0f, 0.0f, 0.0f, 0.0f);
    if (atmosphere == nullptr || atmosphere->lighting == SkyAtmosphereLighting::SkyLight)
    {
        world.query<const Transform, const SkyLight, const RenderSky>().without<Inactive>().each(
            [&](const Transform& transform, const SkyLight& light, const RenderSky& gpuSky) {
                if (skyLight == nullptr && gpuSky.environment.index != 0)
                {
                    skyLight = &light;
                    environment = gpuSky.environment;
                    skyOrientation = transform.rotation;
                }
            });
    }
    if (atmosphere != nullptr)
    {
        constants.atmosphere = packAtmosphere(sky.atmosphere);
        // A SkyLight drawn as the background replaces the atmosphere's sky, not its sun or moon.
        const bool atmosphereBackground = skyLight == nullptr || !skyLight->background;
        constants.atmosphereLook = Vec4(std::max(atmosphere->starIntensity, 0.0f) * sky.starVisibility,
                                        static_cast<f32>(std::fmod(impl.viewSeconds, 1.0e5)),
                                        atmosphereBackground ? 1.0f : 0.0f, sky.moonIllumination);
        if (skyLight == nullptr)
        {
            impl.updateAtmosphere(commandList, *atmosphere, sky);
            environment = impl.atmosphereEnvironment;
        }
    }
    const RenderResources::GpuEnvironment& gpuEnvironment = impl.resources->environment(environment);
    const bool lit = skyLight != nullptr || atmosphere != nullptr;
    const f32 skyIntensity =
        skyLight != nullptr ? skyLight->intensity : (atmosphere != nullptr ? 1.0f : 0.0f);
    const ShIrradiance irradiance =
        lit ? gpuEnvironment.irradiance : ShIrradiance::uniform(impl.desc.ambient);
    const f32 irradianceScale = lit ? skyIntensity : 1.0f;
    for (usize i = 0; i < irradiance.coefficients.size(); ++i)
    {
        constants.sh[i] = Vec4(irradiance.coefficients[i] * irradianceScale, 0.0f);
    }
    constants.skyRotation = glm::mat4_cast(glm::inverse(glm::normalize(skyOrientation)));
    constants.sky = Vec4(skyIntensity, static_cast<f32>(gpuEnvironment.specularMips - 1), skyIntensity, 0.0f);
    if (impl.captureCube)
    {
        impl.probeRecordCount = impl.probeScheduler.buildRecords(
            Frustum::fromViewProjection(view.projection * view.view), impl.probeRecords);
    }
    else if (impl.probeSource != nullptr)
    {
        impl.probeRecordCount = impl.probeSource->probeScheduler.writeRecords(
            Frustum::fromViewProjection(view.projection * view.view), impl.probeRecords, impl.probeOrder);
    }
    impl.volumeRecordCount =
        impl.volumeSet.probes() > 0
            ? impl.volumeSet.buildRecords(Frustum::fromViewProjection(view.projection * view.view),
                                          impl.volumeRecords)
            : 0u;
    const UVec2 distanceAtlas = impl.volumeSet.distanceAtlasSize();
    constants.volumes =
        Vec4(static_cast<f32>(impl.volumeRecordCount), 1.0f / static_cast<f32>(distanceAtlas.x),
             1.0f / static_cast<f32>(distanceAtlas.y), 0.0f);
    impl.stats.irradianceVolumes = impl.volumeRecordCount;
    impl.stats.irradianceVolumesDropped = impl.volumeSet.dropped();
    // Each probe's reflection is scaled by the volumes' irradiance at the pixel over theirs at its centre.
    for (u32 i = 0; i < impl.probeRecordCount; ++i)
    {
        GpuReflectionProbe& record = impl.probeRecords[i];
        record.params.w = 0.0f;
        if (impl.volumeRecordCount > 0)
        {
            const Mat3 toBox(record.worldToBox);
            const Vec3 centre = -(glm::transpose(toBox) * Vec3(record.worldToBox[3]));
            record.params.w = impl.volumeSet.averageIrradiance(centre, Vec3(constants.sh[0]));
        }
    }
    constants.probes =
        Vec4(static_cast<f32>(impl.probeRecordCount), static_cast<f32>(impl.probeMips - 1), 0.0f, 0.0f);
    impl.stats.reflectionProbes = impl.probeRecordCount;
    impl.stats.reflectionProbesPending = impl.probeScheduler.pending();
    impl.stats.reflectionProbesDropped = impl.probeScheduler.dropped();
    const bool drawBackground = atmosphere != nullptr || (skyLight != nullptr && skyLight->background);

    // Rigid opaque and masked items come first in the camera order; they form batches of identical
    // (mesh, submesh, material) that the GPU culls and draws indirectly. The items from culledCount on are
    // drawn by the CPU: skinned opaque ones up to opaqueCount, then the blended ones.
    u32 culledCount = 0;
    while (culledCount < visibleCount && region(impl.items[impl.cameraOrder[culledCount]]) == 0)
    {
        ++culledCount;
    }
    u32 opaqueCount = culledCount;
    while (opaqueCount < visibleCount && region(impl.items[impl.cameraOrder[opaqueCount]]) == 1)
    {
        ++opaqueCount;
    }
    u32 firstWater = visibleCount;
    for (u32 i = visibleCount; i > opaqueCount; --i)
    {
        if (impl.items[impl.cameraOrder[i - 1]].material->water)
        {
            firstWater = i - 1;
            ++impl.stats.waterSurfaces;
        }
    }
    const bool water = impl.stats.waterSurfaces > 0;
    const bool depthCopy = post.reflections.enabled || contactShadows || water;
    impl.ensureReflectionTargets(post.reflections.enabled || water, depthCopy);
    impl.cullCandidates.resize(culledCount);
    impl.cullBatches.clear();
    impl.batchStarts.clear();
    for (u32 begin = 0; begin < culledCount;)
    {
        const DrawItem& first = impl.items[impl.cameraOrder[begin]];
        u32 end = begin + 1;
        while (end < culledCount)
        {
            const DrawItem& next = impl.items[impl.cameraOrder[end]];
            const bool sameState = pipelineKey(next) == pipelineKey(first) &&
                                   (!boundPrepass(first) || next.material == first.material);
            if (!sameState || next.mesh != first.mesh || next.submesh != first.submesh ||
                next.lod != first.lod || next.fading() != first.fading())
            {
                break;
            }
            ++end;
        }
        const auto batch = static_cast<u32>(impl.cullBatches.size());
        const SubmeshLod range = first.range();
        impl.cullBatches.push_back(GpuCulling::Batch{
            range.indexCount, first.mesh->indexOffset + range.indexOffset, first.mesh->vertexOffset, begin});
        impl.batchStarts.push_back(begin);
        for (u32 i = begin; i < end; ++i)
        {
            const Sphere& bounds = impl.items[impl.cameraOrder[i]].bounds;
            impl.cullCandidates[i] =
                GpuCulling::Candidate{Vec4(bounds.center, bounds.radius), batch, begin, {}};
        }
        begin = end;
    }
    // Items drawn by the CPU take the draw-list slots after both culling regions.
    impl.blendedSlots.resize(visibleCount - culledCount);
    for (u32 i = culledCount; i < visibleCount; ++i)
    {
        impl.blendedSlots[i - culledCount] = i;
    }
    GpuCulling::Frame cullFrame;
    cullFrame.viewProjection = constants.unjitteredViewProjection;
    cullFrame.previousViewProjection = constants.previousViewProjection;
    cullFrame.occlusion = impl.desc.occlusionCulling;
    cullFrame.firstInstanceOffsets = bindless;
    const u32 cpuSlots = visibleCount - culledCount;
    impl.culling.begin(commandList, impl.cullCandidates, impl.cullBatches,
                       cpuSlots + impl.grass.drawListSlots(), cullFrame);
    const u32 blendedSlotBase = 2 * culledCount;
    const GrassRenderer::Target grassTarget{impl.instanceBuffer, impl.culling.drawList(), instanceCount,
                                            blendedSlotBase + cpuSlots, bindless};
    impl.culling.writeDrawList(commandList, blendedSlotBase, impl.blendedSlots);
    if (impl.culling.takeBuffersChanged() || impl.resourceGeneration != impl.resources->generation())
    {
        impl.viewSets.clear();
        impl.resourceGeneration = impl.resources->generation();
    }
    nvrhi::IBindingSet* viewSet = impl.viewSetFor(environment);

    impl.pollTimers();
    Impl::Timers* timers = nullptr;
    if (impl.timings.available)
    {
        for (auto& frame : impl.timerRing)
        {
            if (frame.sequence == 0)
            {
                timers = &frame;
                break;
            }
        }
    }
    const auto beginPass = [&](usize pass) {
        if (timers)
        {
            commandList->beginTimerQuery(timers->passes[pass]);
        }
    };
    const auto endPass = [&](usize pass) {
        if (timers)
        {
            commandList->endTimerQuery(timers->passes[pass]);
        }
    };
    commandList->beginMarker("SceneRenderer");
    if (!impl.probeCubesCleared && !impl.captureCube && impl.probeSource == nullptr)
    {
        commandList->clearTextureFloat(impl.probeCubes, nvrhi::AllSubresources, nvrhi::Color(0.0f));
        impl.probeCubesCleared = true;
    }
    if (!impl.volumePlaceholdersCleared)
    {
        commandList->clearTextureFloat(impl.volumeSh, nvrhi::AllSubresources, nvrhi::Color(0.0f));
        commandList->clearTextureFloat(impl.volumeDistance, nvrhi::AllSubresources, nvrhi::Color(0.0f));
        impl.volumePlaceholdersCleared = true;
    }
    // The placeholder is cleared once, in a frame that binds it (clears alone do not keep it alive).
    if (!impl.decalPlaceholderCleared && !impl.decalBuffer[0])
    {
        commandList->clearTextureFloat(impl.decalPlaceholder, nvrhi::AllSubresources, nvrhi::Color(0.0f));
        impl.decalPlaceholderCleared = true;
    }
    if (!impl.reflectionPlaceholdersCleared && !(impl.reflectionDepth && impl.previousColor))
    {
        commandList->clearTextureFloat(impl.reflectionPlaceholderDepth, nvrhi::AllSubresources,
                                       nvrhi::Color(0.0f));
        commandList->clearTextureFloat(impl.reflectionPlaceholderColor, nvrhi::AllSubresources,
                                       nvrhi::Color(0.0f));
        impl.reflectionPlaceholdersCleared = true;
    }
    beginPass(5);
    impl.skin(commandList);
    endPass(5);
    commandList->writeBuffer(impl.viewConstants, &constants, sizeof(constants));
    if (!impl.localLights.empty())
    {
        commandList->writeBuffer(impl.localLightBuffer, impl.localLights.data(),
                                 impl.localLights.size() * sizeof(GpuLocalLight));
    }
    commandList->writeBuffer(impl.lightGridBuffer, impl.lightClusters.grid().data(),
                             impl.lightClusters.gridSize() * sizeof(u32));
    if (impl.probeRecordCount > 0)
    {
        commandList->writeBuffer(impl.probeBuffer, impl.probeRecords.data(),
                                 static_cast<usize>(impl.probeRecordCount) * sizeof(GpuReflectionProbe));
    }
    if (impl.volumeRecordCount > 0)
    {
        commandList->writeBuffer(impl.volumeBuffer, impl.volumeRecords.data(),
                                 static_cast<usize>(impl.volumeRecordCount) * sizeof(GpuIrradianceVolume));
    }
    if (instanceCount > 0)
    {
        commandList->writeBuffer(impl.instanceBuffer, impl.instances.data(),
                                 static_cast<usize>(instanceCount) * sizeof(GpuInstance));
    }
    if (impl.decalCount > 0)
    {
        commandList->writeBuffer(impl.decalRecords, impl.decalRecordData.data(),
                                 static_cast<usize>(impl.decalCount) * sizeof(GpuDecalRecord));
    }
    impl.grass.prepare(commandList, *impl.resources, grassTarget);
    PostProcessor::Frame postFrame;
    postFrame.projection = projection;
    postFrame.viewProjection = constants.viewProjection;
    postFrame.previousViewProjection =
        impl.historyValid ? impl.previousViewProjection : view.projection * view.view;
    postFrame.unjitteredViewProjection = constants.unjitteredViewProjection;
    postFrame.cameraPreviousViewProjection = constants.previousViewProjection;
    postFrame.cameraHistoryValid = impl.cameraHistoryValid;
    postFrame.exposure = impl.debugView == RenderDebugView::Lit ? view.exposure : 1.0f;
    postFrame.diagnostic = impl.debugView != RenderDebugView::Lit;
    postFrame.historyValid = impl.historyValid;
    postFrame.frameIndex = impl.frameIndex;
    postFrame.noiseFrame = impl.noiseFrame;
    postFrame.deltaSeconds = view.deltaSeconds;
    world.query<const PostEffects>().without<Inactive>().each(
        [&postFrame, &world, &impl](Entity entity, const PostEffects& effects) {
            if (postFrame.effects == nullptr)
            {
                postFrame.effects = &effects;
                if (const RenderLensDirt* dirt = world.tryGet<RenderLensDirt>(entity))
                {
                    postFrame.lensDirt = impl.resources->texture(dirt->texture);
                }
            }
        });
    world.query<const DepthOfField>().without<Inactive>().each([&postFrame](const DepthOfField& dof) {
        if (postFrame.depthOfField == nullptr)
        {
            postFrame.depthOfField = &dof;
        }
    });
    world.query<const MotionBlur>().without<Inactive>().each([&postFrame](const MotionBlur& blur) {
        if (postFrame.motionBlur == nullptr)
        {
            postFrame.motionBlur = &blur;
        }
    });
    postFrame.lens = view.lens;
    postFrame.shutterAngle = view.shutterAngle;
    postFrame.cameraCut = view.cameraCut;
    postFrame.circleOfConfusionView = impl.debugView == RenderDebugView::CircleOfConfusion;
    impl.post.beginFrame(commandList, postFrame, post);

    beginPass(0);
    if (!impl.shadowCaching)
    {
        commandList->clearDepthStencilTexture(impl.shadowMap, nvrhi::AllSubresources, true, 1.0f, false, 0);
        impl.cascadeCopied = {};
    }
    if (impl.cascades.count > 0)
    {
        commandList->beginMarker("Shadows");
        if (impl.shadowCaching)
        {
            impl.drawShadowCaches(commandList, constants, shadowCacheOffset);
        }
        for (u32 c = 0; c < impl.cascades.count; ++c)
        {
            if (impl.shadowCaching)
            {
                impl.copyCachedCascade(commandList, c);
            }
            impl.stats.shadowDrawCalls +=
                impl.drawShadows(commandList, impl.shadowOrders[c], shadowOffsets[c], c,
                                 impl.shadowFramebuffers[c], impl.shadowSet, nullptr);
        }
        commandList->endMarker();
    }
    if (!impl.pointShadowsCleared)
    {
        commandList->clearDepthStencilTexture(impl.pointShadowMap, nvrhi::AllSubresources, true, 0.0f, false,
                                              0);
        impl.pointShadowsCleared = true;
    }
    if (impl.pointShadowCount > 0)
    {
        commandList->beginMarker("Point light shadows");
        // Reversed depth: 0 is "nothing in the way". Only the faces drawn this frame are read.
        commandList->clearDepthStencilTexture(
            impl.pointShadowMap,
            nvrhi::TextureSubresourceSet(0, 1, 0, impl.pointShadowCount * kPointShadowFaces), true, 0.0f,
            false, 0);
        for (u32 face = 0; face < impl.pointShadowCount * kPointShadowFaces; ++face)
        {
            const u32 shadowView = kMaxShadowCascades + face;
            impl.stats.pointShadowDrawCalls +=
                impl.drawShadows(commandList, impl.shadowOrders[shadowView], shadowOffsets[shadowView],
                                 shadowView, impl.pointShadowFramebuffers[face], impl.shadowSet, nullptr);
        }
        commandList->endMarker();
    }

    endPass(0);
    const nvrhi::Viewport viewport = framebuffer->getFramebufferInfo().getViewport();
    // `first` is the item drawn by a single draw, or the first item of the indirect draws. Pipelines of the
    // bindless kinds read the material table and the texture descriptor array instead of the material's set.
    const auto setDrawState = [&](nvrhi::IGraphicsPipeline* pipeline, bool bindlessMaterials,
                                  nvrhi::IFramebuffer* target, const DrawItem& first,
                                  nvrhi::IBuffer* indirect, u32 slot, u32 flags) {
        nvrhi::GraphicsState state;
        state.pipeline = pipeline;
        state.framebuffer = target;
        const bool skinned = indirect == nullptr && first.isSkinned();
        const u32 previousWindow = skinned ? impl.previousWindows.window(first.skinned) : 0u;
        nvrhi::IBindingSet* itemViewSet = skinned ? impl.viewSetFor(environment, previousWindow) : viewSet;
        if (bindlessMaterials)
        {
            state.bindings = {itemViewSet, impl.resources->bindlessTextures(),
                              impl.resources->bindlessTextureArrays()};
        }
        else
        {
            state.bindings = {itemViewSet, impl.surfaceBindingSet(*first.material)};
        }
        state.vertexBuffers = {impl.vertexBinding(first), impl.colorBinding(first)};
        state.indexBuffer = nvrhi::IndexBufferBinding()
                                .setBuffer(impl.resources->indexPool())
                                .setFormat(nvrhi::Format::R32_UINT);
        state.viewport.addViewportAndScissorRect(viewport);
        state.indirectParams = indirect;
        commandList->setGraphicsState(state);
        const u32 previousVertex =
            skinned ? first.skinned - static_cast<u32>(impl.previousWindows.start(previousWindow)) : 0u;
        const u32 backFaces =
            impl.desc.backFaceMask && !first.material->doubleSided ? kForwardBackFaceMask : 0u;
        const ForwardPush push{slot, flags | backFaces | (skinned ? kForwardSkinned : 0u), previousVertex, 0};
        commandList->setPushConstants(&push, sizeof(push));
    };
    const auto itemAt = [&](u32 index) -> const DrawItem& {
        return impl.items[impl.cameraOrder[index]];
    };
    // One item drawn by the CPU (camera order index `index`, at or after culledCount) with its own vertices
    // and its material's set; returns its triangles.
    const auto drawItem = [&](MaterialPipeline kind, MaterialFragment fragment, nvrhi::IFramebuffer* target,
                              u32 index, u32 flags) -> u64 {
        const DrawItem& item = itemAt(index);
        nvrhi::IGraphicsPipeline* pipeline =
            impl.materialPipeline(item.material->shader, kind, fragment, item.material->doubleSided);
        if (pipeline == nullptr)
        {
            return 0;
        }
        setDrawState(pipeline, false, target, item, nullptr, blendedSlotBase + (index - culledCount), flags);
        const SubmeshLod range = item.range();
        commandList->drawIndexed(nvrhi::DrawArguments()
                                     .setVertexCount(range.indexCount)
                                     .setStartIndexLocation(item.mesh->indexOffset + range.indexOffset)
                                     .setStartVertexLocation(Impl::baseVertex(item)));
        ++impl.stats.drawCalls;
        return range.indexCount / 3;
    };
    // Opaque batches are drawn in groups: with bindless rendering a group is every consecutive batch that
    // `sameGroup` puts with the first, drawn by one multi-draw indirect call; otherwise each batch is its own
    // group.
    const auto batchFirst = [&](u32 batch) -> const DrawItem& {
        return impl.items[impl.cameraOrder[impl.batchStarts[batch]]];
    };
    const auto batchCount = static_cast<u32>(impl.cullBatches.size());
    const auto forEachGroup = [&](auto&& sameGroup, auto&& draw) {
        for (u32 first = 0; first < batchCount;)
        {
            u32 last = first + 1;
            while (bindless && last < batchCount && sameGroup(batchFirst(first), batchFirst(last)))
            {
                ++last;
            }
            draw(first, last - first, batchFirst(first));
            first = last;
        }
    };
    const auto drawGroup = [&](nvrhi::IGraphicsPipeline* pipeline, bool bindlessMaterials,
                               nvrhi::IFramebuffer* target, u32 firstBatch, u32 count, u32 phase, u32 flags) {
        if (pipeline == nullptr)
        {
            return;
        }
        const u32 start = impl.batchStarts[firstBatch];
        // Single draws carry their draw-list offset in a push constant; multi-draws in each draw's
        // first-instance field.
        const u32 slot = bindless ? 0u : (phase == 1 ? 0u : impl.culling.phase2Offset()) + start;
        setDrawState(pipeline, bindlessMaterials, target, batchFirst(firstBatch), impl.culling.arguments(),
                     slot, flags);
        commandList->drawIndexedIndirect(impl.culling.argumentOffset(firstBatch, phase), count);
        ++impl.stats.drawCalls;
    };
    const auto samePrepass = [&](const DrawItem& a, const DrawItem& b) {
        return a.material->shader == b.material->shader &&
               a.material->doubleSided == b.material->doubleSided && tested(a) == tested(b) &&
               (!tested(a) || a.material == b.material);
    };
    const auto sameShading = [](const DrawItem& a, const DrawItem& b) {
        return a.material->shader == b.material->shader &&
               a.material->doubleSided == b.material->doubleSided &&
               a.material->alphaMode == b.material->alphaMode;
    };
    const auto sameWireframe = [](const DrawItem& a, const DrawItem& b) {
        return a.material->shader == b.material->shader && a.material->doubleSided == b.material->doubleSided;
    };
    // Opaque surfaces that do not cross-fade take the engine's prepass fragment shader (no discard, so depth
    // tests stay early); the others evaluate their material for the alpha test and the dither.
    const auto prepassFragment = [&](const DrawItem& item) {
        return tested(item) ? materialFragment(item.material->alphaMode) : MaterialFragment::Engine;
    };
    const auto drawPrepassGroup = [&](u32 first, u32 count, const DrawItem& item, u32 phase) {
        const bool bindlessMaterials = !boundPrepass(item);
        drawGroup(impl.materialPipeline(item.material->shader,
                                        bindlessMaterials ? MaterialPipeline::PrepassBindless
                                                          : MaterialPipeline::Prepass,
                                        prepassFragment(item), item.material->doubleSided),
                  bindlessMaterials, impl.prepassFramebuffer, first, count, phase, 0);
    };
    const auto drawShadingGroup = [&](u32 first, u32 count, const DrawItem& item, u32 phase) {
        drawGroup(
            impl.materialPipeline(item.material->shader,
                                  bindless ? MaterialPipeline::ForwardBindless : MaterialPipeline::Forward,
                                  materialFragment(item.material->alphaMode), item.material->doubleSided),
            bindless, framebuffer, first, count, phase, kForwardAmbientOcclusion);
    };

    // The grass, one draw per tuft and level of detail, from the arguments its placement wrote.
    const auto drawGrass = [&](MaterialPipeline bound, MaterialPipeline indexed, nvrhi::IFramebuffer* target,
                               u32 flags) {
        const bool prepass = bound == MaterialPipeline::Prepass;
        const std::span<const GrassRenderer::Batch> tufts = impl.grass.batches();
        for (u32 batch = 0; batch < tufts.size(); ++batch)
        {
            DrawItem item{};
            item.mesh = tufts[batch].mesh;
            item.material = tufts[batch].material;
            const bool bindlessMaterials = prepass ? !boundPrepass(item) : bindless;
            const MaterialFragment fragment = prepass ? prepassFragment(item)
                                              : bound == MaterialPipeline::Wireframe
                                                  ? MaterialFragment::Engine
                                                  : materialFragment(item.material->alphaMode);
            nvrhi::IGraphicsPipeline* pipeline =
                impl.materialPipeline(item.material->shader, bindlessMaterials ? indexed : bound, fragment,
                                      item.material->doubleSided);
            if (pipeline == nullptr)
            {
                continue;
            }
            const u32 slot = bindless ? 0u : grassTarget.firstSlot + tufts[batch].slot;
            setDrawState(pipeline, bindlessMaterials, target, item, impl.grass.arguments(), slot, flags);
            commandList->drawIndexedIndirect(GrassRenderer::argumentOffset(batch), 1);
            ++impl.stats.drawCalls;
        }
    };

    // Depth prepass in two culling phases: draw what last frame's depth does not hide, build a Hi-Z of
    // that, then draw what it does not hide among the rest. The final Hi-Z serves the next frame.
    beginPass(1);
    commandList->beginMarker("Depth prepass");
    commandList->clearDepthStencilTexture(impl.depth, nvrhi::AllSubresources, true, 0.0f, false, 0);
    commandList->clearTextureFloat(impl.motion, nvrhi::AllSubresources, nvrhi::Color(0.0f));
    if (impl.ids)
    {
        commandList->clearTextureUInt(impl.ids, nvrhi::AllSubresources, ~0u);
    }
    if (impl.receiverMask)
    {
        commandList->clearTextureUInt(impl.receiverMask, nvrhi::AllSubresources, 0u);
    }
    impl.culling.cull(commandList, 1);
    forEachGroup(samePrepass, [&](u32 first, u32 count, const DrawItem& item) {
        drawPrepassGroup(first, count, item, 1);
    });
    // Skinned instances are not occlusion culled; drawn here, they hide what is behind them in phase 2.
    for (u32 i = culledCount; i < opaqueCount; ++i)
    {
        static_cast<void>(
            drawItem(MaterialPipeline::Prepass, prepassFragment(itemAt(i)), impl.prepassFramebuffer, i, 0));
    }
    if (impl.desc.occlusionCulling)
    {
        impl.culling.buildHiZ(commandList);
        impl.culling.cull(commandList, 2);
        forEachGroup(samePrepass, [&](u32 first, u32 count, const DrawItem& item) {
            drawPrepassGroup(first, count, item, 2);
        });
    }
    // Grass goes behind the depth of the first phase, which holds nearly everything; it needs no second one.
    impl.grass.place(commandList, grassTarget, constants.unjitteredViewProjection, impl.culling.hiz(),
                     impl.culling.hizInfo(), impl.desc.occlusionCulling);
    drawGrass(MaterialPipeline::Prepass, MaterialPipeline::PrepassBindless, impl.prepassFramebuffer, 0);
    if (impl.desc.occlusionCulling)
    {
        impl.culling.buildHiZ(commandList);
    }
    commandList->endMarker();
    if (depthCopy)
    {
        commandList->copyTexture(impl.reflectionDepth, nvrhi::TextureSlice(), impl.depth,
                                 nvrhi::TextureSlice());
    }
    endPass(1);
    beginPass(2);
    if (post.ambientOcclusion.enabled)
    {
        impl.post.computeAmbientOcclusion(commandList);
    }

    endPass(2);

    // Decals (ADR 0066): runs of one material within one sort order are one instanced draw of boxes, in the
    // pass their shader writes.
    const auto drawDecals = [&](bool emission, nvrhi::IFramebuffer* target) {
        for (u32 begin = 0; begin < impl.decalCount;)
        {
            const DecalItem& first = impl.decalItems[impl.decalOrder[begin]];
            u32 end = begin + 1;
            while (end < impl.decalCount)
            {
                const DecalItem& next = impl.decalItems[impl.decalOrder[end]];
                if (next.material != first.material || next.sortOrder != first.sortOrder)
                {
                    break;
                }
                ++end;
            }
            const DecalChannels written =
                emission ? DecalChannels::Emission
                         : DecalChannels::BaseColor | DecalChannels::Normal | DecalChannels::ORM;
            nvrhi::IGraphicsPipeline* pipeline =
                hasDecalChannel(first.channels, written)
                    ? impl.materialPipeline(first.material->shader,
                                            emission ? MaterialPipeline::DecalEmission
                                                     : MaterialPipeline::Decal,
                                            MaterialFragment::Blend, false)
                    : nullptr;
            if (pipeline != nullptr)
            {
                nvrhi::GraphicsState state;
                state.pipeline = pipeline;
                state.framebuffer = target;
                state.bindings = {impl.decalSetFor(), first.material->bindingSet};
                state.viewport.addViewportAndScissorRect(viewport);
                commandList->setGraphicsState(state);
                const DecalPush push{begin, {}};
                commandList->setPushConstants(&push, sizeof(push));
                commandList->draw(
                    nvrhi::DrawArguments().setVertexCount(kDecalBoxVertices).setInstanceCount(end - begin));
                ++impl.stats.decalDrawCalls;
            }
            begin = end;
        }
    };
    beginPass(6);
    if (impl.decalBufferPass)
    {
        commandList->beginMarker("Decals");
        for (const nvrhi::TextureHandle& target : impl.decalBuffer)
        {
            commandList->clearTextureFloat(target, nvrhi::AllSubresources,
                                           nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
        }
        drawDecals(false, impl.decalFramebuffer);
        commandList->endMarker();
    }
    endPass(6);
    beginPass(3);
    impl.fog.compute(commandList, impl.viewConstants, impl.shadowMap, impl.pointShadowMap,
                     impl.localLightBuffer, impl.lightGridBuffer);
    commandList->beginMarker("Shading");
    commandList->clearTextureFloat(impl.hdr, nvrhi::AllSubresources,
                                   nvrhi::Color(impl.desc.clearColor.r, impl.desc.clearColor.g,
                                                impl.desc.clearColor.b, impl.desc.clearColor.a));
    forEachGroup(sameShading, [&](u32 first, u32 count, const DrawItem& item) {
        drawShadingGroup(first, count, item, 1);
        if (impl.desc.occlusionCulling)
        {
            drawShadingGroup(first, count, item, 2);
        }
    });
    drawGrass(MaterialPipeline::Forward, MaterialPipeline::ForwardBindless, framebuffer,
              kForwardAmbientOcclusion);
    for (u32 batch = 0; batch < batchCount; ++batch)
    {
        const u32 instances =
            (batch + 1 < batchCount ? impl.batchStarts[batch + 1] : culledCount) - impl.batchStarts[batch];
        impl.stats.triangles += static_cast<u64>(impl.cullBatches[batch].indexCount / 3) * instances;
    }
    for (u32 i = culledCount; i < opaqueCount; ++i)
    {
        impl.stats.triangles +=
            drawItem(MaterialPipeline::Forward, materialFragment(itemAt(i).material->alphaMode), framebuffer,
                     i, kForwardAmbientOcclusion);
    }
    // The sky after opaque geometry (covered pixels fail the depth test) and before blended geometry.
    if (drawBackground)
    {
        nvrhi::GraphicsState state;
        state.pipeline = impl.skyboxPipeline;
        state.framebuffer = framebuffer;
        state.bindings = {viewSet};
        state.viewport.addViewportAndScissorRect(viewport);
        commandList->setGraphicsState(state);
        const ForwardPush unused{0, 0, 0, 0};
        commandList->setPushConstants(&unused, sizeof(unused));
        commandList->draw(nvrhi::DrawArguments().setVertexCount(3));
        ++impl.stats.drawCalls;
    }
    // Decal emission after the sky and before the fog, which covers it; timed inside the shading.
    beginPass(7);
    if (impl.decalEmissionPass)
    {
        commandList->beginMarker("Decal emission");
        drawDecals(true, impl.hdrFramebuffer);
        commandList->endMarker();
    }
    endPass(7);
    // Fog over the opaque surfaces and the sky; blended surfaces and particles apply it themselves.
    impl.fog.apply(commandList);
    // Blended items one by one, back to front.
    for (u32 i = opaqueCount; i < visibleCount; ++i)
    {
        if (i == firstWater)
        {
            // What lies behind the water (ADR 0078). The opaque surfaces have read the last frame's colour by
            // now, so its texture is free until the end of the frame.
            commandList->copyTexture(impl.previousColor, nvrhi::TextureSlice(), impl.hdr,
                                     nvrhi::TextureSlice());
        }
        impl.stats.triangles +=
            drawItem(MaterialPipeline::Forward, MaterialFragment::Blend, framebuffer, i, kForwardFog);
    }
    // Particles after the blended geometry, into the HDR colour so bright ones feed bloom.
    impl.particles.draw(commandList, impl.hdr, impl.depth, viewport, particleView);
    impl.stats.drawCalls += impl.particles.drawCalls();
    if (impl.wireframe)
    {
        forEachGroup(sameWireframe, [&](u32 first, u32 count, const DrawItem& item) {
            nvrhi::IGraphicsPipeline* pipeline = impl.materialPipeline(
                item.material->shader,
                bindless ? MaterialPipeline::WireframeBindless : MaterialPipeline::Wireframe,
                MaterialFragment::Engine, item.material->doubleSided);
            drawGroup(pipeline, bindless, framebuffer, first, count, 1, 0);
            if (impl.desc.occlusionCulling)
            {
                drawGroup(pipeline, bindless, framebuffer, first, count, 2, 0);
            }
        });
        drawGrass(MaterialPipeline::Wireframe, MaterialPipeline::WireframeBindless, framebuffer, 0);
        for (u32 i = culledCount; i < opaqueCount; ++i)
        {
            static_cast<void>(
                drawItem(MaterialPipeline::Wireframe, MaterialFragment::Engine, framebuffer, i, 0));
        }
    }
    if (impl.ids && visibleCount > opaqueCount)
    {
        // Keep the scene depth unchanged for overlays and post processing. A private copy lets the
        // nearest transparent surface win even when triangles within one mesh are unsorted.
        commandList->copyTexture(impl.idDepth, nvrhi::TextureSlice(), impl.depth, nvrhi::TextureSlice());
        for (u32 i = opaqueCount; i < visibleCount; ++i)
        {
            static_cast<void>(
                drawItem(MaterialPipeline::EntityIds, MaterialFragment::Blend, impl.idFramebuffer, i, 0));
        }
    }
    if (post.reflections.enabled)
    {
        commandList->copyTexture(impl.previousColor, nvrhi::TextureSlice(), impl.hdr, nvrhi::TextureSlice());
    }
    impl.previousColorValid = post.reflections.enabled;
    commandList->endMarker();
    impl.culling.finish(commandList);
    impl.grass.finish(commandList);

    endPass(3);
    if (impl.captureView)
    {
        // A probe capture reads the HDR colour; post processing would only blur and tonemap it.
        commandList->endMarker();
        impl.previousViewProjection = view.projection * view.view;
        impl.cameraHistoryValid = true;
        ++impl.frameIndex;
        return;
    }
    beginPass(4);
    commandList->beginMarker("Post-processing");
    impl.post.resolveTemporal(commandList, post);
    endPass(4);
    beginPass(8);
    impl.post.resolveDepthOfField(commandList);
    endPass(8);
    beginPass(10);
    impl.post.resolveMotionBlur(commandList);
    endPass(10);
    beginPass(9);
    impl.post.resolveOutput(commandList, outputFramebuffer, post);
    commandList->endMarker();
    commandList->endMarker();
    endPass(9);
    impl.stats.cinematicPasses = impl.post.cinematicPasses();
    if (timers)
    {
        timers->sequence = ++impl.timerSequence;
    }
    impl.previousViewProjection = view.projection * view.view;
    impl.historyValid = post.temporalAntiAliasing.enabled;
    impl.cameraHistoryValid = true;
    ++impl.frameIndex;
}

void SceneRenderer::Impl::advanceClock(const RenderView& view) noexcept
{
    if (std::isfinite(view.deltaSeconds) && view.deltaSeconds > 0.0f)
    {
        ++noiseFrame;
        viewSeconds += static_cast<f64>(view.deltaSeconds);
    }
}

bool SceneRenderer::buildingPipelines() const noexcept
{
    return m_impl->desc.backgroundPipelines && !m_impl->warmups.empty();
}

void SceneRenderer::setBackgroundPipelines(bool enabled)
{
    Impl& impl = *m_impl;
    if (impl.desc.backgroundPipelines == enabled)
    {
        return;
    }
    if (!enabled)
    {
        // Pipelines are built when first drawn from now on; surfaces warm up again if it is turned back on.
        impl.waitWarmups();
        impl.warmups.clear();
        impl.resetWarmups();
    }
    impl.desc.backgroundPipelines = enabled;
}

const RenderGpuTimings& SceneRenderer::gpuTimings()
{
    m_impl->pollTimers();
    return m_impl->timings;
}

const RenderStats& SceneRenderer::stats() const noexcept
{
    return m_impl->stats;
}

nvrhi::ITexture* SceneRenderer::motionVectors() const noexcept
{
    return m_impl->motion;
}

const ShadowCascades& SceneRenderer::shadowCascades() const noexcept
{
    return m_impl->cascades;
}

SkinnedVertexRange SceneRenderer::skinnedVertices(Entity entity) const noexcept
{
    const Impl& impl = *m_impl;
    if (entity.index >= impl.skinnedEntries.size())
    {
        return {};
    }
    const Impl::SkinnedEntry& entry = impl.skinnedEntries[entity.index];
    if (entry.count == 0 || entry.generation != entity.generation)
    {
        return {};
    }
    return {impl.skinnedVertices, impl.previousPositions, entry.offset, entry.count};
}

const ShadowSettings& SceneRenderer::shadowSettings() const noexcept
{
    return m_impl->desc.shadows;
}

void SceneRenderer::setShadowSettings(const ShadowSettings& settings) noexcept
{
    m_impl->waitWarmups();
    m_impl->desc.shadows = settings;
    m_impl->shadowResourcesDirty = true;
}

const PostProcessSettings& SceneRenderer::postProcessSettings() const noexcept
{
    return m_impl->desc.post;
}

void SceneRenderer::setPostProcessSettings(const PostProcessSettings& settings) noexcept
{
    m_impl->desc.post = settings;
    m_impl->postDirty = true;
}

bool SceneRenderer::usesBindless() const noexcept
{
    return m_impl->desc.bindless && m_impl->resources->bindless() && m_impl->multiDrawIndirect;
}

bool SceneRenderer::occlusionCulling() const noexcept
{
    return m_impl->desc.occlusionCulling;
}

void SceneRenderer::setOcclusionCulling(bool enabled) noexcept
{
    m_impl->desc.occlusionCulling = enabled;
    m_impl->culling.invalidateHistory();
}

u32 SceneRenderer::readGpuDrawnInstances() const
{
    return m_impl->culling.readDrawnInstances();
}

u32 SceneRenderer::readGrassInstances() const
{
    return m_impl->grass.readInstances();
}

void SceneRenderer::resetTemporalHistory() noexcept
{
    m_impl->historyValid = false;
    m_impl->cameraHistoryValid = false;
    m_impl->motionFrame = 0;
    for (Impl::MotionEntry& entry : m_impl->motionHistory)
    {
        entry.frame = 0;
    }
    m_impl->culling.invalidateHistory();
    m_impl->fog.invalidateHistory();
    m_impl->post.invalidateHistory();
    m_impl->previousColorValid = false;
}

void SceneRenderer::refreshReflectionProbes() noexcept
{
    m_impl->probeScheduler.refreshAll();
}

void SceneRenderer::refreshReflectionProbe(Entity entity)
{
    m_impl->probeScheduler.refresh(entity);
}

std::optional<ProbeData> SceneRenderer::readReflectionProbe(Entity entity)
{
    ILL_PROFILE_SCOPE();
    Impl& impl = *m_impl;
    const std::optional<ReflectionProbeState> state = impl.probeScheduler.state(entity);
    if (!state || !impl.captureCube)
    {
        return std::nullopt;
    }
    const u32 resolution = impl.captureCube->getDesc().width;
    nvrhi::TextureDesc stagingDesc;
    stagingDesc.dimension = nvrhi::TextureDimension::Texture2DArray;
    stagingDesc.width = resolution;
    stagingDesc.height = resolution;
    stagingDesc.arraySize = 6;
    stagingDesc.mipLevels = impl.probeMips;
    stagingDesc.format = kHdrFormat;
    stagingDesc.debugName = "Reflection probe read-back";
    const nvrhi::StagingTextureHandle staging =
        impl.device->createStagingTexture(stagingDesc, nvrhi::CpuAccessMode::Read);
    const nvrhi::CommandListHandle commands = impl.device->createCommandList();
    if (!staging || !commands)
    {
        return std::nullopt;
    }
    commands->open();
    for (u32 mip = 0; mip < impl.probeMips; ++mip)
    {
        for (u32 face = 0; face < 6; ++face)
        {
            commands->copyTexture(
                staging, nvrhi::TextureSlice().setMipLevel(mip).setArraySlice(face), impl.probeCubes,
                nvrhi::TextureSlice().setMipLevel(mip).setArraySlice(state->slot * 6 + face));
        }
    }
    commands->close();
    impl.device->executeCommandList(commands);
    impl.device->waitForIdle();

    ProbeData data;
    data.position = state->position;
    data.rotation = state->rotation;
    data.size = state->size;
    data.nearPlane = state->nearPlane;
    data.captureLayers = state->layers;
    data.faceSize = resolution;
    data.mipCount = impl.probeMips;
    data.format = ProbeFormat::Rgba16F;
    data.payload.resize(probePayloadBytes(ProbeFormat::Rgba16F, resolution, impl.probeMips));
    usize offset = 0;
    for (u32 mip = 0; mip < impl.probeMips; ++mip)
    {
        const u32 width = std::max(resolution >> mip, 1u);
        const usize rowBytes = static_cast<usize>(width) * 8;
        for (u32 face = 0; face < 6; ++face)
        {
            usize rowPitch = 0;
            const auto* texels = static_cast<const std::byte*>(impl.device->mapStagingTexture(
                staging, nvrhi::TextureSlice().setMipLevel(mip).setArraySlice(face),
                nvrhi::CpuAccessMode::Read, &rowPitch));
            if (texels == nullptr)
            {
                return std::nullopt;
            }
            for (u32 row = 0; row < width; ++row)
            {
                std::memcpy(data.payload.data() + offset + row * rowBytes, texels + row * rowPitch, rowBytes);
            }
            impl.device->unmapStagingTexture(staging);
            offset += rowBytes * width;
        }
    }
    return data;
}

void SceneRenderer::setAmbient(Vec3 ambient) noexcept
{
    m_impl->desc.ambient = ambient;
}

void SceneRenderer::setClearColor(Vec4 color) noexcept
{
    m_impl->desc.clearColor = color;
}

const RenderViewTargets& SceneRenderer::viewTargets() const noexcept
{
    return m_impl->targets;
}

void SceneRenderer::setDebugView(RenderDebugView mode) noexcept
{
    if (m_impl->debugView != mode)
    {
        m_impl->debugView = mode;
        resetTemporalHistory();
    }
}

RenderDebugView SceneRenderer::debugView() const noexcept
{
    return m_impl->debugView;
}

bool SceneRenderer::setWireframeOverlay(bool enabled) noexcept
{
    m_impl->wireframe = enabled && m_impl->wireframeSupported;
    return !enabled || m_impl->wireframeSupported;
}

} // namespace illusion
