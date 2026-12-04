#include <illusion/core/Profiler.hpp>
#include <illusion/render/UploadQueue.hpp>

#include <utility>

namespace illusion
{

namespace
{

u64 meshBytes(const MeshData& mesh) noexcept
{
    return mesh.vertices.size() * sizeof(Vertex) + mesh.indices.size() * sizeof(u32);
}

bool drawable(const MeshData& mesh) noexcept
{
    return !mesh.vertices.empty() && !mesh.indices.empty() && !mesh.submeshes.empty();
}

} // namespace

std::shared_ptr<const ModelUpload> UploadQueue::upload(AssetHandle<ModelData> model)
{
    auto progress = std::make_shared<ModelUpload>();
    m_queue.push_back(Entry{std::move(model), progress, 0, 0});
    return progress;
}

u64 UploadQueue::uploadSize(const ModelData& model) noexcept
{
    u64 bytes = 0;
    for (const MeshData& mesh : model.meshes)
    {
        bytes += meshBytes(mesh);
    }
    for (const Image& image : model.images)
    {
        bytes += image.data.size();
    }
    return bytes;
}

u32 UploadQueue::process(u64 byteBudget)
{
    ILL_PROFILE_SCOPE();
    u32 finished = 0;
    u64 spent = 0;
    bool any = false;
    for (auto it = m_queue.begin(); it != m_queue.end();)
    {
        const AssetState state = it->model.state();
        if (state == AssetState::Loading)
        {
            ++it;
            continue;
        }
        if (state == AssetState::Failed)
        {
            it->progress->failed = true;
            it = m_queue.erase(it);
            ++finished;
            continue;
        }
        const ModelData& model = it->model.value();
        ModelHandles& handles = it->progress->handles;
        handles.textures.resize(model.images.size());
        // One image or mesh at a time, so that a model with several large textures spreads over frames.
        bool over = false;
        while (it->nextImage < model.images.size() || it->nextMesh < model.meshes.size())
        {
            const bool image = it->nextImage < model.images.size();
            const u64 size =
                image ? model.images[it->nextImage].data.size() : meshBytes(model.meshes[it->nextMesh]);
            if (any && spent + size > byteBudget)
            {
                over = true;
                break;
            }
            if (image)
            {
                const Image& pixels = model.images[it->nextImage];
                if (pixels.isValid())
                {
                    handles.textures[it->nextImage] = m_resources->createTexture(pixels, "Model texture");
                }
                ++it->nextImage;
            }
            else
            {
                const MeshData& mesh = model.meshes[it->nextMesh];
                handles.meshes.push_back(drawable(mesh) ? m_resources->createMesh(mesh, "Model mesh")
                                                        : MeshHandle{});
                ++it->nextMesh;
            }
            spent += size;
            any = true;
        }
        if (over)
        {
            break; // over budget: continue next frame
        }
        m_resources->createModelMaterials(model, handles);
        it->progress->uploaded = true;
        it = m_queue.erase(it);
        ++finished;
    }
    return finished;
}

} // namespace illusion
