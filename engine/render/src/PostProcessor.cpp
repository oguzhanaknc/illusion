#include "PostProcessor.hpp"

#include <illusion/assets/Image.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/render/BuiltinShaders.hpp>

#include <nvrhi/utils.h>

#include <algorithm>
#include <cmath>

namespace illusion
{
namespace
{

constexpr u32 kGroupSize = 8;
constexpr nvrhi::Format kHdrFormat = nvrhi::Format::RGBA16_FLOAT;
// Side of the depth of field's tiles in pixels (kDofTileSize in DofCommon.slang).
constexpr u32 kDofTileSize = 16;
// Side of the ScreenPoint focus's metering window as a fraction of the image height.
constexpr f32 kFocusWindow = 0.02f;
// Side of the motion blur's first tile reduction in pixels (MotionBlurTiles.slang).
constexpr u32 kMotionBlock = 8;
// The bloom level the lens flares read (ADR 0067), or the last one of a shorter chain.
constexpr u32 kFlareLevel = 2;

f32 finiteOr(f32 value, f32 fallback) noexcept
{
    return std::isfinite(value) ? value : fallback;
}

f32 halton(u32 index, u32 base) noexcept
{
    f32 result = 0.0f;
    f32 fraction = 1.0f;
    while (index > 0)
    {
        fraction /= static_cast<f32>(base);
        result += fraction * static_cast<f32>(index % base);
        index /= base;
    }
    return result;
}

nvrhi::ShaderHandle createShader(nvrhi::IDevice* device, nvrhi::ShaderType type,
                                 std::span<const std::byte> code, const char* name)
{
    return device->createShader(nvrhi::ShaderDesc().setShaderType(type).setDebugName(name), code.data(),
                                code.size());
}

nvrhi::TextureHandle createTarget(nvrhi::IDevice* device, u32 width, u32 height, nvrhi::Format format,
                                  u32 mips, const char* name)
{
    nvrhi::TextureDesc desc;
    desc.width = width;
    desc.height = height;
    desc.mipLevels = mips;
    desc.format = format;
    desc.isUAV = true;
    desc.debugName = name;
    desc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    return device->createTexture(desc);
}

nvrhi::TextureSubresourceSet mip(u32 level)
{
    return nvrhi::TextureSubresourceSet(level, 1, 0, 1);
}

} // namespace

Vec2 temporalJitter(u32 frameIndex) noexcept
{
    const u32 index = frameIndex % 8 + 1;
    return Vec2(halton(index, 2) - 0.5f, halton(index, 3) - 0.5f);
}

Mat4 jitterProjection(const Mat4& projection, Vec2 pixelOffset, Vec2 size) noexcept
{
    // Shift clip space by (dx * w, dy * w) so the image moves by the offset after the perspective divide.
    Mat4 shift(1.0f);
    shift[3][0] = 2.0f * pixelOffset.x / size.x;
    shift[3][1] = -2.0f * pixelOffset.y / size.y; // screen y points down, clip y up
    return shift * projection;
}

bool PostProcessor::initialize(nvrhi::IDevice* device, nvrhi::Format outputFormat, u32 constantVersions)
{
    m_device = device;
    m_encodeSrgb = !nvrhi::getFormatInfo(outputFormat).isSRGB;

    nvrhi::BindingLayoutDesc compute;
    compute.visibility = nvrhi::ShaderType::Compute;
    compute.bindings = {
        nvrhi::BindingLayoutItem::VolatileConstantBuffer(0),
        nvrhi::BindingLayoutItem::Texture_SRV(0),
        nvrhi::BindingLayoutItem::Texture_SRV(1),
        nvrhi::BindingLayoutItem::Texture_SRV(2),
        nvrhi::BindingLayoutItem::Texture_SRV(3),
        nvrhi::BindingLayoutItem::Sampler(0),
        nvrhi::BindingLayoutItem::Texture_UAV(0),
        nvrhi::BindingLayoutItem::PushConstants(1, sizeof(Push)),
    };
    m_computeLayout = device->createBindingLayout(compute);
    nvrhi::BindingLayoutDesc tonemap;
    tonemap.visibility = nvrhi::ShaderType::All;
    tonemap.bindings = {
        nvrhi::BindingLayoutItem::VolatileConstantBuffer(0),
        nvrhi::BindingLayoutItem::Texture_SRV(0),
        nvrhi::BindingLayoutItem::Texture_SRV(1),
        nvrhi::BindingLayoutItem::Texture_SRV(2),
        nvrhi::BindingLayoutItem::Texture_SRV(3),
        nvrhi::BindingLayoutItem::Texture_SRV(4),
        nvrhi::BindingLayoutItem::Sampler(0),
        nvrhi::BindingLayoutItem::PushConstants(1, sizeof(Push)),
    };
    m_tonemapLayout = device->createBindingLayout(tonemap);
    if (!m_computeLayout || !m_tonemapLayout)
    {
        return false;
    }
    m_constants = device->createBuffer(nvrhi::utils::CreateVolatileConstantBufferDesc(
        sizeof(Constants), "Post-process constants", constantVersions));
    m_linearClamp = device->createSampler(
        nvrhi::SamplerDesc().setAllFilters(true).setAllAddressModes(nvrhi::SamplerAddressMode::Clamp));
    m_dummy = createTarget(device, 1, 1, kHdrFormat, 1, "Post-process placeholder");
    m_exposureValue = createTarget(device, 1, 1, nvrhi::Format::R32_FLOAT, 1, "Exposure");

    const auto pipeline = [&](std::span<const std::byte> code, const char* name) {
        nvrhi::ShaderHandle shader = createShader(device, nvrhi::ShaderType::Compute, code, name);
        return shader ? device->createComputePipeline(
                            nvrhi::ComputePipelineDesc().setComputeShader(shader).addBindingLayout(
                                m_computeLayout))
                      : nullptr;
    };
    m_gtao = pipeline(shaders::gtao(), "GTAO");
    m_gtaoBlur = pipeline(shaders::gtaoBlur(), "GTAO blur");
    m_taa = pipeline(shaders::taa(), "TAA");
    m_bloomDownsample = pipeline(shaders::bloomDownsample(), "Bloom downsample");
    m_bloomUpsample = pipeline(shaders::bloomUpsample(), "Bloom upsample");
    m_exposure = pipeline(shaders::exposure(), "Exposure");
    m_dofFocus = pipeline(shaders::dofFocus(), "Depth of field focus");
    m_dofCoc = pipeline(shaders::dofCoc(), "Circle of confusion");
    m_dofTileReduce = pipeline(shaders::dofTiles(), "Depth of field tiles");
    m_dofDilate = pipeline(shaders::dofDilate(), "Depth of field tile dilation");
    m_dofPrefilter = pipeline(shaders::dofPrefilter(), "Depth of field prefilter");
    m_dofGather = pipeline(shaders::dofGather(), "Depth of field gather");
    m_dofMedianFilter = pipeline(shaders::dofMedian(), "Depth of field median");
    m_dofComposite = pipeline(shaders::dofComposite(), "Depth of field composite");
    m_focusValue = createTarget(device, 1, 1, nvrhi::Format::R32_FLOAT, 1, "Depth of field focus");
    m_motionVelocity = pipeline(shaders::motionVelocity(), "Motion blur velocity");
    m_motionTiles = pipeline(shaders::motionTiles(), "Motion blur tiles");
    m_motionReduce = pipeline(shaders::motionReduce(), "Motion blur tile reduction");
    m_motionNeighbour = pipeline(shaders::motionNeighbour(), "Motion blur neighbour tiles");
    m_motionGather = pipeline(shaders::motionGather(), "Motion blur gather");
    m_lensFlare = pipeline(shaders::lensFlare(), "Lens flares");

    m_tonemapVertex = createShader(device, nvrhi::ShaderType::Vertex, shaders::tonemapVertex(), "Tonemap VS");
    m_tonemapFragment =
        createShader(device, nvrhi::ShaderType::Pixel, shaders::tonemapFragment(), "Tonemap FS");
    if (!m_tonemapVertex || !m_tonemapFragment)
    {
        return false;
    }
    nvrhi::GraphicsPipelineDesc tonemapPipeline;
    tonemapPipeline.primType = nvrhi::PrimitiveType::TriangleList;
    tonemapPipeline.VS = m_tonemapVertex;
    tonemapPipeline.PS = m_tonemapFragment;
    tonemapPipeline.bindingLayouts = {m_tonemapLayout};
    tonemapPipeline.renderState.rasterState.setCullNone();
    tonemapPipeline.renderState.depthStencilState.setDepthTestEnable(false).setDepthWriteEnable(false);
    m_tonemap = device->createGraphicsPipeline(tonemapPipeline,
                                               nvrhi::FramebufferInfo().addColorFormat(outputFormat));
    return m_constants && m_linearClamp && m_dummy && m_gtao && m_gtaoBlur && m_taa && m_bloomDownsample &&
           m_bloomUpsample && m_exposure && m_exposureValue && m_tonemap && m_dofFocus && m_dofCoc &&
           m_dofTileReduce && m_dofDilate && m_dofPrefilter && m_dofGather && m_dofMedianFilter &&
           m_dofComposite && m_focusValue && m_motionVelocity && m_motionTiles && m_motionReduce &&
           m_motionNeighbour && m_motionGather && m_lensFlare;
}

nvrhi::BindingSetHandle PostProcessor::computeSet(nvrhi::ITexture* t0, nvrhi::TextureSubresourceSet t0Range,
                                                  nvrhi::ITexture* t1, nvrhi::ITexture* t2,
                                                  nvrhi::ITexture* output,
                                                  nvrhi::TextureSubresourceSet outputRange,
                                                  nvrhi::ITexture* t3) const
{
    nvrhi::BindingSetDesc set;
    set.bindings = {
        nvrhi::BindingSetItem::ConstantBuffer(0, m_constants),
        nvrhi::BindingSetItem::Texture_SRV(0, t0, nvrhi::Format::UNKNOWN, t0Range),
        nvrhi::BindingSetItem::Texture_SRV(1, t1 != nullptr ? t1 : m_dummy.Get()),
        nvrhi::BindingSetItem::Texture_SRV(2, t2 != nullptr ? t2 : m_dummy.Get()),
        nvrhi::BindingSetItem::Texture_SRV(3, t3 != nullptr ? t3 : m_dummy.Get()),
        nvrhi::BindingSetItem::Sampler(0, m_linearClamp),
        nvrhi::BindingSetItem::Texture_UAV(0, output, nvrhi::Format::UNKNOWN, outputRange),
        nvrhi::BindingSetItem::PushConstants(1, sizeof(Push)),
    };
    return m_device->createBindingSet(set, m_computeLayout);
}

nvrhi::BindingSetHandle PostProcessor::tonemapSet(nvrhi::ITexture* source) const
{
    nvrhi::BindingSetDesc set;
    set.bindings = {
        nvrhi::BindingSetItem::ConstantBuffer(0, m_constants),
        nvrhi::BindingSetItem::Texture_SRV(0, source),
        nvrhi::BindingSetItem::Texture_SRV(1, m_bloom, nvrhi::Format::UNKNOWN, mip(0)),
        nvrhi::BindingSetItem::Texture_SRV(2, m_exposureValue),
        nvrhi::BindingSetItem::Texture_SRV(3, m_tonemapFlares != nullptr ? m_tonemapFlares : m_dummy.Get()),
        nvrhi::BindingSetItem::Texture_SRV(4, m_tonemapDirt != nullptr ? m_tonemapDirt : m_dummy.Get()),
        nvrhi::BindingSetItem::Sampler(0, m_linearClamp),
        nvrhi::BindingSetItem::PushConstants(1, sizeof(Push)),
    };
    return m_device->createBindingSet(set, m_tonemapLayout);
}

nvrhi::IBindingSet* PostProcessor::tonemapSetOf(Source source)
{
    nvrhi::ITexture* flares = m_flares ? m_flareTexture.Get() : nullptr;
    if (flares != m_tonemapFlares || m_lensDirt != m_tonemapDirt)
    {
        m_tonemapFlares = flares;
        m_tonemapDirt = m_lensDirt;
        m_tonemapSets = {};
    }
    nvrhi::BindingSetHandle& set = m_tonemapSets[source];
    if (!set)
    {
        set = tonemapSet(sourceTexture(source));
    }
    return set;
}

bool PostProcessor::ensureFlares()
{
    if (m_flareTexture)
    {
        return true;
    }
    ILL_PROFILE_SCOPE();
    const nvrhi::TextureDesc& bloom = m_bloom->getDesc();
    m_flareTexture = createTarget(m_device, std::max(bloom.width >> m_flareLevel, 1u),
                                  std::max(bloom.height >> m_flareLevel, 1u), kHdrFormat, 1, "Lens flares");
    if (!m_flareTexture)
    {
        return false;
    }
    m_flareSet = computeSet(m_bloom, mip(m_flareLevel), m_exposureValue, nullptr, m_flareTexture, mip(0));
    return true;
}

bool PostProcessor::ensureDepthOfField()
{
    if (m_dofOutput)
    {
        return true;
    }
    ILL_PROFILE_SCOPE();
    const u32 halfWidth = (m_width + 1) / 2;
    const u32 halfHeight = (m_height + 1) / 2;
    const u32 tilesX = (m_width + kDofTileSize - 1) / kDofTileSize;
    const u32 tilesY = (m_height + kDofTileSize - 1) / kDofTileSize;
    m_coc = createTarget(m_device, m_width, m_height, nvrhi::Format::R16_FLOAT, 1, "Circle of confusion");
    m_dofHalf = createTarget(m_device, halfWidth, halfHeight, kHdrFormat, 1, "Depth of field prefilter");
    m_dofTiles = createTarget(m_device, tilesX, tilesY, nvrhi::Format::RG16_FLOAT, 1, "Depth of field tiles");
    m_dofDilatedTiles =
        createTarget(m_device, tilesX, tilesY, nvrhi::Format::RG16_FLOAT, 1, "Depth of field dilated tiles");
    for (u32 i = 0; i < 2; ++i)
    {
        m_dofFar[i] = createTarget(m_device, halfWidth, halfHeight, kHdrFormat, 1, "Depth of field far");
        m_dofNear[i] = createTarget(m_device, halfWidth, halfHeight, kHdrFormat, 1, "Depth of field near");
    }
    nvrhi::TextureHandle output = createTarget(m_device, m_width, m_height, kHdrFormat, 1, "Depth of field");
    if (!m_coc || !m_dofHalf || !m_dofTiles || !m_dofDilatedTiles || !m_dofFar[0] || !m_dofFar[1] ||
        !m_dofNear[0] || !m_dofNear[1] || !output)
    {
        return false;
    }

    const nvrhi::TextureSubresourceSet all = nvrhi::AllSubresources;
    m_dofFocusSet = computeSet(m_depth, all, nullptr, nullptr, m_focusValue, mip(0));
    m_dofCocSet = computeSet(m_depth, all, m_focusValue, nullptr, m_coc, mip(0));
    m_dofTilesSet = computeSet(m_coc, all, nullptr, nullptr, m_dofTiles, mip(0));
    m_dofDilateSet = computeSet(m_dofTiles, all, nullptr, nullptr, m_dofDilatedTiles, mip(0));
    m_dofGatherSets[0] = computeSet(m_dofHalf, all, m_dofDilatedTiles, nullptr, m_dofFar[0], mip(0));
    m_dofGatherSets[1] = computeSet(m_dofHalf, all, m_dofDilatedTiles, nullptr, m_dofNear[0], mip(0));
    m_dofMedianSets[0] = computeSet(m_dofFar[0], all, nullptr, nullptr, m_dofFar[1], mip(0));
    m_dofMedianSets[1] = computeSet(m_dofNear[0], all, nullptr, nullptr, m_dofNear[1], mip(0));
    const std::array<nvrhi::ITexture*, kDepthOfField> sources = {m_hdr, m_history[0], m_history[1]};
    for (u32 source = 0; source < kDepthOfField; ++source)
    {
        m_dofPrefilterSets[source] = computeSet(sources[source], all, m_coc, nullptr, m_dofHalf, mip(0));
        for (u32 median = 0; median < 2; ++median)
        {
            m_dofCompositeSets[source][median] =
                computeSet(sources[source], all, m_coc, m_dofFar[median], output, mip(0), m_dofNear[median]);
        }
    }
    m_bloomFirstSets[kDepthOfField] = computeSet(output, all, nullptr, nullptr, m_bloom, mip(0));
    m_dofOutput = output;
    return true;
}

bool PostProcessor::ensureMotionBlur()
{
    if (m_motionOutput)
    {
        return true;
    }
    ILL_PROFILE_SCOPE();
    const u32 blocksX = (m_width + kMotionBlock - 1) / kMotionBlock;
    const u32 blocksY = (m_height + kMotionBlock - 1) / kMotionBlock;
    m_motionVelocities = createTarget(m_device, m_width, m_height, kHdrFormat, 1, "Motion blur velocities");
    m_motionBlocks =
        createTarget(m_device, blocksX, blocksY, nvrhi::Format::RG16_FLOAT, 1, "Motion blur blocks");
    m_motionTileMax =
        createTarget(m_device, blocksX, blocksY, nvrhi::Format::RG16_FLOAT, 1, "Motion blur tiles");
    m_motionNeighbourMax =
        createTarget(m_device, blocksX, blocksY, nvrhi::Format::RG16_FLOAT, 1, "Motion blur neighbour tiles");
    nvrhi::TextureHandle output = createTarget(m_device, m_width, m_height, kHdrFormat, 1, "Motion blur");
    if (!m_motionVelocities || !m_motionBlocks || !m_motionTileMax || !m_motionNeighbourMax || !output)
    {
        return false;
    }
    const nvrhi::TextureSubresourceSet all = nvrhi::AllSubresources;
    m_motionVelocitySet = computeSet(m_depth, all, m_motion, nullptr, m_motionVelocities, mip(0));
    m_motionTilesSet = computeSet(m_motionVelocities, all, nullptr, nullptr, m_motionBlocks, mip(0));
    m_motionReduceSet = computeSet(m_motionBlocks, all, nullptr, nullptr, m_motionTileMax, mip(0));
    m_motionNeighbourSet = computeSet(m_motionTileMax, all, nullptr, nullptr, m_motionNeighbourMax, mip(0));
    m_bloomFirstSets[kMotionBlur] = computeSet(output, all, nullptr, nullptr, m_bloom, mip(0));
    m_motionOutput = output;
    return true;
}

nvrhi::ITexture* PostProcessor::sourceTexture(Source source) const noexcept
{
    switch (source)
    {
    case kHistory0:
        return m_history[0];
    case kHistory1:
        return m_history[1];
    case kDepthOfField:
        return m_dofOutput;
    case kMotionBlur:
        return m_motionOutput;
    default:
        return m_hdr;
    }
}

void PostProcessor::resize(nvrhi::ITexture* hdr, nvrhi::ITexture* depth, nvrhi::ITexture* motion,
                           const PostProcessSettings& settings)
{
    ILL_PROFILE_SCOPE();
    m_width = hdr->getDesc().width;
    m_height = hdr->getDesc().height;
    m_exposureValid = false;
    m_focusValid = false;
    m_hdr = hdr;
    m_depth = depth;
    m_motion = motion;
    m_motionVelocities = nullptr;
    m_motionBlocks = nullptr;
    m_motionTileMax = nullptr;
    m_motionNeighbourMax = nullptr;
    m_motionOutput = nullptr;
    m_motionVelocitySet = nullptr;
    m_motionTilesSet = nullptr;
    m_motionReduceSet = nullptr;
    m_motionNeighbourSet = nullptr;
    m_motionGatherSets = {};
    m_bloomFirstSets[kMotionBlur] = nullptr;
    m_flareTexture = nullptr;
    m_flareSet = nullptr;
    m_tonemapSets = {};
    m_tonemapFlares = nullptr;
    m_tonemapDirt = nullptr;
    m_coc = nullptr;
    m_dofHalf = nullptr;
    m_dofTiles = nullptr;
    m_dofDilatedTiles = nullptr;
    m_dofFar = {};
    m_dofNear = {};
    m_dofOutput = nullptr;
    m_dofFocusSet = nullptr;
    m_dofCocSet = nullptr;
    m_dofTilesSet = nullptr;
    m_dofDilateSet = nullptr;
    m_dofPrefilterSets = {};
    m_dofGatherSets = {};
    m_dofMedianSets = {};
    m_dofCompositeSets = {};
    m_bloomFirstSets[kDepthOfField] = nullptr;
    m_exposureSets[kDepthOfField] = nullptr;
    m_rawAmbientOcclusion =
        createTarget(m_device, m_width, m_height, nvrhi::Format::RGBA16_FLOAT, 1, "GTAO raw");
    m_ambientOcclusion = createTarget(m_device, m_width, m_height, nvrhi::Format::RGBA16_FLOAT, 1, "GTAO");
    m_history[0] = createTarget(m_device, m_width, m_height, kHdrFormat, 1, "TAA history 0");
    m_history[1] = createTarget(m_device, m_width, m_height, kHdrFormat, 1, "TAA history 1");
    const u32 bloomWidth = std::max(m_width / 2, 1u);
    const u32 bloomHeight = std::max(m_height / 2, 1u);
    m_bloomLevels = std::clamp(settings.bloom.maxLevels, 1u, fullMipCount(bloomWidth, bloomHeight));
    m_bloom = createTarget(m_device, bloomWidth, bloomHeight, kHdrFormat, m_bloomLevels, "Bloom");
    m_flareLevel = std::min(kFlareLevel, m_bloomLevels - 1);

    const nvrhi::TextureSubresourceSet all = nvrhi::AllSubresources;
    m_gtaoSet = computeSet(depth, all, nullptr, nullptr, m_rawAmbientOcclusion, mip(0));
    m_gtaoBlurSet = computeSet(m_rawAmbientOcclusion, all, depth, nullptr, m_ambientOcclusion, mip(0));
    for (u32 i = 0; i < 2; ++i)
    {
        m_taaSets[i] = computeSet(hdr, all, depth, m_history[1 - i], m_history[i], mip(0), motion);
    }
    const std::array<nvrhi::ITexture*, kDepthOfField> sources = {hdr, m_history[0], m_history[1]};
    m_bloomDownsampleSets.assign(m_bloomLevels, nullptr);
    m_bloomUpsampleSets.assign(m_bloomLevels, nullptr);
    for (u32 source = 0; source < kDepthOfField; ++source)
    {
        m_bloomFirstSets[source] = computeSet(sources[source], all, nullptr, nullptr, m_bloom, mip(0));
        m_exposureSets[source] = computeSet(sources[source], all, nullptr, nullptr, m_exposureValue, mip(0));
    }
    for (u32 level = 1; level < m_bloomLevels; ++level)
    {
        m_bloomDownsampleSets[level] =
            computeSet(m_bloom, mip(level - 1), nullptr, nullptr, m_bloom, mip(level));
    }
    for (u32 level = 0; level + 1 < m_bloomLevels; ++level)
    {
        m_bloomUpsampleSets[level] =
            computeSet(m_bloom, mip(level + 1), nullptr, nullptr, m_bloom, mip(level));
    }
}

void PostProcessor::beginFrame(nvrhi::ICommandList* commands, const Frame& frame,
                               const PostProcessSettings& settings)
{
    const f32 width = static_cast<f32>(m_width);
    const f32 height = static_cast<f32>(m_height);
    Constants constants{};
    constants.inverseProjection = glm::inverse(frame.projection);
    constants.inverseViewProjection = glm::inverse(frame.viewProjection);
    constants.inverseView = constants.inverseViewProjection * frame.projection;
    constants.previousViewProjection = frame.previousViewProjection;
    constants.size = Vec4(width, height, 1.0f / width, 1.0f / height);
    // Golden-ratio noise offset per frame lets TAA average the GTAO noise; without TAA it stays still.
    const bool temporal = settings.temporalAntiAliasing.enabled;
    const f32 noiseOffset = temporal ? std::fmod(static_cast<f32>(frame.frameIndex) * 0.618034f, 1.0f) : 0.0f;
    constants.ao =
        Vec4(std::max(settings.ambientOcclusion.radius, 1e-3f), settings.ambientOcclusion.intensity,
             frame.projection[1][1] * height * 0.5f, noiseOffset);
    constants.temporal = Vec4(std::clamp(settings.temporalAntiAliasing.currentFrameWeight, 0.01f, 1.0f),
                              frame.historyValid ? 1.0f : 0.0f, frame.projection[3][3], 0.0f);
    constants.bloom = Vec4(static_cast<f32>(m_bloomLevels), std::clamp(settings.bloom.intensity, 0.0f, 1.0f),
                           settings.bloom.enabled ? 1.0f : 0.0f, 0.0f);
    const PostEffects* effects = frame.diagnostic ? nullptr : frame.effects;
    constants.output = Vec4(frame.exposure, m_encodeSrgb ? 1.0f : 0.0f, frame.diagnostic ? 1.0f : 0.0f,
                            effects != nullptr && effects->tonemapper == Tonemapper::AgX ? 1.0f : 0.0f);
    m_autoExposure = effects != nullptr && effects->autoExposure;
    constants.grading = Vec4(1.0f, 1.0f, 0.0f, 0.0f);
    constants.lift = Vec4(0.0f);
    constants.gamma = Vec4(1.0f);
    constants.gain = Vec4(1.0f);
    constants.balance = Vec4(1.0f, 1.0f, 1.0f, 0.0f);
    constants.exposure = Vec4(0.0f, 1.0f, 1.0f, 1.0f);
    if (effects != nullptr)
    {
        const auto finite = [](f32 value, f32 fallback) {
            return std::isfinite(value) ? value : fallback;
        };
        const f32 low = std::clamp(finite(effects->minExposure, -2.0f), -16.0f, 16.0f);
        const f32 high = std::clamp(finite(effects->maxExposure, 2.5f), low, 16.0f);
        constants.exposure =
            Vec4(m_autoExposure ? 1.0f : 0.0f,
                 std::exp2(std::clamp(finite(effects->exposureCompensation, 0.0f), -16.0f, 16.0f)),
                 std::exp2(low), std::exp2(high));
        constants.grading = Vec4(std::clamp(finite(effects->contrast, 1.0f), 0.0f, 4.0f),
                                 std::clamp(finite(effects->saturation, 1.0f), 0.0f, 4.0f),
                                 std::clamp(finite(effects->vignette, 0.0f), 0.0f, 1.0f),
                                 std::clamp(finite(effects->grain, 0.0f), 0.0f, 1.0f));
        // A warm balance lifts red and lowers blue; a magenta tint lowers green. Brightness is kept.
        const f32 temperature = std::clamp(finite(effects->temperature, 0.0f), -1.0f, 1.0f);
        const f32 tint = std::clamp(finite(effects->tint, 0.0f), -1.0f, 1.0f);
        Vec3 balance(1.0f + 0.25f * temperature, 1.0f - 0.2f * tint, 1.0f - 0.25f * temperature);
        balance /= glm::dot(balance, Vec3(0.2126f, 0.7152f, 0.0722f));
        constants.balance =
            Vec4(balance, std::clamp(finite(effects->chromaticAberration, 0.0f), 0.0f, 32.0f));
        for (int c = 0; c < 3; ++c)
        {
            constants.lift[c] = std::clamp(finite(effects->lift[c], 0.0f), -1.0f, 1.0f);
            constants.gamma[c] = 1.0f / std::clamp(finite(effects->gamma[c], 1.0f), 0.1f, 10.0f);
            constants.gain[c] = std::clamp(finite(effects->gain[c], 1.0f), 0.0f, 16.0f);
        }
        constants.ao.y *= std::clamp(finite(effects->ambientOcclusionIntensity, 1.0f), 0.0f, 16.0f);
    }
    const f32 speed = effects != nullptr ? std::max(effects->adaptationSpeed, 0.0f) : 0.0f;
    const f32 seconds = std::isfinite(frame.deltaSeconds) ? std::max(frame.deltaSeconds, 0.0f) : 0.0f;
    const f32 blend = m_exposureValid ? 1.0f - std::exp(-seconds * speed) : 1.0f;
    constants.adapt = Vec4(blend, static_cast<f32>(frame.frameIndex % 1024u), 0.0f, 0.0f);
    prepareDepthOfField(constants, frame, settings);
    prepareMotionBlur(constants, frame, settings);
    prepareLens(constants, frame, settings);
    commands->writeBuffer(m_constants, &constants, sizeof(constants));
    if (temporal)
    {
        m_historyIndex = 1 - m_historyIndex;
    }
}

void PostProcessor::prepareDepthOfField(Constants& constants, const Frame& frame,
                                        const PostProcessSettings& settings)
{
    m_cinematicPasses = 0;
    const bool perspective = frame.projection[3][3] == 0.0f;
    const DepthOfField* dof =
        settings.depthOfField && perspective && (!frame.diagnostic || frame.circleOfConfusionView)
            ? frame.depthOfField
            : nullptr;
    m_dofMode = frame.circleOfConfusionView ? DofMode::CircleOfConfusion
                : dof != nullptr            ? DofMode::Blur
                                            : DofMode::Off;
    m_dofScreenPoint = dof != nullptr && dof->focusMode == FocusMode::ScreenPoint;
    m_dofMedian = settings.quality.depthOfFieldMedian;
    if (!m_dofScreenPoint)
    {
        m_focusValid = false;
    }
    if (m_dofMode == DofMode::Off)
    {
        return;
    }
    const f32 height = static_cast<f32>(m_height);
    const ThinLens& lens = frame.lens;
    constants.dofLens = Vec4(std::max(finiteOr(lens.focalLength, 0.0207846f), 1.0e-4f),
                             std::clamp(finiteOr(lens.fStop, 5.6f), 0.7f, 64.0f),
                             std::max(finiteOr(lens.sensorHeight, 0.024f), 1.0e-4f), height);
    constants.dofFocus = Vec4(std::max(finiteOr(lens.focusDistance, 10.0f), 1.0e-3f),
                              m_dofScreenPoint ? 1.0f : 0.0f, 0.0f, 0.0f);
    // The circle of confusion view without a DepthOfField shows that nothing blurs.
    DepthOfField sharp;
    sharp.nearScale = 0.0f;
    sharp.farScale = 0.0f;
    const DepthOfField& use = dof != nullptr ? *dof : sharp;
    const f32 maxBlur = std::clamp(finiteOr(use.maxBlur, 0.015f), 0.002f, 0.05f) * height;
    const u32 rings = std::clamp(settings.quality.depthOfFieldRings, 1u, 6u);
    constants.dofBlur =
        Vec4(std::clamp(finiteOr(use.nearScale, 1.0f), 0.0f, 16.0f),
             std::clamp(finiteOr(use.farScale, 1.0f), 0.0f, 16.0f), maxBlur, static_cast<f32>(rings));
    const u32 blades = use.bladeCount >= 3 ? std::min(use.bladeCount, 9u) : 0u;
    constants.dofBokeh = Vec4(static_cast<f32>(blades), finiteOr(use.bladeRotation, 0.0f),
                              std::clamp(finiteOr(use.bokehAspect, 1.0f), 0.25f, 4.0f),
                              m_dofMode == DofMode::CircleOfConfusion ? 1.0f : 0.0f);
    const f32 seconds = std::isfinite(frame.deltaSeconds) ? std::max(frame.deltaSeconds, 0.0f) : 0.0f;
    const f32 speed = std::max(finiteOr(use.focusSpeed, 4.0f), 0.0f);
    if (frame.cameraCut)
    {
        m_focusValid = false;
    }
    const f32 focusBlend = m_focusValid ? 1.0f - std::exp(-seconds * speed) : 1.0f;
    constants.dofMeter =
        Vec4(std::clamp(finiteOr(use.focusPoint.x, 0.5f), 0.0f, 1.0f),
             std::clamp(finiteOr(use.focusPoint.y, 0.5f), 0.0f, 1.0f), kFocusWindow * height, focusBlend);
}

void PostProcessor::prepareMotionBlur(Constants& constants, const Frame& frame,
                                      const PostProcessSettings& settings)
{
    m_motionBlur = false;
    // Without the previous camera (the first frame, after a cut) every pixel would blur by the clamp.
    const MotionBlur* blur =
        settings.motionBlur && !frame.diagnostic && frame.cameraHistoryValid && !frame.cameraCut
            ? frame.motionBlur
            : nullptr;
    if (blur == nullptr)
    {
        return;
    }
    const f32 scale =
        0.5f * shutterFraction(frame.shutterAngle) * std::clamp(finiteOr(blur->intensity, 1.0f), 0.0f, 16.0f);
    if (scale <= 0.0f)
    {
        return;
    }
    const f32 maxBlur = std::clamp(finiteOr(blur->maxBlur, 0.04f), 0.005f, 0.1f);
    const u32 tile = motionBlurTileSize(maxBlur, m_height);
    // No blur reaches past the neighbouring tiles.
    const f32 limit = std::min(maxBlur * static_cast<f32>(m_height), static_cast<f32>(tile));
    const u32 taps = std::clamp(settings.quality.motionBlurSamples, 4u, 32u) & ~1u;
    m_motionTileCount = UVec2((m_width + tile - 1) / tile, (m_height + tile - 1) / tile);
    const Mat4 inverse = glm::inverse(frame.viewProjection);
    constants.motionCurrent = frame.unjitteredViewProjection * inverse;
    constants.motionPrevious = frame.cameraPreviousViewProjection * inverse;
    constants.motionBlur =
        Vec4(scale, std::clamp(finiteOr(blur->cameraBlur, 1.0f), 0.0f, 1.0f), limit, static_cast<f32>(taps));
    constants.motionTiles =
        Vec4(static_cast<f32>(tile), static_cast<f32>(tile / kMotionBlock),
             static_cast<f32>(m_motionTileCount.x), static_cast<f32>(m_motionTileCount.y));
    m_motionBlur = true;
}

void PostProcessor::prepareLens(Constants& constants, const Frame& frame, const PostProcessSettings& settings)
{
    m_flares = false;
    m_lensDirt = nullptr;
    const PostEffects* effects = frame.diagnostic ? nullptr : frame.effects;
    // Flares and dirt are lit by the bloom chain: without bloom there is nothing to draw.
    if (effects == nullptr || !settings.bloom.enabled)
    {
        return;
    }
    const f32 flareIntensity = std::clamp(finiteOr(effects->flareIntensity, 0.0f), 0.0f, 64.0f);
    m_flares = flareIntensity > 0.0f && settings.quality.lensFlares;
    if (m_flares)
    {
        constants.flare = Vec4(std::max(finiteOr(effects->flareThreshold, 1.0f), 0.0f),
                               static_cast<f32>(std::min(effects->flareGhosts, 8u)),
                               std::clamp(finiteOr(effects->flareGhostSpacing, 0.3f), 0.0f, 1.0f),
                               std::clamp(finiteOr(effects->flareHalo, 0.6f), 0.0f, 1.0f));
        constants.flareShift =
            Vec4(std::clamp(finiteOr(effects->flareChromaticShift, 0.01f), 0.0f, 0.1f), 0.0f, 0.0f, 0.0f);
        constants.lens.y = flareIntensity;
    }
    const f32 dirtIntensity = std::clamp(finiteOr(effects->lensDirtIntensity, 0.0f), 0.0f, 64.0f);
    if (dirtIntensity > 0.0f && frame.lensDirt != nullptr)
    {
        m_lensDirt = frame.lensDirt;
        // The level nearest the image's size, so a large texture does not alias.
        const nvrhi::TextureDesc& dirt = m_lensDirt->getDesc();
        const f32 ratio = static_cast<f32>(dirt.height) / static_cast<f32>(std::max(m_height, 1u));
        constants.lens.x = dirtIntensity;
        constants.lens.z = std::clamp(std::log2(std::max(ratio, 1.0f)), 0.0f,
                                      static_cast<f32>(std::max(dirt.mipLevels, 1u) - 1));
    }
}

void PostProcessor::dispatch(nvrhi::ICommandList* commands, nvrhi::IComputePipeline* pipeline,
                             nvrhi::IBindingSet* set, const Push& push, u32 width, u32 height) const
{
    commands->setComputeState(nvrhi::ComputeState().setPipeline(pipeline).addBindingSet(set));
    commands->setPushConstants(&push, sizeof(push));
    commands->dispatch((width + kGroupSize - 1) / kGroupSize, (height + kGroupSize - 1) / kGroupSize, 1);
}

void PostProcessor::computeAmbientOcclusion(nvrhi::ICommandList* commands)
{
    ILL_PROFILE_SCOPE();
    commands->beginMarker("GTAO");
    dispatch(commands, m_gtao, m_gtaoSet, Push{}, m_width, m_height);
    dispatch(commands, m_gtaoBlur, m_gtaoBlurSet, Push{}, m_width, m_height);
    commands->endMarker();
}

void PostProcessor::resolveTemporal(nvrhi::ICommandList* commands, const PostProcessSettings& settings)
{
    ILL_PROFILE_SCOPE();
    m_source = kHdr;
    if (settings.temporalAntiAliasing.enabled)
    {
        commands->beginMarker("TAA");
        dispatch(commands, m_taa, m_taaSets[m_historyIndex], Push{}, m_width, m_height);
        commands->endMarker();
        m_source = m_historyIndex == 0 ? kHistory0 : kHistory1;
    }
    // Metered before the cinematic effects, so focus and motion never change the exposure.
    if (m_autoExposure)
    {
        commands->beginMarker("Exposure");
        dispatch(commands, m_exposure, m_exposureSets[m_source], Push{}, kGroupSize, kGroupSize);
        commands->endMarker();
        m_exposureValid = true;
    }
}

void PostProcessor::resolveDepthOfField(nvrhi::ICommandList* commands)
{
    if (m_dofMode == DofMode::Off || !ensureDepthOfField())
    {
        return;
    }
    ILL_PROFILE_SCOPE();
    commands->beginMarker("Depth of field");
    const Source source = m_source;
    const u32 halfWidth = (m_width + 1) / 2;
    const u32 halfHeight = (m_height + 1) / 2;
    const u32 tilesX = (m_width + kDofTileSize - 1) / kDofTileSize;
    const u32 tilesY = (m_height + kDofTileSize - 1) / kDofTileSize;
    u32 passes = 0;
    if (m_dofScreenPoint)
    {
        dispatch(commands, m_dofFocus, m_dofFocusSet, Push{}, kGroupSize, kGroupSize);
        m_focusValid = true;
        ++passes;
    }
    dispatch(commands, m_dofCoc, m_dofCocSet, Push{}, m_width, m_height);
    ++passes;
    const bool median = m_dofMedian && m_dofMode == DofMode::Blur;
    if (m_dofMode == DofMode::Blur)
    {
        dispatch(commands, m_dofPrefilter, m_dofPrefilterSets[source], Push{}, halfWidth, halfHeight);
        dispatch(commands, m_dofTileReduce, m_dofTilesSet, Push{}, tilesX, tilesY);
        dispatch(commands, m_dofDilate, m_dofDilateSet, Push{}, tilesX, tilesY);
        dispatch(commands, m_dofGather, m_dofGatherSets[0], Push{0, 0, {}}, halfWidth, halfHeight);
        dispatch(commands, m_dofGather, m_dofGatherSets[1], Push{1, 0, {}}, halfWidth, halfHeight);
        passes += 5;
        if (median)
        {
            dispatch(commands, m_dofMedianFilter, m_dofMedianSets[0], Push{}, halfWidth, halfHeight);
            dispatch(commands, m_dofMedianFilter, m_dofMedianSets[1], Push{}, halfWidth, halfHeight);
            passes += 2;
        }
    }
    dispatch(commands, m_dofComposite, m_dofCompositeSets[source][median ? 1 : 0], Push{}, m_width, m_height);
    ++passes;
    commands->endMarker();
    m_cinematicPasses += passes;
    m_source = kDepthOfField;
}

void PostProcessor::resolveMotionBlur(nvrhi::ICommandList* commands)
{
    if (!m_motionBlur || !ensureMotionBlur())
    {
        return;
    }
    ILL_PROFILE_SCOPE();
    nvrhi::BindingSetHandle& gather = m_motionGatherSets[m_source];
    if (!gather)
    {
        gather = computeSet(sourceTexture(m_source), nvrhi::AllSubresources, m_motionVelocities,
                            m_motionNeighbourMax, m_motionOutput, mip(0));
    }
    commands->beginMarker("Motion blur");
    dispatch(commands, m_motionVelocity, m_motionVelocitySet, Push{}, m_width, m_height);
    dispatch(commands, m_motionTiles, m_motionTilesSet, Push{}, (m_width + kMotionBlock - 1) / kMotionBlock,
             (m_height + kMotionBlock - 1) / kMotionBlock);
    dispatch(commands, m_motionReduce, m_motionReduceSet, Push{}, m_motionTileCount.x, m_motionTileCount.y);
    dispatch(commands, m_motionNeighbour, m_motionNeighbourSet, Push{}, m_motionTileCount.x,
             m_motionTileCount.y);
    dispatch(commands, m_motionGather, gather, Push{}, m_width, m_height);
    commands->endMarker();
    m_cinematicPasses += 5;
    m_source = kMotionBlur;
}

void PostProcessor::resolveOutput(nvrhi::ICommandList* commands, nvrhi::IFramebuffer* output,
                                  const PostProcessSettings& settings)
{
    ILL_PROFILE_SCOPE();
    const Source source = m_source;
    if (settings.bloom.enabled)
    {
        commands->beginMarker("Bloom");
        const u32 bloomWidth = m_bloom->getDesc().width;
        const u32 bloomHeight = m_bloom->getDesc().height;
        dispatch(commands, m_bloomDownsample, m_bloomFirstSets[source], Push{0, 1, {}}, bloomWidth,
                 bloomHeight);
        for (u32 level = 1; level < m_bloomLevels; ++level)
        {
            dispatch(commands, m_bloomDownsample, m_bloomDownsampleSets[level], Push{level, 0, {}},
                     std::max(bloomWidth >> level, 1u), std::max(bloomHeight >> level, 1u));
        }
        commands->endMarker();
        // The flares read their level as the downsample left it, before the upsample adds the wider ones.
        if (m_flares && ensureFlares())
        {
            commands->beginMarker("Lens flares");
            const nvrhi::TextureDesc& flares = m_flareTexture->getDesc();
            dispatch(commands, m_lensFlare, m_flareSet, Push{}, flares.width, flares.height);
            commands->endMarker();
            ++m_cinematicPasses;
        }
        else
        {
            m_flares = false;
        }
        commands->beginMarker("Bloom upsample");
        for (u32 level = m_bloomLevels - 1; level-- > 0;)
        {
            dispatch(commands, m_bloomUpsample, m_bloomUpsampleSets[level], Push{level, 0, {}},
                     std::max(bloomWidth >> level, 1u), std::max(bloomHeight >> level, 1u));
        }
        commands->endMarker();
    }

    nvrhi::GraphicsState state;
    state.pipeline = m_tonemap;
    state.framebuffer = output;
    state.bindings = {tonemapSetOf(source)};
    state.viewport.addViewportAndScissorRect(output->getFramebufferInfo().getViewport());
    commands->setGraphicsState(state);
    const Push push{};
    commands->setPushConstants(&push, sizeof(push));
    commands->draw(nvrhi::DrawArguments().setVertexCount(3));
}

} // namespace illusion
