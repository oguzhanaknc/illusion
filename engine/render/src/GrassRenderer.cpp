#include "GrassRenderer.hpp"

#include <illusion/core/Hash.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/BuiltinShaders.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <nvrhi/utils.h>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <utility>

namespace illusion
{
namespace
{

constexpr u32 kGroupSize = 8;
constexpr u32 kMaxBatches = GrassRenderer::kMaxFields * (kMaxSubmeshLods + 1);
// The placed instances are counted after the arguments of all batches.
constexpr u32 kCounter = kMaxBatches * 5;

// The ground maps: a texel is kGroundTexel metres wide, wider only for grounds beyond kMaxGroundTexels of
// them.
constexpr f32 kGroundTexel = 0.125f;
constexpr u32 kMaxGroundTexels = 2048;
constexpr nvrhi::Format kHeightFormat = nvrhi::Format::R32_FLOAT;
constexpr nvrhi::Format kSurfaceFormat = nvrhi::Format::RGBA8_UNORM;
constexpr nvrhi::Format kGroundDepthFormat = nvrhi::Format::D32;
// Frames a ground map outlives its last use: another view, a door to another room.
constexpr u64 kKeepGroundFrames = 600;

// Must match GroundPush in GrassGround.slang.
struct GroundPush
{
    Mat4 world;
    Vec4 area;
    Vec2 height;
    u32 density;
    u32 padding;
};
static_assert(sizeof(GroundPush) == 96);

// Must match GrassConstants in Grass.slang.
struct GrassConstants
{
    Mat4 viewProjection;
    std::array<Vec4, 6> planes;
    Vec4 camera;
    Vec4 hiz;
    Vec4 lods;
    Vec4 bounds;
    Vec4 shape;
    Vec4 thinning;
    Vec4 ground;
    std::array<i32, 4> grid;
    std::array<u32, 4> instance;
    std::array<u32, 4> slots;
    std::array<u32, 4> batches;
};
static_assert(sizeof(GrassConstants) == 336);

nvrhi::ShaderHandle createShader(nvrhi::IDevice* device, nvrhi::ShaderType type,
                                 std::span<const std::byte> code, const char* name)
{
    return device->createShader(nvrhi::ShaderDesc().setShaderType(type).setDebugName(name), code.data(),
                                code.size());
}

// @p value, or @p fallback when it is not a number.
f32 finiteOr(f32 value, f32 fallback) noexcept
{
    return std::isfinite(value) ? value : fallback;
}

} // namespace

bool GrassRenderer::initialize(nvrhi::IDevice* device, u32 constantVersions)
{
    m_device = device;
    m_groundVertexShader =
        createShader(device, nvrhi::ShaderType::Vertex, shaders::grassGroundVertex(), "Grass ground VS");
    m_groundFragmentShader =
        createShader(device, nvrhi::ShaderType::Pixel, shaders::grassGroundFragment(), "Grass ground PS");
    const nvrhi::ShaderHandle place =
        createShader(device, nvrhi::ShaderType::Compute, shaders::grassPlace(), "Grass placement CS");

    const nvrhi::VertexAttributeDesc attributes[] = {
        nvrhi::VertexAttributeDesc()
            .setName("POSITION")
            .setFormat(nvrhi::Format::RGB32_FLOAT)
            .setOffset(static_cast<u32>(offsetof(Vertex, position)))
            .setElementStride(sizeof(Vertex)),
        nvrhi::VertexAttributeDesc()
            .setName("NORMAL")
            .setFormat(nvrhi::Format::RGB32_FLOAT)
            .setOffset(static_cast<u32>(offsetof(Vertex, normal)))
            .setElementStride(sizeof(Vertex)),
        nvrhi::VertexAttributeDesc()
            .setName("COLOR")
            .setFormat(nvrhi::Format::RGBA8_UNORM)
            .setBufferIndex(1)
            .setElementStride(sizeof(u32)),
    };
    m_inputLayout =
        device->createInputLayout(attributes, static_cast<u32>(std::size(attributes)), m_groundVertexShader);
    nvrhi::BindingLayoutDesc ground;
    ground.visibility = nvrhi::ShaderType::All;
    ground.bindings = {nvrhi::BindingLayoutItem::PushConstants(0, sizeof(GroundPush))};
    m_groundLayout = device->createBindingLayout(ground);

    nvrhi::BindingLayoutDesc layout;
    layout.visibility = nvrhi::ShaderType::Compute;
    layout.bindings = {
        nvrhi::BindingLayoutItem::VolatileConstantBuffer(0),
        nvrhi::BindingLayoutItem::Texture_SRV(0),
        nvrhi::BindingLayoutItem::Texture_SRV(1),
        nvrhi::BindingLayoutItem::Texture_SRV(2),
        nvrhi::BindingLayoutItem::StructuredBuffer_UAV(0),
        nvrhi::BindingLayoutItem::StructuredBuffer_UAV(1),
        nvrhi::BindingLayoutItem::StructuredBuffer_UAV(2),
    };
    m_placeLayout = device->createBindingLayout(layout);
    if (!m_groundVertexShader || !m_groundFragmentShader || !place || !m_groundLayout || !m_placeLayout)
    {
        return false;
    }
    nvrhi::BindingSetDesc groundSet;
    groundSet.bindings = {nvrhi::BindingSetItem::PushConstants(0, sizeof(GroundPush))};
    m_groundSet = device->createBindingSet(groundSet, m_groundLayout);

    nvrhi::GraphicsPipelineDesc pipeline;
    pipeline.primType = nvrhi::PrimitiveType::TriangleList;
    pipeline.inputLayout = m_inputLayout;
    pipeline.VS = m_groundVertexShader;
    pipeline.PS = m_groundFragmentShader;
    pipeline.bindingLayouts = {m_groundLayout};
    pipeline.renderState.rasterState.setCullNone();
    pipeline.renderState.depthStencilState.setDepthTestEnable(true).setDepthWriteEnable(true).setDepthFunc(
        nvrhi::ComparisonFunc::GreaterOrEqual);
    m_groundPipeline = device->createGraphicsPipeline(pipeline, nvrhi::FramebufferInfo()
                                                                    .addColorFormat(kHeightFormat)
                                                                    .addColorFormat(kSurfaceFormat)
                                                                    .setDepthFormat(kGroundDepthFormat));
    m_placePipeline = device->createComputePipeline(
        nvrhi::ComputePipelineDesc().setComputeShader(place).addBindingLayout(m_placeLayout));
    m_constants = device->createBuffer(nvrhi::utils::CreateVolatileConstantBufferDesc(
        sizeof(GrassConstants), "Grass constants", constantVersions * kMaxFields));

    nvrhi::BufferDesc arguments;
    arguments.byteSize = (kCounter + 1) * sizeof(u32);
    arguments.structStride = sizeof(u32);
    arguments.canHaveUAVs = true;
    arguments.isDrawIndirectArgs = true;
    arguments.debugName = "Grass indirect arguments";
    arguments.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
    m_arguments = device->createBuffer(arguments);
    nvrhi::BufferDesc readback;
    readback.byteSize = sizeof(u32);
    readback.cpuAccess = nvrhi::CpuAccessMode::Read;
    readback.debugName = "Grass statistics readback";
    m_readback = device->createBuffer(readback);
    m_argumentScratch.reserve(kCounter + 1);
    return m_groundSet && m_groundPipeline && m_placePipeline && m_constants && m_arguments && m_readback;
}

void GrassRenderer::begin(World& world)
{
    ++m_frame;
    m_fields.clear();
    m_batches.clear();
    m_instances = 0;
    m_slots = 0;
    std::erase_if(m_grounds, [&](const Ground& ground) {
        return m_world != &world || ground.frame + kKeepGroundFrames < m_frame;
    });
    m_world = &world;
    m_present = world.query<const Grass, const RenderGrass>().without<Inactive>().count() != 0;
}

template <class Visit>
void GrassRenderer::forEachPart(World& world, const RenderResources& resources, Entity entity,
                                Visit&& visit) const
{
    const auto part = [&](Entity candidate) {
        const RenderMesh* renderer = world.tryGet<RenderMesh>(candidate);
        const Transform* transform = world.tryGet<Transform>(candidate);
        if (renderer == nullptr || transform == nullptr || world.has<Inactive>(candidate))
        {
            return;
        }
        const RenderResources::GpuMesh* mesh = resources.mesh(renderer->mesh);
        if (mesh != nullptr && renderer->submesh < mesh->submeshes.size())
        {
            visit(*renderer, *mesh, transform->matrix());
        }
    };
    const std::span<const Entity> subtree = m_hierarchy.subtree(entity);
    if (subtree.empty())
    {
        part(entity);
    }
    for (const Entity member : subtree)
    {
        part(member);
    }
}

u32 GrassRenderer::findGround(World& world, const RenderResources& resources, Entity entity,
                              GrassDensity density)
{
    u64 key = static_cast<u64>(density) + 1;
    Aabb bounds;
    forEachPart(world, resources, entity,
                [&](const RenderMesh& renderer, const RenderResources::GpuMesh& mesh, const Mat4& matrix) {
                    key = hashCombine(key, (u64{renderer.mesh.index} << 32) | renderer.mesh.generation);
                    key = hashCombine(key, (u64{mesh.vertexOffset} << 32) | renderer.submesh);
                    for (u32 column = 0; column < 4; ++column)
                    {
                        const Vec4 v = matrix[static_cast<glm::length_t>(column)];
                        key =
                            hashCombine(key, (u64{std::bit_cast<u32>(v.x)} << 32) | std::bit_cast<u32>(v.y));
                        key = hashCombine(key, std::bit_cast<u32>(v.z));
                    }
                    const Aabb placed = mesh.submeshes[renderer.submesh].bounds.transformed(matrix);
                    if (placed.isValid())
                    {
                        bounds.expand(placed.min);
                        bounds.expand(placed.max);
                    }
                });
    const Vec3 size = bounds.isValid() ? bounds.max - bounds.min : Vec3(0.0f);
    if (!(size.x > 0.0f && size.z > 0.0f) || !std::isfinite(size.x + size.y + size.z))
    {
        return ~0u;
    }
    const auto found = std::find_if(m_grounds.begin(), m_grounds.end(), [&](const Ground& ground) {
        return ground.entity == entity && ground.density == density;
    });
    const auto index = static_cast<u32>(found - m_grounds.begin());
    if (found == m_grounds.end())
    {
        m_grounds.emplace_back();
    }
    Ground& ground = m_grounds[index];
    ground.entity = entity;
    ground.density = density;
    ground.key = key;
    ground.frame = m_frame;
    ground.bounds = bounds;
    return index;
}

void GrassRenderer::collect(World& world, const RenderResources& resources, const RenderView& view)
{
    m_hierarchy.update(world);
    world.query<const Grass, const RenderGrass>().without<Inactive>().each(
        [&](Entity entity, const Grass& grass, const RenderGrass& tuft) {
            const RenderResources::GpuMesh* mesh = resources.mesh(tuft.mesh);
            const bool hidden =
                entity.index / 64u < view.hiddenEntities.size() &&
                (view.hiddenEntities[entity.index / 64u] & (u64{1} << (entity.index % 64u))) != 0;
            if (mesh == nullptr || mesh->submeshes.empty() || mesh->submeshes[0].indexCount == 0 ||
                !grass.visible || hidden || (grass.layers & view.layerMask) == 0 || !(grass.density > 0.0f) ||
                !(grass.distance > 0.0f) || !std::isfinite(grass.density) || !std::isfinite(grass.distance))
            {
                return;
            }
            const RenderResources::GpuMaterial* material = resources.material(tuft.material);
            if (material->alphaMode == AlphaMode::Blend || material->terrain)
            {
                return;
            }
            const Entity groundEntity = world.isAlive(grass.ground) ? grass.ground : entity;
            const u32 ground = findGround(world, resources, groundEntity, grass.densitySource);
            if (ground == ~0u)
            {
                return;
            }
            Field field{};
            field.entity = entity;
            field.grass = &grass;
            field.mesh = mesh;
            field.material = material;
            field.ground = ground;
            field.density = grass.density;
            field.reach = grassReach(grass.density, grass.distance);
            field.fullDistance = std::max(finiteOr(grass.fullDistance, 0.0f), 0.1f);
            field.minScale = std::max(finiteOr(grass.minScale, 1.0f), 0.01f);
            field.maxScale = std::max(finiteOr(grass.maxScale, 1.0f), field.minScale);
            m_fields.push_back(field);
        });
}

void GrassRenderer::limit(const RenderView& view)
{
    std::erase_if(m_fields, [&](Field& field) {
        const Aabb& bounds = m_grounds[field.ground].bounds;
        field.nearest = glm::length(
            glm::max(glm::max(bounds.min - view.position, view.position - bounds.max), Vec3(0.0f)));
        return field.nearest >= field.reach;
    });
    if (m_fields.size() <= kMaxFields)
    {
        return;
    }
    if (!m_limitReported)
    {
        m_limitReported = true;
        ILL_LOG_WARN("Render",
                     "{} Grass Components are in reach of the camera; only the nearest {} are drawn",
                     m_fields.size(), kMaxFields);
    }
    std::ranges::nth_element(m_fields, m_fields.begin() + kMaxFields, {},
                             [](const Field& field) { return std::pair(field.nearest, field.entity.index); });
    m_fields.resize(kMaxFields);
}

void GrassRenderer::arrange(const RenderView& view, f32 viewportHeight, u32 maxInstances)
{
    const bool orthographic = view.projection[3][3] == 1.0f;
    f32 expected = 0.0f;
    std::erase_if(m_fields, [&](Field& field) {
        const Aabb& bounds = m_grounds[field.ground].bounds;
        const GrassArea ground{Vec2(bounds.min.x, bounds.min.z), Vec2(bounds.max.x, bounds.max.z)};
        const f32 tuft = Sphere::fromAabb(field.mesh->submeshes[0].bounds).radius * 2.0f * field.maxScale;
        const f32 height =
            std::max(std::abs(view.position.y - bounds.min.y), std::abs(view.position.y - bounds.max.y));
        const GrassArea seen =
            grassViewArea(view.view, view.projection, view.position, field.reach, tuft).intersection(ground);
        field.grid = grassGrid(seen, 1.0f / std::sqrt(field.density));
        // Counted before the view cuts it off: the density must not change while the camera turns.
        expected += grassInView(field.density, field.fullDistance, field.reach, ground.area(), field.nearest,
                                grassBehind(view.projection, height) + tuft);
        return field.grid.count.x == 0;
    });
    if (m_fields.empty())
    {
        return;
    }
    const f32 factor = grassRoomFactor(expected, maxInstances);
    const f32 pixelsPerUnit = 0.5f * viewportHeight * std::abs(view.projection[1][1]);
    u64 cells = 0;
    for (Field& field : m_fields)
    {
        const Submesh& submesh = field.mesh->submeshes[0];
        const f32 lodBias = finiteOr(field.grass->lodBias, 1.0f);
        const f32 pixelError = view.lodPixelError * lodBias;
        field.factor = factor;
        field.firstBatch = static_cast<u32>(m_batches.size());
        field.levels = pixelError > 0.0f ? std::min(submesh.lodCount, kMaxSubmeshLods) + 1 : 1;
        if (orthographic)
        {
            // Every tuft has the same size on the screen.
            field.levels = selectLod(submesh, pixelsPerUnit * field.maxScale, pixelError) + 1;
        }
        for (u32 level = 1; level < field.levels; ++level)
        {
            field.lods[static_cast<glm::length_t>(level - 1)] =
                orthographic ? 0.0f : submesh.level(level).error * pixelsPerUnit / pixelError;
        }
        field.firstSlot = m_slots;
        // One for every cell on the ground within reach, so that turning the camera needs no other buffer.
        const Aabb& bounds = m_grounds[field.ground].bounds;
        const auto edge = [&](f32 size) {
            const f32 metres = std::min(size, 2.0f * field.reach);
            return std::min(static_cast<u32>(metres * std::sqrt(field.density)) + 2, kMaxGrassGridEdge);
        };
        field.slotsPerLevel =
            std::min(edge(bounds.max.x - bounds.min.x) * edge(bounds.max.z - bounds.min.z), maxInstances);
        cells += field.slotsPerLevel;
        for (u32 level = 0; level < field.levels; ++level)
        {
            m_batches.push_back(
                Batch{field.mesh, field.material, level, m_slots + level * field.slotsPerLevel});
        }
        m_slots += field.levels * field.slotsPerLevel;
    }
    m_instances = static_cast<u32>(std::min<u64>(cells, maxInstances));
    m_frustum = Frustum::fromViewProjection(view.projection * view.view);
    m_camera = view.position;
}

void GrassRenderer::prepare(nvrhi::ICommandList* commands, const RenderResources& resources,
                            const Target& target)
{
    if (m_fields.empty())
    {
        return;
    }
    ILL_PROFILE_SCOPE();
    commands->beginMarker("Grass grounds");
    for (const Field& field : m_fields)
    {
        Ground& ground = m_grounds[field.ground];
        if (ground.drawnKey != ground.key)
        {
            drawGround(commands, resources, ground);
        }
    }
    commands->endMarker();

    m_argumentScratch.assign(kCounter + 1, 0u);
    for (usize i = 0; i < m_batches.size(); ++i)
    {
        const Batch& batch = m_batches[i];
        const SubmeshLod range = batch.mesh->submeshes[0].level(batch.lod);
        u32* arguments = m_argumentScratch.data() + i * 5;
        arguments[0] = range.indexCount;
        arguments[2] = batch.mesh->indexOffset + range.indexOffset;
        arguments[3] = batch.mesh->vertexOffset;
        arguments[4] = target.firstInstanceOffsets ? target.firstSlot + batch.slot : 0u;
    }
    commands->writeBuffer(m_arguments, m_argumentScratch.data(), m_argumentScratch.size() * sizeof(u32));
}

void GrassRenderer::drawGround(nvrhi::ICommandList* commands, const RenderResources& resources,
                               Ground& ground)
{
    const Vec3 extent = ground.bounds.max - ground.bounds.min;
    const f32 texel =
        std::max(kGroundTexel, std::max(extent.x, extent.z) / static_cast<f32>(kMaxGroundTexels - 1));
    // At least two texels: the placement interpolates between neighbours.
    const UVec2 size(std::max(static_cast<u32>(std::ceil(extent.x / texel)), 2u),
                     std::max(static_cast<u32>(std::ceil(extent.z / texel)), 2u));
    if (!ground.height || ground.size != size)
    {
        nvrhi::TextureDesc desc;
        desc.width = size.x;
        desc.height = size.y;
        desc.format = kHeightFormat;
        desc.isRenderTarget = true;
        desc.debugName = "Grass ground height";
        desc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
        ground.height = m_device->createTexture(desc);
        desc.format = kSurfaceFormat;
        desc.debugName = "Grass ground surface";
        ground.surface = m_device->createTexture(desc);
        ground.size = size;
        ground.set = nullptr;
    }
    ground.texelsPerMetre = 1.0f / texel;
    ground.drawnKey = ground.key;
    // Only this draw needs it; the command list keeps it until the GPU is done.
    nvrhi::TextureDesc depthDesc;
    depthDesc.width = size.x;
    depthDesc.height = size.y;
    depthDesc.format = kGroundDepthFormat;
    depthDesc.isRenderTarget = true;
    depthDesc.debugName = "Grass ground depth";
    depthDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::DepthWrite);
    const nvrhi::TextureHandle depth = m_device->createTexture(depthDesc);
    const nvrhi::FramebufferHandle framebuffer =
        m_device->createFramebuffer(nvrhi::FramebufferDesc()
                                        .addColorAttachment(ground.height)
                                        .addColorAttachment(ground.surface)
                                        .setDepthAttachment(depth));
    commands->clearTextureFloat(ground.height, nvrhi::AllSubresources, nvrhi::Color(0.0f));
    commands->clearTextureFloat(ground.surface, nvrhi::AllSubresources, nvrhi::Color(0.0f));
    commands->clearDepthStencilTexture(depth, nvrhi::AllSubresources, true, 0.0f, false, 0);

