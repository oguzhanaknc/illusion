#pragma once

// Internal: places the tufts of the World's Grass on the GPU for one view (ADR 0076) and holds the indirect
// arguments that draw them. SceneRenderer draws the batches with its material pipelines. The ground of each
// Grass is drawn from above into a height and a surface map when it changes.

#include "GrassPlacement.hpp"
#include "RenderResourcesImpl.hpp"

#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/SceneComponents.hpp>

#include <nvrhi/nvrhi.h>

#include <span>
#include <vector>

namespace illusion
{

struct RenderView;
class World;

class GrassRenderer
{
public:
    /// Grass Components drawn in one frame at most: the nearest ones.
    static constexpr u32 kMaxFields = 64;

    // One indirect draw: a level of detail of a tuft.
    struct Batch
    {
        const RenderResources::GpuMesh* mesh;
        const RenderResources::GpuMaterial* material;
        u32 lod;
        u32 slot; // first of its draw-list slots, counted from the first of all grass
    };

    // Where the renderer has put what the placement writes.
    struct Target
    {
        nvrhi::IBuffer* instances = nullptr;
        nvrhi::IBuffer* drawList = nullptr;
        u32 firstInstance = 0;
        u32 firstSlot = 0;
        // Multi-draw: each batch's draw-list slot goes into its first-instance field.
        bool firstInstanceOffsets = false;
    };

    // @p constantVersions: frames that may be in flight at once.
    bool initialize(nvrhi::IDevice* device, u32 constantVersions);

    // Finds the grass of @p view whose material @p ready accepts. At most @p maxInstances tufts are placed:
    // denser grass is thinned evenly. Everything below refers to this frame's grass afterwards.
    template <class Ready>
    void gather(World& world, const RenderResources& resources, const RenderView& view, f32 viewportHeight,
                u32 maxInstances, Ready&& ready)
    {
        begin(world);
        if (m_present)
        {
            collect(world, resources, view);
            std::erase_if(m_fields, [&](const Field& field) { return !ready(*field.material); });
            limit(view);
            arrange(view, viewportHeight, maxInstances);
        }
    }

    [[nodiscard]] std::span<const Batch> batches() const noexcept { return m_batches; }
    // Room the placement needs in the instance buffer and in the draw list.
    [[nodiscard]] u32 instances() const noexcept { return m_instances; }
    [[nodiscard]] u32 drawListSlots() const noexcept { return m_slots; }
    [[nodiscard]] u32 fields() const noexcept { return static_cast<u32>(m_fields.size()); }

    // Draws the ground maps that are missing or out of date and resets the indirect arguments.
    void prepare(nvrhi::ICommandList* commands, const RenderResources& resources, const Target& target);

    // Places the tufts. With @p hiz, those behind its depth as seen by @p viewProjection are left out.
    void place(nvrhi::ICommandList* commands, const Target& target, const Mat4& viewProjection,
               nvrhi::ITexture* hiz, Vec4 hizInfo, bool occlusion);

    // Copies the counter of placed tufts to the readback buffer. Call at the end of the frame.
    void finish(nvrhi::ICommandList* commands);
    // Tufts drawn by the last finished frame (maps the readback buffer: the GPU must be idle).
    [[nodiscard]] u32 readInstances() const;

    [[nodiscard]] nvrhi::IBuffer* arguments() const noexcept { return m_arguments; }
    [[nodiscard]] static u32 argumentOffset(u32 batch) noexcept { return batch * 5u * 4u; }

private:
    // The maps of one ground, kept while a Grass uses them.
    struct Ground
    {
        Entity entity;
        GrassDensity density = GrassDensity::Uniform;
        u64 key = 0;      // of the meshes and their placement
        u64 drawnKey = 0; // what the maps show
        u64 frame = 0;    // last use
        Aabb bounds;
        f32 texelsPerMetre = 1.0f;
        UVec2 size{0};
        nvrhi::TextureHandle height;
        nvrhi::TextureHandle surface;
        nvrhi::BindingSetHandle set;
        // What `set` was made with.
        nvrhi::BufferHandle instances;
        nvrhi::BufferHandle drawList;
        nvrhi::TextureHandle hiz;
    };
    struct Part // a mesh of a ground
    {
        const RenderResources::GpuMesh* mesh;
        u32 submesh;
        Mat4 matrix;
    };
    struct Field
    {
        Entity entity;
        const Grass* grass;
        const RenderResources::GpuMesh* mesh;
        const RenderResources::GpuMaterial* material;
        u32 ground; // in m_grounds
        f32 density;
        f32 reach;
        f32 fullDistance;
        f32 minScale;
        f32 maxScale;
        GrassGrid grid;
        u32 firstBatch;
        u32 levels;
        u32 firstSlot;
        u32 slotsPerLevel;
        Vec4 lods;
        f32 factor;
        f32 nearest; // distance from the camera to its ground
    };

    void begin(World& world);
    void collect(World& world, const RenderResources& resources, const RenderView& view);
    // Drops the fields out of reach, and the farthest ones beyond kMaxFields.
    void limit(const RenderView& view);
    void arrange(const RenderView& view, f32 viewportHeight, u32 maxInstances);
    // The index in m_grounds of the ground of @p entity, or ~0u without a mesh.
    u32 findGround(World& world, const RenderResources& resources, Entity entity, GrassDensity density);
    template <class Visit>
    void forEachPart(World& world, const RenderResources& resources, Entity entity, Visit&& visit) const;
    void drawGround(nvrhi::ICommandList* commands, const RenderResources& resources, Ground& ground);

    nvrhi::IDevice* m_device = nullptr;
    nvrhi::InputLayoutHandle m_inputLayout;
    nvrhi::ShaderHandle m_groundVertexShader;
    nvrhi::ShaderHandle m_groundFragmentShader;
    nvrhi::BindingLayoutHandle m_groundLayout;
    nvrhi::BindingSetHandle m_groundSet;
    nvrhi::GraphicsPipelineHandle m_groundPipeline;
    nvrhi::BindingLayoutHandle m_placeLayout;
    nvrhi::ComputePipelineHandle m_placePipeline;
    nvrhi::BufferHandle m_constants;
    nvrhi::BufferHandle m_arguments;
    nvrhi::BufferHandle m_readback;

    World* m_world = nullptr;
    HierarchyIndex m_hierarchy;
    std::vector<Ground> m_grounds;
    std::vector<Field> m_fields;
    std::vector<Batch> m_batches;
    std::vector<Part> m_parts;
    std::vector<u32> m_argumentScratch;
    Frustum m_frustum;
    Vec3 m_camera{0.0f};
    u64 m_frame = 0;
    u32 m_instances = 0;
    u32 m_slots = 0;
    bool m_present = false;
    bool m_limitReported = false;
};

} // namespace illusion
