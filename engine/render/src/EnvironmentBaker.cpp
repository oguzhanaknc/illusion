#include "EnvironmentBaker.hpp"

#include <illusion/core/Profiler.hpp>
#include <illusion/render/BuiltinShaders.hpp>

#include <algorithm>
#include <bit>

namespace illusion
{
namespace
{

constexpr u32 kGroupSize = 8;

u32 groups(u32 size) noexcept
{
    return (size + kGroupSize - 1) / kGroupSize;
}

nvrhi::ComputePipelineHandle createPipeline(nvrhi::IDevice* device, nvrhi::IBindingLayout* layout,
                                            std::span<const std::byte> code, const char* name)
{
    nvrhi::ShaderHandle shader =
        device->createShader(nvrhi::ShaderDesc().setShaderType(nvrhi::ShaderType::Compute).setDebugName(name),
                             code.data(), code.size());
    if (!shader)
    {
        return nullptr;
    }
    return device->createComputePipeline(
        nvrhi::ComputePipelineDesc().setComputeShader(shader).addBindingLayout(layout));
}

} // namespace

bool EnvironmentBaker::initialize(nvrhi::IDevice* device)
{
    m_device = device;
    nvrhi::BindingLayoutDesc layout;
    layout.visibility = nvrhi::ShaderType::Compute;
    layout.bindings = {
        nvrhi::BindingLayoutItem::Texture_SRV(0),
        nvrhi::BindingLayoutItem::Sampler(0),
        nvrhi::BindingLayoutItem::Texture_UAV(0),
        nvrhi::BindingLayoutItem::PushConstants(0, sizeof(Params)),
    };
    m_layout = device->createBindingLayout(layout);
    if (!m_layout)
    {
        return false;
    }
    m_sampler = device->createSampler(nvrhi::SamplerDesc()
                                          .setAllFilters(true)
                                          .setAddressU(nvrhi::SamplerAddressMode::Wrap)
                                          .setAddressV(nvrhi::SamplerAddressMode::Clamp)
                                          .setAddressW(nvrhi::SamplerAddressMode::Clamp));
    m_equirectToCube = createPipeline(device, m_layout, shaders::iblEquirectToCube(), "IBL equirect to cube");
    m_downsample = createPipeline(device, m_layout, shaders::iblDownsample(), "IBL downsample");
    m_prefilter = createPipeline(device, m_layout, shaders::iblPrefilter(), "IBL prefilter");
    m_brdfLut = createPipeline(device, m_layout, shaders::iblBrdfLut(), "IBL BRDF table");
    m_captureFace = createPipeline(device, m_layout, shaders::iblCaptureFace(), "Reflection probe face");
    m_copyProbe = createPipeline(device, m_layout, shaders::iblCopyProbe(), "Reflection probe upload");

    nvrhi::BindingLayoutDesc atmosphereLayout;
    atmosphereLayout.visibility = nvrhi::ShaderType::Compute;
    atmosphereLayout.bindings = {
        nvrhi::BindingLayoutItem::ConstantBuffer(0),
        nvrhi::BindingLayoutItem::Texture_UAV(0),
        nvrhi::BindingLayoutItem::PushConstants(1, sizeof(Params)),
    };
    m_atmosphereLayout = device->createBindingLayout(atmosphereLayout);
    if (!m_atmosphereLayout)
    {
        return false;
    }
    m_atmosphereCube =
        createPipeline(device, m_atmosphereLayout, shaders::atmosphereCube(), "Atmosphere cube");

    nvrhi::TextureDesc dummy;
    dummy.width = 1;
    dummy.height = 1;
    dummy.format = nvrhi::Format::RGBA16_FLOAT;
    dummy.debugName = "IBL dummy source";
    dummy.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    m_dummySource = device->createTexture(dummy);
    return m_sampler && m_equirectToCube && m_downsample && m_prefilter && m_brdfLut && m_captureFace &&
           m_copyProbe && m_atmosphereCube && m_dummySource;
}

nvrhi::TextureHandle EnvironmentBaker::createCube(u32 size, u32 mips, const char* debugName) const
{
    nvrhi::TextureDesc desc;
    desc.dimension = nvrhi::TextureDimension::TextureCube;
    desc.width = size;
    desc.height = size;
    desc.arraySize = 6;
    desc.mipLevels = mips;
    desc.format = nvrhi::Format::RGBA16_FLOAT;
    desc.isUAV = true;
    desc.debugName = debugName;
    desc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    return m_device->createTexture(desc);
}

void EnvironmentBaker::dispatch(nvrhi::ICommandList* commands, nvrhi::IComputePipeline* pipeline,
                                nvrhi::BindingSetItem source, nvrhi::BindingSetItem output,
                                const Params& params, u32 faces)
{
    const nvrhi::BindingSetHandle bindings = passSet(source, output);
    run(commands, pipeline, bindings, params, faces);
}

nvrhi::BindingSetHandle EnvironmentBaker::passSet(nvrhi::BindingSetItem source,
                                                  nvrhi::BindingSetItem output) const
{
    nvrhi::BindingSetDesc set;
    set.bindings = {
        source,
        nvrhi::BindingSetItem::Sampler(0, m_sampler),
        output,
        nvrhi::BindingSetItem::PushConstants(0, sizeof(Params)),
    };
    return m_device->createBindingSet(set, m_layout);
}

void EnvironmentBaker::run(nvrhi::ICommandList* commands, nvrhi::IComputePipeline* pipeline,
                           nvrhi::IBindingSet* set, const Params& params, u32 faces)
{
    commands->setComputeState(nvrhi::ComputeState().setPipeline(pipeline).addBindingSet(set));
    commands->setPushConstants(&params, sizeof(params));
    commands->dispatch(groups(params.size), groups(params.size), faces);
}

nvrhi::TextureHandle EnvironmentBaker::bakeBrdfLut(nvrhi::ICommandList* commands, u32 size)
{
    ILL_PROFILE_SCOPE();
    nvrhi::TextureDesc desc;
    desc.width = size;
    desc.height = size;
    desc.format = nvrhi::Format::RGBA16_FLOAT;
    desc.isUAV = true;
    desc.debugName = "BRDF table";
    desc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    nvrhi::TextureHandle lut = m_device->createTexture(desc);
    dispatch(commands, m_brdfLut, nvrhi::BindingSetItem::Texture_SRV(0, m_dummySource),
             nvrhi::BindingSetItem::Texture_UAV(0, lut), Params{size, 0.0f, 0.0f, 512}, 1);
    return lut;
}

RenderResources::GpuEnvironment EnvironmentBaker::bake(nvrhi::ICommandList* commands,
                                                       nvrhi::ITexture* equirect, const EnvironmentDesc& desc,
                                                       const char* debugName)
{
    ILL_PROFILE_SCOPE();
    const u32 cubeSize = std::bit_floor(std::max(desc.cubeSize, 1u));
    const u32 specularSize = std::bit_floor(std::max(desc.specularSize, 1u));
    const u32 cubeMips = fullMipCount(cubeSize, cubeSize);
    const u32 specularMips = std::min(fullMipCount(specularSize, specularSize), kMaxSpecularMips);

    RenderResources::GpuEnvironment environment;
    environment.background = createCube(cubeSize, cubeMips, debugName);
    environment.specular = createCube(specularSize, specularMips, debugName);
    environment.specularMips = specularMips;

    const auto mipView = [](u32 mip) {
        return nvrhi::TextureSubresourceSet(mip, 1, 0, 6);
    };
    commands->beginMarker("Environment bake");
    dispatch(commands, m_equirectToCube, nvrhi::BindingSetItem::Texture_SRV(0, equirect),
             nvrhi::BindingSetItem::Texture_UAV(0, environment.background, nvrhi::Format::UNKNOWN, mipView(0),
                                                nvrhi::TextureDimension::Texture2DArray),
             Params{cubeSize, 0.0f, 0.0f, 0}, 6);
    for (u32 mip = 1; mip < cubeMips; ++mip)
    {
        dispatch(commands, m_downsample,
                 nvrhi::BindingSetItem::Texture_SRV(0, environment.background, nvrhi::Format::UNKNOWN,
                                                    mipView(mip - 1),
                                                    nvrhi::TextureDimension::Texture2DArray),
                 nvrhi::BindingSetItem::Texture_UAV(0, environment.background, nvrhi::Format::UNKNOWN,
                                                    mipView(mip), nvrhi::TextureDimension::Texture2DArray),
                 Params{std::max(cubeSize >> mip, 1u), 0.0f, 0.0f, 0}, 6);
    }
    for (u32 mip = 0; mip < specularMips; ++mip)
    {
        const f32 roughness =
            specularMips > 1 ? static_cast<f32>(mip) / static_cast<f32>(specularMips - 1) : 0.0f;
        dispatch(commands, m_prefilter, nvrhi::BindingSetItem::Texture_SRV(0, environment.background),
                 nvrhi::BindingSetItem::Texture_UAV(0, environment.specular, nvrhi::Format::UNKNOWN,
                                                    mipView(mip), nvrhi::TextureDimension::Texture2DArray),
                 Params{std::max(specularSize >> mip, 1u), roughness, static_cast<f32>(cubeSize),
                        std::max(desc.sampleCount, 1u)},
                 6);
    }
    commands->endMarker();
    return environment;
}

RenderResources::GpuEnvironment EnvironmentBaker::createAtmosphere(u32 cubeSize, u32 specularSize,
                                                                   const char* debugName)
{
    ILL_PROFILE_SCOPE();
    cubeSize = std::bit_floor(std::clamp(cubeSize, 1u, 4096u));
    specularSize = std::bit_floor(std::clamp(specularSize, 1u, cubeSize));
    const u32 cubeMips = fullMipCount(cubeSize, cubeSize);
    const u32 specularMips = std::min(fullMipCount(specularSize, specularSize), kMaxSpecularMips);

    RenderResources::GpuEnvironment environment;
    environment.background = createCube(cubeSize, cubeMips, debugName);
    environment.specular = createCube(specularSize, specularMips, debugName);
    environment.specularMips = specularMips;
    environment.atmosphereConstants =
        m_device->createBuffer(nvrhi::BufferDesc()
                                   .setByteSize(sizeof(GpuAtmosphere))
                                   .setIsConstantBuffer(true)
                                   .setInitialState(nvrhi::ResourceStates::ConstantBuffer)
                                   .setKeepInitialState(true)
                                   .setDebugName(debugName));

    const auto mipView = [](u32 mip) {
        return nvrhi::TextureSubresourceSet(mip, 1, 0, 6);
    };
    const auto mipUav = [&](nvrhi::ITexture* texture, u32 mip) {
        return nvrhi::BindingSetItem::Texture_UAV(0, texture, nvrhi::Format::UNKNOWN, mipView(mip),
                                                  nvrhi::TextureDimension::Texture2DArray);
    };
    nvrhi::BindingSetDesc sky;
    sky.bindings = {
        nvrhi::BindingSetItem::ConstantBuffer(0, environment.atmosphereConstants),
        mipUav(environment.background, 0),
        nvrhi::BindingSetItem::PushConstants(1, sizeof(Params)),
    };
    environment.atmosphereSets.push_back(m_device->createBindingSet(sky, m_atmosphereLayout));
    for (u32 mip = 1; mip < cubeMips; ++mip)
    {
        environment.atmosphereSets.push_back(passSet(
            nvrhi::BindingSetItem::Texture_SRV(0, environment.background, nvrhi::Format::UNKNOWN,
                                               mipView(mip - 1), nvrhi::TextureDimension::Texture2DArray),
            mipUav(environment.background, mip)));
    }
    for (u32 mip = 0; mip < specularMips; ++mip)
    {
        environment.atmosphereSets.push_back(
            passSet(nvrhi::BindingSetItem::Texture_SRV(0, environment.background),
                    mipUav(environment.specular, mip)));
    }
    return environment;
}

void EnvironmentBaker::redrawAtmosphere(nvrhi::ICommandList* commands,
                                        const RenderResources::GpuEnvironment& environment,
                                        const GpuAtmosphere& atmosphere, u32 sampleCount)
{
    ILL_PROFILE_SCOPE();
    const u32 cubeSize = environment.background->getDesc().width;
    const u32 cubeMips = environment.background->getDesc().mipLevels;
    const u32 specularSize = environment.specular->getDesc().width;
    commands->beginMarker("Atmosphere environment");
    commands->writeBuffer(environment.atmosphereConstants, &atmosphere, sizeof(atmosphere));
    usize set = 0;
    run(commands, m_atmosphereCube, environment.atmosphereSets[set++], Params{cubeSize, 0.0f, 0.0f, 0}, 6);
    for (u32 mip = 1; mip < cubeMips; ++mip)
    {
        run(commands, m_downsample, environment.atmosphereSets[set++],
            Params{std::max(cubeSize >> mip, 1u), 0.0f, 0.0f, 0}, 6);
    }
    for (u32 mip = 0; mip < environment.specularMips; ++mip)
    {
        const f32 roughness = environment.specularMips > 1
                                  ? static_cast<f32>(mip) / static_cast<f32>(environment.specularMips - 1)
                                  : 0.0f;
        run(commands, m_prefilter, environment.atmosphereSets[set++],
            Params{std::max(specularSize >> mip, 1u), roughness, static_cast<f32>(cubeSize),
                   std::max(sampleCount, 1u)},
            6);
    }
    commands->endMarker();
}

nvrhi::BindingSetHandle EnvironmentBaker::createCaptureFaceSet(nvrhi::ITexture* source,
                                                               nvrhi::ITexture* cube) const
{
    return passSet(nvrhi::BindingSetItem::Texture_SRV(0, source),
                   nvrhi::BindingSetItem::Texture_UAV(0, cube, nvrhi::Format::UNKNOWN,
                                                      nvrhi::TextureSubresourceSet(0, 1, 0, 6),
                                                      nvrhi::TextureDimension::Texture2DArray));
}

void EnvironmentBaker::captureFace(nvrhi::ICommandList* commands, nvrhi::IComputePipeline* pipeline,
                                   nvrhi::IBindingSet* set, u32 size, u32 face)
{
    run(commands, pipeline, set, Params{size, 0.0f, 0.0f, face}, 1);
}

std::vector<nvrhi::BindingSetHandle> EnvironmentBaker::createDownsampleSets(nvrhi::ITexture* cube) const
{
    std::vector<nvrhi::BindingSetHandle> sets;
    const u32 mips = cube->getDesc().mipLevels;
    for (u32 mip = 1; mip < mips; ++mip)
    {
        sets.push_back(
            passSet(nvrhi::BindingSetItem::Texture_SRV(0, cube, nvrhi::Format::UNKNOWN,
                                                       nvrhi::TextureSubresourceSet(mip - 1, 1, 0, 6),
                                                       nvrhi::TextureDimension::Texture2DArray),
                    nvrhi::BindingSetItem::Texture_UAV(0, cube, nvrhi::Format::UNKNOWN,
                                                       nvrhi::TextureSubresourceSet(mip, 1, 0, 6),
                                                       nvrhi::TextureDimension::Texture2DArray)));
    }
    return sets;
}

std::vector<nvrhi::BindingSetHandle>
EnvironmentBaker::createPrefilterSets(nvrhi::ITexture* source, nvrhi::ITexture* target, u32 firstLayer) const
{
    std::vector<nvrhi::BindingSetHandle> sets;
    const u32 mips = target->getDesc().mipLevels;
    for (u32 mip = 0; mip < mips; ++mip)
    {
        sets.push_back(
            passSet(nvrhi::BindingSetItem::Texture_SRV(0, source),
                    nvrhi::BindingSetItem::Texture_UAV(0, target, nvrhi::Format::UNKNOWN,
                                                       nvrhi::TextureSubresourceSet(mip, 1, firstLayer, 6),
                                                       nvrhi::TextureDimension::Texture2DArray)));
    }
    return sets;
}

void EnvironmentBaker::prefilterCapture(nvrhi::ICommandList* commands,
                                        std::span<const nvrhi::BindingSetHandle> downsampleSets,
                                        std::span<const nvrhi::BindingSetHandle> prefilterSets,
                                        u32 sourceSize, u32 targetSize, u32 sampleCount)
{
    ILL_PROFILE_SCOPE();
    for (usize i = 0; i < downsampleSets.size(); ++i)
    {
        run(commands, m_downsample, downsampleSets[i],
            Params{std::max(sourceSize >> (i + 1), 1u), 0.0f, 0.0f, 0}, 6);
    }
    const auto mips = static_cast<u32>(prefilterSets.size());
    for (u32 mip = 0; mip < mips; ++mip)
    {
        const f32 roughness = mips > 1 ? static_cast<f32>(mip) / static_cast<f32>(mips - 1) : 0.0f;
        run(commands, m_prefilter, prefilterSets[mip],
            Params{std::max(targetSize >> mip, 1u), roughness, static_cast<f32>(sourceSize),
                   std::max(sampleCount, 1u)},
            6);
    }
}

std::vector<nvrhi::BindingSetHandle> EnvironmentBaker::createProbeUploadSets(nvrhi::ITexture* source,
                                                                             nvrhi::ITexture* target,
                                                                             u32 firstLayer) const
{
    std::vector<nvrhi::BindingSetHandle> sets;
    const u32 mips = target->getDesc().mipLevels;
    for (u32 mip = 0; mip < mips; ++mip)
    {
        sets.push_back(passSet(
            nvrhi::BindingSetItem::Texture_SRV(0, source, nvrhi::Format::UNKNOWN, nvrhi::AllSubresources,
                                               nvrhi::TextureDimension::Texture2DArray),
            nvrhi::BindingSetItem::Texture_UAV(0, target, nvrhi::Format::UNKNOWN,
                                               nvrhi::TextureSubresourceSet(mip, 1, firstLayer, 6),
                                               nvrhi::TextureDimension::Texture2DArray)));
    }
    return sets;
}

void EnvironmentBaker::uploadProbe(nvrhi::ICommandList* commands,
                                   std::span<const nvrhi::BindingSetHandle> sets, u32 targetSize,
                                   u32 sourceSize, u32 sourceMips)
{
    const auto mips = static_cast<u32>(sets.size());
    for (u32 mip = 0; mip < mips; ++mip)
    {
        // The level of the same roughness: mip / (mips - 1) on both sides.
        const f32 level =
            mips > 1 ? static_cast<f32>(mip) * static_cast<f32>(sourceMips - 1) / static_cast<f32>(mips - 1)
                     : 0.0f;
        run(commands, m_copyProbe, sets[mip],
            Params{std::max(targetSize >> mip, 1u), level, static_cast<f32>(sourceSize), 0}, 6);
    }
}

RenderResources::GpuEnvironment EnvironmentBaker::makeBlack(nvrhi::ICommandList* commands)
{
    RenderResources::GpuEnvironment environment;
    environment.background = createCube(1, 1, "Black environment");
    environment.specular = environment.background;
    // Uploaded rather than cleared: NVRHI keeps uploaded textures alive until the GPU is done with them.
    constexpr u64 kBlack = 0x3C00000000000000; // RGBA16F (0, 0, 0, 1)
    for (u32 face = 0; face < 6; ++face)
    {
        commands->writeTexture(environment.background, face, 0, &kBlack, sizeof(kBlack));
    }
    return environment;
}

} // namespace illusion