    nvrhi::GraphicsState state;
    state.pipeline = m_groundPipeline;
    state.framebuffer = framebuffer;
    state.bindings = {m_groundSet};
    state.vertexBuffers = {
        nvrhi::VertexBufferBinding().setBuffer(resources.vertexPool()).setSlot(0),
        nvrhi::VertexBufferBinding().setBuffer(resources.colorPool()).setSlot(1),
    };
    state.indexBuffer =
        nvrhi::IndexBufferBinding().setBuffer(resources.indexPool()).setFormat(nvrhi::Format::R32_UINT);
    state.viewport.addViewportAndScissorRect(
        nvrhi::Viewport(static_cast<f32>(size.x), static_cast<f32>(size.y)));
    commands->setGraphicsState(state);
    const Vec2 covered = Vec2(size) * texel;
    // Keeps the lowest and the highest point inside the depth range.
    const f32 margin = 0.01f + 0.01f * extent.y;
    m_parts.clear();
    forEachPart(*m_world, resources, ground.entity,
                [&](const RenderMesh& renderer, const RenderResources::GpuMesh& mesh, const Mat4& matrix) {
                    m_parts.push_back(Part{&mesh, renderer.submesh, matrix});
                });
    for (const Part& part : m_parts)
    {
        const GroundPush push{
            part.matrix, Vec4(ground.bounds.min.x, ground.bounds.min.z, 1.0f / covered.x, 1.0f / covered.y),
            Vec2(ground.bounds.min.y - margin, 1.0f / (extent.y + 2.0f * margin)),
            static_cast<u32>(ground.density), 0};
        commands->setPushConstants(&push, sizeof(push));
        const Submesh& submesh = part.mesh->submeshes[part.submesh];
        commands->drawIndexed(nvrhi::DrawArguments()
                                  .setVertexCount(submesh.indexCount)
                                  .setStartIndexLocation(part.mesh->indexOffset + submesh.indexOffset)
                                  .setStartVertexLocation(part.mesh->vertexOffset));
    }
}

void GrassRenderer::place(nvrhi::ICommandList* commands, const Target& target, const Mat4& viewProjection,
                          nvrhi::ITexture* hiz, Vec4 hizInfo, bool occlusion)
{
    if (m_fields.empty())
    {
        return;
    }
    ILL_PROFILE_SCOPE();
    commands->beginMarker("Grass placement");
    for (const Field& field : m_fields)
    {
        Ground& ground = m_grounds[field.ground];
        if (!ground.set || ground.instances != target.instances || ground.drawList != target.drawList ||
            ground.hiz != hiz)
        {
            nvrhi::BindingSetDesc set;
            set.bindings = {
                nvrhi::BindingSetItem::ConstantBuffer(0, m_constants),
                nvrhi::BindingSetItem::Texture_SRV(0, ground.height),
                nvrhi::BindingSetItem::Texture_SRV(1, ground.surface),
                nvrhi::BindingSetItem::Texture_SRV(2, hiz),
                nvrhi::BindingSetItem::StructuredBuffer_UAV(0, target.instances),
                nvrhi::BindingSetItem::StructuredBuffer_UAV(1, target.drawList),
                nvrhi::BindingSetItem::StructuredBuffer_UAV(2, m_arguments),
            };
            ground.set = m_device->createBindingSet(set, m_placeLayout);
            ground.instances = target.instances;
            ground.drawList = target.drawList;
            ground.hiz = hiz;
        }
        const Grass& grass = *field.grass;
        const Sphere bounds = Sphere::fromAabb(field.mesh->submeshes[0].bounds);
        GrassConstants constants{};
        constants.viewProjection = viewProjection;
        constants.planes = m_frustum.planes;
        constants.camera = Vec4(m_camera, field.reach);
        constants.hiz = Vec4(Vec3(hizInfo), occlusion ? 1.0f : 0.0f);
        constants.lods = field.lods;
        constants.bounds = Vec4(bounds.center, bounds.radius);
        constants.shape = Vec4(1.0f / std::sqrt(field.density), field.minScale, field.maxScale,
                               std::clamp(finiteOr(grass.alignToGround, 0.0f), 0.0f, 1.0f));
        const f32 slopeLimit = std::clamp(finiteOr(grass.slopeLimit, 0.0f), 0.0f, 1.57f);
        constants.thinning =
            Vec4(field.fullDistance, field.factor, std::cos(slopeLimit), std::tan(slopeLimit));
        constants.ground = Vec4(ground.bounds.min.x, ground.bounds.min.z, ground.texelsPerMetre, 0.0f);
        constants.grid = {field.grid.first.x, field.grid.first.y, static_cast<i32>(field.grid.count.x),
                          static_cast<i32>(field.grid.count.y)};
        constants.instance = {field.material->index, field.entity.index, field.entity.generation, grass.seed};
        constants.slots = {target.firstInstance, m_instances, target.firstSlot + field.firstSlot,
                           field.slotsPerLevel};
        constants.batches = {field.firstBatch, field.levels, kCounter, 0u};
        commands->writeBuffer(m_constants, &constants, sizeof(constants));
        commands->setComputeState(
            nvrhi::ComputeState().setPipeline(m_placePipeline).addBindingSet(ground.set));
        commands->dispatch((field.grid.count.x + kGroupSize - 1) / kGroupSize,
                           (field.grid.count.y + kGroupSize - 1) / kGroupSize);
    }
    commands->endMarker();
}

void GrassRenderer::finish(nvrhi::ICommandList* commands)
{
    if (!m_fields.empty())
    {
        commands->copyBuffer(m_readback, 0, m_arguments, u64{kCounter} * sizeof(u32), sizeof(u32));
    }
}

u32 GrassRenderer::readInstances() const
{
    if (m_fields.empty())
    {
        return 0;
    }
    const void* data = m_device->mapBuffer(m_readback, nvrhi::CpuAccessMode::Read);
    u32 value = 0;
    if (data != nullptr)
    {
        std::memcpy(&value, data, sizeof(value));
        m_device->unmapBuffer(m_readback);
    }
    // The counter runs on past the last tuft there was room for.
    return std::min(value, m_instances);
}

} // namespace illusion
