// FBX import through ufbx into ModelData (docs/adr/0070-fbx-import.md). ufbx converts units, axes, pivots and
// geometric transforms; this file maps its scene onto the glTF data path.

#include "ModelImport.hpp"

#include <illusion/assets/Model.hpp>
#include <illusion/assets/Rig.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Memory.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/platform/FileSystem.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <format>
#include <initializer_list>
#include <iterator>
#include <limits>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <ufbx.h>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace illusion
{
namespace
{

// Files above this size are refused before parsing.
constexpr usize kMaxFileBytes = usize{2} << 30;
// The parser may use this many bytes per byte of file (binary arrays are deflated), at least
// kMinParserBytes and at most kMaxParserBytes, so that a corrupt or hostile file fails instead of exhausting
// memory.
constexpr u64 kParserBytesPerFileByte = 64;
constexpr u64 kMinParserBytes = u64{512} << 20;
constexpr u64 kMaxParserBytes = u64{4} << 30;
constexpr u32 kMaxNodeDepth = 1024;
constexpr double kDefaultFramesPerSecond = 30.0;

// --- ufbx plumbing
// ------------------------------------------------------------------------------------------

void* allocate(void* /*user*/, size_t size)
{
    return alignedAlloc(std::max<size_t>(size, 1), 16);
}

void release(void* /*user*/, void* pointer, size_t /*size*/)
{
    alignedFree(pointer);
}

ufbx_allocator_opts allocatorOptions(u64 limit)
{
    ufbx_allocator_opts options{};
    options.allocator.alloc_fn = &allocate;
    options.allocator.free_fn = &release;
    options.memory_limit = static_cast<size_t>(std::min<u64>(limit, std::numeric_limits<size_t>::max()));
    return options;
}

struct SceneDeleter
{
    void operator()(ufbx_scene* scene) const noexcept { ufbx_free_scene(scene); }
};

struct BakeDeleter
{
    void operator()(ufbx_baked_anim* bake) const noexcept { ufbx_free_baked_anim(bake); }
};

std::string describe(const ufbx_error& error)
{
    std::string text(error.description.data, error.description.length);
    if (error.info_length > 0)
    {
        text += std::format(" ({})", std::string_view(error.info, error.info_length));
    }
    return text;
}

std::string_view view(const ufbx_string& string) noexcept
{
    return {string.data, string.length};
}

Vec3 toVec3(const ufbx_vec3& v) noexcept
{
    return {static_cast<f32>(v.x), static_cast<f32>(v.y), static_cast<f32>(v.z)};
}

Quat toQuat(const ufbx_quat& q) noexcept
{
    return glm::normalize(
        Quat(static_cast<f32>(q.w), static_cast<f32>(q.x), static_cast<f32>(q.y), static_cast<f32>(q.z)));
}

Mat4 toMat4(const ufbx_matrix& m) noexcept
{
    Mat4 result(1.0f);
    for (glm::length_t c = 0; c < 4; ++c)
    {
        result[c] = Vec4(toVec3(m.cols[c]), c == 3 ? 1.0f : 0.0f);
    }
    return result;
}

bool isBone(const ufbx_node* node) noexcept
{
    return node != nullptr && node->bone != nullptr;
}

std::string nodeName(const ufbx_node& node)
{
    return node.name.length > 0 ? std::string(view(node.name)) : std::format("node{}", node.typed_id);
}

const ufbx_node* commonAncestor(const ufbx_node* a, const ufbx_node* b) noexcept
{
    while (a != nullptr && b != nullptr && a != b)
    {
        if (a->node_depth >= b->node_depth)
        {
            a = a->parent;
        }
        else
        {
            b = b->parent;
        }
    }
    return a == b ? a : nullptr;
}

// The file texture behind a material map's texture (layered and shader textures use their first file).
const ufbx_texture* fileTexture(const ufbx_material_map& map) noexcept
{
    const ufbx_texture* texture = map.texture;
    if (texture == nullptr || !map.texture_enabled)
    {
        return nullptr;
    }
    if (!texture->has_file && texture->file_textures.count > 0)
    {
        texture = texture->file_textures.data[0];
    }
    return texture->has_file ? texture : nullptr;
}

TextureWrap wrapOf(ufbx_wrap_mode mode) noexcept
{
    return mode == UFBX_WRAP_CLAMP ? TextureWrap::ClampToEdge : TextureWrap::Repeat;
}

std::string slashes(std::string_view path)
{
    std::string result(path);
    std::replace(result.begin(), result.end(), '\\', '/');
    return result;
}

bool isAbsolute(std::string_view path) noexcept
{
    return path.starts_with('/') || (path.size() > 1 && path[1] == ':');
}

std::string_view baseName(std::string_view path) noexcept
{
    const usize slash = path.rfind('/');
    return slash == std::string_view::npos ? path : path.substr(slash + 1);
}

// --- Conversion
// ---------------------------------------------------------------------------------------------

// The joints of the skin deformers that share one parent above their root joints.
struct SkinGroup
{
    const ufbx_node* anchor = nullptr;          // the node above the root joints
    std::unordered_set<const ufbx_node*> bones; // the nodes clusters bind to
    std::vector<const ufbx_node*> joints;       // parents first
    std::unordered_map<const ufbx_node*, u32> index;
    i32 skeleton = -1;
};

// A texture file of the scene as the materials use it.
struct TextureFile
{
    bool used = false;
    bool srgb = false;
    i32 image = -1;
};

// A metallic-roughness image made from separate roughness and metalness files (-1 for none).
struct CombinedImage
{
    i32 roughness = -1;
    i32 metalness = -1;
    i32 image = -1;
};

class Importer
{
public:
    Importer(const VirtualFileSystem& files, const ufbx_scene& scene, std::string_view path,
             std::vector<std::string>* dependencies)
        : m_files(files)
        , m_scene(scene)
        , m_directory(detail::directoryOf(path))
        , m_dependencies(dependencies)
    {
    }

    bool run(ModelData& model, std::string& error)
    {
        convertSkins(model);
        markTextures();
        loadImages(model);
        model.materials.reserve(m_scene.materials.count);
        for (const ufbx_material* material : m_scene.materials)
        {
            model.materials.push_back(convertMaterial(*material));
        }
        model.meshes.reserve(m_scene.meshes.count);
        for (const ufbx_mesh* source : m_scene.meshes)
        {
            MeshData mesh;
            if (!convertMesh(*source, model, mesh, error))
            {
                return false;
            }
            model.meshes.push_back(std::move(mesh));
        }
        convertNodes(model);
        convertAnimations(model);
        reportIgnored();
        return true;
    }

private:
    // --- Skins -------------------------------------------------------------------------------------------

    void convertSkins(ModelData& model)
    {
        m_skinGroup.assign(m_scene.skin_deformers.count, -1);
        for (usize s = 0; s < m_scene.skin_deformers.count; ++s)
        {
            const ufbx_skin_deformer& skin = *m_scene.skin_deformers.data[s];
            const ufbx_node* lowest = nullptr;
            bool first = true;
            for (const ufbx_skin_cluster* cluster : skin.clusters)
            {
                if (cluster->bone_node != nullptr)
                {
                    lowest = first ? cluster->bone_node : commonAncestor(lowest, cluster->bone_node);
                    first = false;
                }
            }
            if (first || lowest == nullptr)
            {
                ILL_LOG_WARN("Assets", "skin '{}' binds no joints; its meshes are drawn rigid",
                             view(skin.name));
                continue;
            }
            // Bones above the lowest common ancestor belong to the skeleton too (Mixamo's hips above the
            // clusters of a mesh weighted only to the legs).
            const ufbx_node* top = lowest;
            while (isBone(top) && isBone(top->parent))
            {
                top = top->parent;
            }
            const ufbx_node* anchor = isBone(top) || isClusterBone(skin, top) ? top->parent : top;
            auto group = std::find_if(m_groups.begin(), m_groups.end(),
                                      [&](const SkinGroup& candidate) { return candidate.anchor == anchor; });
            if (group == m_groups.end())
            {
                m_groups.emplace_back();
                group = std::prev(m_groups.end());
                group->anchor = anchor;
            }
            for (const ufbx_skin_cluster* cluster : skin.clusters)
            {
                if (cluster->bone_node != nullptr)
                {
                    group->bones.insert(cluster->bone_node);
                }
            }
            m_skinGroup.at(s) = static_cast<i32>(group - m_groups.begin());
        }
        for (SkinGroup& group : m_groups)
        {
            buildSkeleton(group, model);
        }
        // Bone hierarchies no skin binds (animation files exported without skin, such as Mixamo's) become
        // skeletons of their own, so that their takes have a source skeleton to retarget from.
        const usize skinned = m_groups.size();
        for (const ufbx_node* node : m_scene.nodes)
        {
            if (!isBone(node) || isBone(node->parent) || m_joints.contains(node))
            {
                continue;
            }
            const auto taken =
                std::find_if(m_groups.begin() + static_cast<std::ptrdiff_t>(skinned), m_groups.end(),
                             [&](const SkinGroup& candidate) { return candidate.anchor == node->parent; });
            if (taken == m_groups.end())
            {
                m_groups.emplace_back().anchor = node->parent;
            }
        }
        for (usize g = skinned; g < m_groups.size(); ++g)
        {
            buildSkeleton(m_groups[g], model);
        }
    }

    static bool isClusterBone(const ufbx_skin_deformer& skin, const ufbx_node* node) noexcept
    {
        return std::any_of(skin.clusters.begin(), skin.clusters.end(),
                           [&](const ufbx_skin_cluster* cluster) { return cluster->bone_node == node; });
    }

    void buildSkeleton(SkinGroup& group, ModelData& model)
    {
        // Every node between a bound bone and the anchor is a joint, and so is every bone below a joint.
        std::unordered_set<const ufbx_node*> needed;
        for (const ufbx_node* bone : group.bones)
        {
            for (const ufbx_node* node = bone; node != nullptr && node != group.anchor; node = node->parent)
            {
                needed.insert(node);
            }
        }
        std::vector<const ufbx_node*> pending;
        const auto pushChildren = [&](const ufbx_node* parent) {
            for (usize c = parent->children.count; c > 0; --c)
            {
                pending.push_back(parent->children.data[c - 1]);
            }
        };
        if (group.anchor != nullptr)
        {
            pushChildren(group.anchor);
        }
        while (!pending.empty())
        {
            const ufbx_node* node = pending.back();
            pending.pop_back();
            if (!needed.contains(node) && !isBone(node))
            {
                continue;
            }
            group.index.emplace(node, static_cast<u32>(group.joints.size()));
            group.joints.push_back(node);
            pushChildren(node);
        }
        if (group.joints.empty() || group.joints.size() > kMaxJoints)
        {
            ILL_LOG_WARN("Assets", "skipping a skin with {} joints (1 to {} are supported)",
                         group.joints.size(), kMaxJoints);
            group.index.clear();
            return;
        }

        Skeleton skeleton;
        if (const ufbx_skin_deformer* skin = firstSkinOf(group))
        {
            skeleton.name = std::string(view(skin->name));
        }
        else
        {
            // Without a skin the rest pose is the nodes' default transforms.
            skeleton.name = nodeName(*group.joints.front());
        }
        skeleton.rootTransform = group.anchor != nullptr ? toMat4(group.anchor->node_to_world) : Mat4(1.0f);
        skeleton.joints.resize(group.joints.size());
        for (usize j = 0; j < group.joints.size(); ++j)
        {
            const ufbx_node& node = *group.joints[j];
            SkeletonJoint& joint = skeleton.joints[j];
            joint.name = nodeName(node);
            const auto parent = group.index.find(node.parent);
            joint.parent = parent != group.index.end() ? static_cast<i32>(parent->second) : -1;
            joint.translation = toVec3(node.local_transform.translation);
            joint.rotation = toQuat(node.local_transform.rotation);
            joint.scale = toVec3(node.local_transform.scale);
            joint.inverseBind = toMat4(ufbx_matrix_invert(&node.node_to_world));
        }
        // Bound joints take the bind pose of their clusters: model space is the bind-time world space that
        // skinned vertices are moved to (geometry_to_world), so inverseBind * world = geometry_to_bone.
        std::unordered_set<const ufbx_node*> bound;
        for (const ufbx_skin_deformer* skin : m_scene.skin_deformers)
        {
            for (const ufbx_skin_cluster* cluster : skin->clusters)
            {
                const auto joint = group.index.find(cluster->bone_node);
                if (joint == group.index.end() || !bound.insert(cluster->bone_node).second)
                {
                    continue;
                }
                const ufbx_matrix worldToGeometry = ufbx_matrix_invert(&cluster->geometry_to_world);
                skeleton.joints[joint->second].inverseBind =
                    toMat4(ufbx_matrix_mul(&cluster->geometry_to_bone, &worldToGeometry));
            }
        }
        RigMapReport report;
        skeleton.rig = generateRigMap(skeleton, &report);
        for (const std::string& warning : report.warnings)
        {
            ILL_LOG_INFO("Assets", "skin '{}': {}", skeleton.name, warning);
        }
        group.skeleton = static_cast<i32>(model.skins.size());
        for (const ufbx_node* joint : group.joints)
        {
            m_joints.insert(joint);
        }
        model.skins.push_back(std::move(skeleton));
    }

    const ufbx_skin_deformer* firstSkinOf(const SkinGroup& group) const
    {
        for (usize s = 0; s < m_skinGroup.size(); ++s)
        {
            if (m_skinGroup[s] >= 0 && &m_groups.at(static_cast<usize>(m_skinGroup[s])) == &group)
            {
                return m_scene.skin_deformers.data[s];
            }
        }
        return nullptr;
    }

    const SkinGroup* groupOf(const ufbx_skin_deformer& skin) const
    {
        const i32 group = m_skinGroup.at(skin.typed_id);
        if (group < 0 || m_groups.at(static_cast<usize>(group)).skeleton < 0)
        {
            return nullptr;
        }
        return &m_groups.at(static_cast<usize>(group));
    }

    // --- Textures and materials ----------------------------------------------------------------------------

    void markTexture(const ufbx_material_map& map, bool srgb)
    {
        if (const ufbx_texture* texture = fileTexture(map))
        {
            TextureFile& file = m_textureFiles.at(texture->file_index);
            file.used = true;
            file.srgb = file.srgb || srgb;
        }
    }

    void markTextures()
    {
        m_textureFiles.assign(m_scene.texture_files.count, TextureFile{});
        for (const ufbx_material* material : m_scene.materials)
        {
            const ufbx_material_pbr_maps& pbr = material->pbr;
            markTexture(pbr.base_color, true);
            markTexture(pbr.emission_color, true);
            markTexture(pbr.normal_map, false);
            markTexture(material->fbx.normal_map, false);
            markTexture(pbr.roughness, false);
            markTexture(pbr.metalness, false);
            markTexture(pbr.ambient_occlusion, false);
        }
    }

    // Reads the bytes of @p file: embedded content, else the file next to the model (its relative path, its
    // name, or its name in a "textures" folder).
    bool readTexture(const ufbx_texture_file& file, std::vector<std::byte>& bytes)
    {
        if (file.content.size > 0)
        {
            const auto* data = static_cast<const std::byte*>(file.content.data);
            bytes.assign(data, data + file.content.size);
            return true;
        }
        std::vector<std::string> candidates;
        const std::string relative = slashes(view(file.relative_filename));
        if (!relative.empty() && !isAbsolute(relative))
        {
            candidates.push_back(relative);
        }
        for (const ufbx_string& name : {file.relative_filename, file.filename, file.absolute_filename})
        {
            const std::string path = slashes(view(name));
            const std::string_view base = baseName(path);
            if (!base.empty())
            {
                candidates.emplace_back(base);
                candidates.push_back(std::format("textures/{}", base));
                candidates.push_back(std::format("Textures/{}", base));
            }
        }
        for (const std::string& candidate : candidates)
        {
            const auto path = VirtualFileSystem::normalizePath(m_directory + candidate);
            if (path && m_files.exists(*path) && m_files.readFile(*path, bytes) == FileError::None)
            {
                if (m_dependencies != nullptr)
                {
                    m_dependencies->push_back(*path);
                }
                return true;
            }
        }
        return false;
    }

    std::optional<Image> decodeFile(usize index, bool srgb)
    {
        const ufbx_texture_file& file = m_scene.texture_files.data[index];
        const std::string name(
            view(file.relative_filename.length > 0 ? file.relative_filename : file.filename));
        std::vector<std::byte> bytes;
        if (!readTexture(file, bytes))
        {
            ILL_LOG_WARN("Assets", "texture '{}' is neither embedded nor next to the model; it is left out",
                         name);
            return std::nullopt;
        }
        std::string error;
        std::optional<Image> image = decodeImage(bytes, srgb, &error);
        if (!image)
        {
            ILL_LOG_WARN("Assets", "cannot decode texture '{}' ({}); it is left out", name, error);
        }
        return image;
    }

    void loadImages(ModelData& model)
    {
        for (usize i = 0; i < m_textureFiles.size(); ++i)
        {
            TextureFile& file = m_textureFiles[i];
            if (!file.used)
            {
                continue;
            }
            std::optional<Image> image = decodeFile(i, file.srgb);
            if (image)
            {
                generateMips(*image);
                file.image = static_cast<i32>(model.images.size());
                model.images.push_back(std::move(*image));
            }
        }
        m_images = &model.images;
    }

    TextureRef textureRef(const ufbx_material_map& map) const
    {
        TextureRef ref;
        if (const ufbx_texture* texture = fileTexture(map))
        {
            ref.image = m_textureFiles.at(texture->file_index).image;
            ref.wrapU = wrapOf(texture->wrap_u);
            ref.wrapV = wrapOf(texture->wrap_v);
        }
        return ref;
    }

    static i32 fileIndex(const ufbx_material_map& map) noexcept
    {
        const ufbx_texture* texture = fileTexture(map);
        return texture != nullptr ? static_cast<i32>(texture->file_index) : -1;
    }

    // glTF keeps roughness in G and metalness in B of one image: one file is used as it is, two greyscale
    // files are packed into a new image (a missing one reads as 1, so its factor applies alone).
    TextureRef metallicRoughness(const ufbx_material& material)
    {
        const i32 roughness = fileIndex(material.pbr.roughness);
        const i32 metalness = fileIndex(material.pbr.metalness);
        if (roughness < 0 && metalness < 0)
        {
            return {};
        }
        const ufbx_material_map& source = roughness >= 0 ? material.pbr.roughness : material.pbr.metalness;
        TextureRef ref = textureRef(source);
        if (roughness == metalness)
        {
            return ref;
        }
        const auto combined = std::find_if(m_combined.begin(), m_combined.end(), [&](const CombinedImage& c) {
            return c.roughness == roughness && c.metalness == metalness;
        });
        if (combined != m_combined.end())
        {
            ref.image = combined->image;
            return ref;
        }
        ref.image = packMetallicRoughness(roughness, metalness);
        m_combined.push_back(CombinedImage{roughness, metalness, ref.image});
        return ref;
    }

    i32 packMetallicRoughness(i32 roughness, i32 metalness)
    {
        const auto mip0 = [&](i32 file) -> const Image* {
            if (file < 0)
            {
                return nullptr;
            }
            const i32 image = m_textureFiles.at(static_cast<usize>(file)).image;
            return image >= 0 ? &m_images->at(static_cast<usize>(image)) : nullptr;
        };
        const Image* rough = mip0(roughness);
        const Image* metal = mip0(metalness);
        if (rough != nullptr && metal != nullptr &&
            (rough->width() != metal->width() || rough->height() != metal->height()))
        {
            ILL_LOG_WARN("Assets",
                         "roughness and metalness textures differ in size; the metalness one is left out");
            metal = nullptr;
        }
        const Image* size = rough != nullptr ? rough : metal;
        if (size == nullptr)
        {
            return -1;
        }
        Image packed = makeSolidImage(size->width(), size->height(), Vec4(1.0f), ImageFormat::RGBA8);
        const std::span<const std::byte> roughPixels =
            rough != nullptr ? rough->mip(0) : std::span<const std::byte>();
        const std::span<const std::byte> metalPixels =
            metal != nullptr ? metal->mip(0) : std::span<const std::byte>();
        const usize pixels = static_cast<usize>(size->width()) * size->height();
        for (usize p = 0; p < pixels; ++p)
        {
            if (!roughPixels.empty())
            {
                packed.data[p * 4 + 1] = roughPixels[p * 4];
            }
            if (!metalPixels.empty())
            {
                packed.data[p * 4 + 2] = metalPixels[p * 4];
            }
        }
        generateMips(packed);
        m_images->push_back(std::move(packed));
        return static_cast<i32>(m_images->size() - 1);
    }

    // Opacity from the PBR view, else from the "Opacity" property or the transparency of FBX materials.
    static f32 opacityOf(const ufbx_material& material)
    {
        if (material.pbr.opacity.has_value)
        {
            return static_cast<f32>(material.pbr.opacity.value_real);
        }
        if (ufbx_find_prop(&material.props, "Opacity") != nullptr)
        {
            return static_cast<f32>(ufbx_find_real(&material.props, "Opacity", 1.0));
        }
        if (material.fbx.transparency_factor.has_value && material.fbx.transparency_color.has_value)
        {
            const ufbx_vec4& color = material.fbx.transparency_color.value_vec4;
            const double transparency =
                material.fbx.transparency_factor.value_real * (color.x + color.y + color.z) / 3.0;
            return static_cast<f32>(1.0 - transparency);
        }
        return 1.0f;
    }

    MaterialData convertMaterial(const ufbx_material& source)
    {
        MaterialData material;
        material.name = std::string(view(source.name));
        const ufbx_material_pbr_maps& pbr = source.pbr;
        const f32 base = static_cast<f32>(pbr.base_factor.value_real);
        const Vec3 color = toVec3(pbr.base_color.value_vec3) * base;
        const f32 opacity = std::clamp(opacityOf(source), 0.0f, 1.0f);
        material.baseColorFactor = Vec4(color, opacity);
        material.metallicFactor = pbr.metalness.has_value ? static_cast<f32>(pbr.metalness.value_real) : 0.0f;
        material.roughnessFactor =
            pbr.roughness.has_value ? static_cast<f32>(pbr.roughness.value_real) : 1.0f;
        material.metallicFactor = std::clamp(material.metallicFactor, 0.0f, 1.0f);
        material.roughnessFactor = std::clamp(material.roughnessFactor, 0.0f, 1.0f);
        material.emissiveFactor =
            toVec3(pbr.emission_color.value_vec3) * static_cast<f32>(pbr.emission_factor.value_real);
        material.baseColorTexture = textureRef(pbr.base_color);
        material.metallicRoughnessTexture = metallicRoughness(source);
        material.normalTexture =
            textureRef(pbr.normal_map.texture != nullptr ? pbr.normal_map : source.fbx.normal_map);
        material.occlusionTexture = textureRef(pbr.ambient_occlusion);
        material.emissiveTexture = textureRef(pbr.emission_color);
        material.doubleSided = source.features.double_sided.enabled;

        // Alpha in the base colour texture is a cutout; a uniform opacity below one blends.
        const i32 opacityFile =
            fileIndex(pbr.opacity) >= 0 ? fileIndex(pbr.opacity) : fileIndex(source.fbx.transparency_factor);
        if (opacityFile >= 0 && opacityFile == fileIndex(pbr.base_color))
        {
            material.alphaMode = AlphaMode::Mask;
        }
        else if (opacity < 1.0f)
        {
            material.alphaMode = AlphaMode::Blend;
        }
        else if (opacityFile >= 0)
        {
            ILL_LOG_INFO("Assets", "material '{}': an opacity texture apart from the base colour is ignored",
                         material.name);
        }
        return material;
    }

    // --- Meshes --------------------------------------------------------------------------------------------

    bool convertMesh(const ufbx_mesh& source, const ModelData& model, MeshData& mesh, std::string& error)
    {
        const ufbx_skin_deformer* skin =
            source.skin_deformers.count > 0 ? source.skin_deformers.data[0] : nullptr;
        if (source.skin_deformers.count > 1)
        {
            ILL_LOG_WARN("Assets", "mesh '{}' has {} skins; only the first is used", view(source.name),
                         source.skin_deformers.count);
        }
        const SkinGroup* group = skin != nullptr ? groupOf(*skin) : nullptr;
        std::vector<i32> clusterJoint;
        Mat4 toModel(1.0f);
        if (group != nullptr)
        {
            clusterJoint.assign(skin->clusters.count, -1);
            bool placed = false;
            for (usize c = 0; c < skin->clusters.count; ++c)
            {
                const ufbx_skin_cluster& cluster = *skin->clusters.data[c];
                const auto joint = group->index.find(cluster.bone_node);
                if (joint != group->index.end())
                {
                    clusterJoint[c] = static_cast<i32>(joint->second);
                    if (!placed)
                    {
                        toModel = toMat4(cluster.geometry_to_world);
                        placed = true;
                    }
                }
            }
        }
        const Mat3 normalToModel = glm::transpose(glm::inverse(Mat3(toModel)));
        if (source.blend_deformers.count > 0)
        {
            ILL_LOG_INFO("Assets", "mesh '{}': blend shapes are ignored", view(source.name));
        }

        std::vector<Vertex> vertices;
        std::vector<u32> colors;
        std::vector<SkinVertex> skinStream;
        vertices.reserve(source.num_triangles * 3);
        std::vector<u32> triangle(std::max<usize>(source.max_face_triangles, 1) * 3);
        std::vector<detail::Influence> influences;
        const bool hasColors = source.vertex_color.exists;
        const bool hasTangents = source.vertex_tangent.exists && source.vertex_bitangent.exists;
        for (const ufbx_mesh_part& part : source.material_parts)
        {
            Submesh submesh;
            submesh.indexOffset = static_cast<u32>(vertices.size());
            for (const u32 faceIndex : part.face_indices)
            {
                const ufbx_face face = source.faces.data[faceIndex];
                if (face.num_indices < 3)
                {
                    continue;
                }
                const u32 count = ufbx_triangulate_face(triangle.data(), triangle.size(), &source, face);
                for (usize k = 0; k < static_cast<usize>(count) * 3; ++k)
                {
                    const usize index = triangle[k];
                    Vertex vertex;
                    vertex.position = toVec3(ufbx_get_vertex_vec3(&source.vertex_position, index));
                    if (source.vertex_normal.exists)
                    {
                        vertex.normal = toVec3(ufbx_get_vertex_vec3(&source.vertex_normal, index));
                    }
                    if (source.vertex_uv.exists)
                    {
                        const ufbx_vec2 uv = ufbx_get_vertex_vec2(&source.vertex_uv, index);
                        vertex.uv = Vec2(static_cast<f32>(uv.x), 1.0f - static_cast<f32>(uv.y));
                    }
                    if (hasTangents)
                    {
                        vertex.tangent = tangentOf(
                            vertex.normal, toVec3(ufbx_get_vertex_vec3(&source.vertex_tangent, index)),
                            toVec3(ufbx_get_vertex_vec3(&source.vertex_bitangent, index)));
                    }
                    if (group != nullptr)
                    {
                        vertex.position = Vec3(toModel * Vec4(vertex.position, 1.0f));
                        vertex.normal = normalToModel * vertex.normal;
                        if (vertex.tangent.w != 0.0f)
                        {
                            vertex.tangent =
                                Vec4(glm::normalize(Mat3(toModel) * Vec3(vertex.tangent)), vertex.tangent.w);
                        }
                        skinStream.push_back(
                            skinVertex(*skin, clusterJoint, source.vertex_indices.data[index], influences));
                    }
                    const f32 length = glm::length(vertex.normal);
                    vertex.normal = length > 0.0f ? vertex.normal / length : Vec3(0.0f, 1.0f, 0.0f);
                    if (hasColors)
                    {
                        const ufbx_vec4 c = ufbx_get_vertex_vec4(&source.vertex_color, index);
                        colors.push_back(
                            detail::packColor(Vec4(static_cast<f32>(c.x), static_cast<f32>(c.y),
                                                   static_cast<f32>(c.z), static_cast<f32>(c.w))));
                    }
                    vertices.push_back(vertex);
                }
            }
            submesh.indexCount = static_cast<u32>(vertices.size()) - submesh.indexOffset;
            if (submesh.indexCount == 0)
            {
                continue;
            }
            submesh.material = part.index < source.materials.count
                                   ? static_cast<i32>(source.materials.data[part.index]->typed_id)
                                   : -1;
            mesh.submeshes.push_back(submesh);
        }

        // One vertex per distinct corner: ufbx compacts the streams in place and writes the indices.
        mesh.indices.resize(vertices.size());
        if (!vertices.empty())
        {
            std::array<ufbx_vertex_stream, 3> streams{};
            usize streamCount = 0;
            streams.at(streamCount++) = {vertices.data(), vertices.size(), sizeof(Vertex)};
            if (hasColors)
            {
                streams.at(streamCount++) = {colors.data(), colors.size(), sizeof(u32)};
            }
            if (group != nullptr)
            {
                streams.at(streamCount++) = {skinStream.data(), skinStream.size(), sizeof(SkinVertex)};
            }
            const ufbx_allocator_opts allocator = allocatorOptions(kMaxParserBytes);
            ufbx_error generateError{};
            const usize unique = ufbx_generate_indices(streams.data(), streamCount, mesh.indices.data(),
                                                       mesh.indices.size(), &allocator, &generateError);
            if (generateError.type != UFBX_ERROR_NONE)
            {
                error = std::format("mesh '{}': {}", view(source.name), describe(generateError));
                return false;
            }
            vertices.resize(unique);
            colors.resize(hasColors ? unique : 0);
            skinStream.resize(group != nullptr ? unique : 0);
        }
        mesh.vertices = std::move(vertices);
        mesh.colors = std::move(colors);
        mesh.computeBounds();
        if (group != nullptr)
        {
            mesh.skin = std::move(skinStream);
            mesh.skeleton = group->skeleton;
            detail::computeJointBounds(mesh,
                                       model.skins.at(static_cast<usize>(group->skeleton)).joints.size());
        }
        return true;
    }

    // Tangent and bitangent sign for UVs with a top-left origin (the v axis flips, and with it the sign).
    static Vec4 tangentOf(Vec3 normal, Vec3 tangent, Vec3 bitangent) noexcept
    {
        const f32 length = glm::length(tangent);
        if (!(length > 0.0f) || !std::isfinite(length))
        {
            return Vec4(0.0f);
        }
        const f32 sign = glm::dot(glm::cross(normal, tangent), bitangent) > 0.0f ? -1.0f : 1.0f;
        return Vec4(tangent / length, sign);
    }

    static SkinVertex skinVertex(const ufbx_skin_deformer& skin, std::span<const i32> clusterJoint,
                                 u32 vertex, std::vector<detail::Influence>& influences)
    {
        influences.clear();
        if (vertex < skin.vertices.count)
        {
            const ufbx_skin_vertex& weights = skin.vertices.data[vertex];
            for (u32 w = 0; w < weights.num_weights; ++w)
            {
                const ufbx_skin_weight& weight = skin.weights.data[weights.weight_begin + w];
                const f32 value = static_cast<f32>(weight.weight);
                if (weight.cluster_index >= clusterJoint.size() || clusterJoint[weight.cluster_index] < 0 ||
                    !(value > 0.0f) || !std::isfinite(value))
                {
                    continue;
                }
                const auto joint = static_cast<u32>(clusterJoint[weight.cluster_index]);
                const auto same = std::find_if(influences.begin(), influences.end(),
                                               [&](const detail::Influence& i) { return i.joint == joint; });
                if (same != influences.end())
                {
                    same->weight += value;
                }
                else
                {
                    influences.push_back(detail::Influence{value, joint});
                }
            }
        }
        return detail::packInfluences(influences);
    }

    // --- Nodes and animations ------------------------------------------------------------------------------

    void convertNodes(ModelData& model) const
    {
        std::vector<std::pair<const ufbx_node*, i32>> pending;
        const ufbx_node* root = m_scene.root_node;
        for (usize c = root->children.count; c > 0; --c)
        {
            pending.emplace_back(root->children.data[c - 1], -1);
        }
        while (!pending.empty())
        {
            const auto [node, parent] = pending.back();
            pending.pop_back();
            ModelNode out;
            out.name = std::string(view(node->name));
            out.localMatrix = toMat4(node->node_to_parent);
            out.parent = parent;
            out.mesh = node->mesh != nullptr ? static_cast<i32>(node->mesh->typed_id) : -1;
            model.nodes.push_back(std::move(out));
            const auto index = static_cast<i32>(model.nodes.size() - 1);
            for (usize c = node->children.count; c > 0; --c)
            {
                pending.emplace_back(node->children.data[c - 1], index);
            }
        }
    }

    void convertAnimations(ModelData& model) const
    {
        const double fps = m_scene.settings.frames_per_second > 0.0 ? m_scene.settings.frames_per_second
                                                                    : kDefaultFramesPerSecond;
        for (usize a = 0; a < m_scene.anim_stacks.count; ++a)
        {
            const ufbx_anim_stack& stack = *m_scene.anim_stacks.data[a];
            const std::string name =
                detail::uniqueClipName(std::string(view(stack.name)), a, model.animations);
            if (!hasKeyframes(stack))
            {
                ILL_LOG_INFO("Assets", "skipping take '{}': it has no keyframes", name);
                continue;
            }
            ufbx_bake_opts options{};
            options.temp_allocator = allocatorOptions(kMaxParserBytes);
            options.result_allocator = allocatorOptions(kMaxParserBytes);
            options.trim_start_time = true;
            options.resample_rate = fps;
            options.key_reduction_enabled = true;
            options.key_reduction_rotation = true;
            ufbx_error bakeError{};
            const std::unique_ptr<ufbx_baked_anim, BakeDeleter> baked(
                ufbx_bake_anim(&m_scene, stack.anim, &options, &bakeError));
            if (!baked)
            {
                ILL_LOG_WARN("Assets", "skipping take '{}': {}", name, describe(bakeError));
                continue;
            }
            AnimationClip clip;
            clip.name = name;
            for (const ufbx_baked_node& track : baked->nodes)
            {
                const ufbx_node* node = m_scene.nodes.data[track.typed_id];
                if (!m_joints.contains(node))
                {
                    continue;
                }
                const std::string joint = nodeName(*node);
                addChannel(clip, joint, AnimationPath::Translation, track.translation_keys);
                addRotationChannel(clip, joint, track.rotation_keys);
                addChannel(clip, joint, AnimationPath::Scale, track.scale_keys);
            }
            if (clip.channels.empty())
            {
                ILL_LOG_INFO("Assets", "skipping take '{}': it moves no joint", clip.name);
                continue;
            }
            std::stable_sort(clip.channels.begin(), clip.channels.end(),
                             [](const AnimationChannel& x, const AnimationChannel& y) {
                                 return x.joint != y.joint ? x.joint < y.joint : x.path < y.path;
                             });
            clip.skeleton = detail::sourceSkeleton(clip, model.skins);
            model.animations.push_back(std::move(clip));
        }
    }

    // False for an empty take (Mixamo files carry a "Take 001" beside their clip).
    static bool hasKeyframes(const ufbx_anim_stack& stack) noexcept
    {
        for (const ufbx_anim_layer* layer : stack.layers)
        {
            for (const ufbx_anim_value* value : layer->anim_values)
            {
                for (const ufbx_anim_curve* curve : value->curves)
                {
                    if (curve != nullptr && curve->keyframes.count > 0)
                    {
                        return true;
                    }
                }
            }
        }
        return false;
    }

    template <typename Key>
    static bool increasing(const Key* keys, usize count) noexcept
    {
        for (usize i = 0; i < count; ++i)
        {
            if (!std::isfinite(keys[i].time) || (i > 0 && !(keys[i].time > keys[i - 1].time)))
            {
                return false;
            }
        }
        return count > 0;
    }

    static void addChannel(AnimationClip& clip, const std::string& joint, AnimationPath path,
                           const ufbx_baked_vec3_list& keys)
    {
        if (!increasing(keys.data, keys.count))
        {
            return;
        }
        AnimationChannel channel;
        channel.joint = joint;
        channel.path = path;
        channel.times.reserve(keys.count);
        channel.values.reserve(keys.count);
        for (const ufbx_baked_vec3& key : keys)
        {
            channel.times.push_back(static_cast<f32>(key.time));
            channel.values.emplace_back(toVec3(key.value), 0.0f);
        }
        clip.duration = std::max(clip.duration, channel.times.back());
        clip.channels.push_back(std::move(channel));
    }

    static void addRotationChannel(AnimationClip& clip, const std::string& joint,
                                   const ufbx_baked_quat_list& keys)
    {
        if (!increasing(keys.data, keys.count))
        {
            return;
        }
        AnimationChannel channel;
        channel.joint = joint;
        channel.path = AnimationPath::Rotation;
        channel.times.reserve(keys.count);
        channel.values.reserve(keys.count);
        Quat previous(1.0f, 0.0f, 0.0f, 0.0f);
        for (usize i = 0; i < keys.count; ++i)
        {
            Quat q = toQuat(keys.data[i].value);
            // Neighbouring keys in one hemisphere, so that interpolation takes the short way.
            if (i > 0 && glm::dot(q, previous) < 0.0f)
            {
                q = -q;
            }
            previous = q;
            channel.times.push_back(static_cast<f32>(keys.data[i].time));
            channel.values.emplace_back(q.x, q.y, q.z, q.w);
        }
        clip.duration = std::max(clip.duration, channel.times.back());
        clip.channels.push_back(std::move(channel));
    }

    void reportIgnored() const
    {
        if (m_scene.cameras.count > 0 || m_scene.lights.count > 0 || m_scene.constraints.count > 0)
        {
            ILL_LOG_INFO("Assets", "ignoring {} cameras, {} lights and {} constraints of the FBX file",
                         m_scene.cameras.count, m_scene.lights.count, m_scene.constraints.count);
        }
    }

    const VirtualFileSystem& m_files;
    const ufbx_scene& m_scene;
    std::string m_directory;
    std::vector<std::string>* m_dependencies;
    std::vector<SkinGroup> m_groups;
    std::vector<i32> m_skinGroup; // per skin deformer: its group, or -1
    std::unordered_set<const ufbx_node*> m_joints;
    std::vector<TextureFile> m_textureFiles;
    std::vector<CombinedImage> m_combined;
    std::vector<Image>* m_images = nullptr;
};

bool endsWithNoCase(std::string_view text, std::string_view suffix) noexcept
{
    if (text.size() < suffix.size())
    {
        return false;
    }
    const std::string_view tail = text.substr(text.size() - suffix.size());
    return std::equal(tail.begin(), tail.end(), suffix.begin(), [](char a, char b) {
        return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b));
    });
}

} // namespace

std::optional<ModelData> loadFbx(const VirtualFileSystem& files, std::string_view virtualPath,
                                 std::string* error, std::vector<std::string>* dependencies)
{
    ILL_PROFILE_SCOPE();
    const auto fail = [&](std::string message) -> std::optional<ModelData> {
        if (error != nullptr)
        {
            *error = std::format("{}: {}", virtualPath, message);
        }
        return std::nullopt;
    };

    std::vector<std::byte> file;
    if (const FileError result = files.readFile(virtualPath, file); result != FileError::None)
    {
        return fail(std::string(fileErrorName(result)));
    }
    if (file.size() > kMaxFileBytes)
    {
        return fail(std::format("the file is larger than {} bytes", kMaxFileBytes));
    }
    if (dependencies != nullptr)
    {
        dependencies->clear();
        if (const auto normalized = VirtualFileSystem::normalizePath(virtualPath))
        {
            dependencies->push_back(*normalized);
        }
    }

    const u64 limit = std::clamp<u64>(static_cast<u64>(file.size()) * kParserBytesPerFileByte,
                                      kMinParserBytes, kMaxParserBytes);
    ufbx_load_opts options{};
    options.temp_allocator = allocatorOptions(limit);
    options.result_allocator = allocatorOptions(limit);
    options.file_format = UFBX_FILE_FORMAT_FBX;
    options.no_format_from_extension = true;
    options.node_depth_limit = kMaxNodeDepth;
    options.generate_missing_normals = true;
    options.clean_skin_weights = true;
    options.use_blender_pbr_material = true;
    options.target_axes = ufbx_axes_right_handed_y_up;
    options.target_unit_meters = 1.0;
    options.space_conversion = UFBX_SPACE_CONVERSION_MODIFY_GEOMETRY;
    options.geometry_transform_handling = UFBX_GEOMETRY_TRANSFORM_HANDLING_MODIFY_GEOMETRY;
    options.inherit_mode_handling = UFBX_INHERIT_MODE_HANDLING_COMPENSATE_NO_FALLBACK;
    options.pivot_handling = UFBX_PIVOT_HANDLING_ADJUST_TO_ROTATION_PIVOT;

    ufbx_error loadError{};
    const std::unique_ptr<ufbx_scene, SceneDeleter> scene(
        ufbx_load_memory(file.data(), file.size(), &options, &loadError));
    if (!scene)
    {
        return fail(describe(loadError));
    }
    file = {};

    ModelData model;
    std::string message;
    Importer importer(files, *scene, virtualPath, dependencies);
    if (!importer.run(model, message))
    {
        return fail(message);
    }
    ILL_LOG_DEBUG("Assets",
                  "loaded {}: {} meshes, {} materials, {} images, {} nodes, {} skins, {} animations",
                  virtualPath, model.meshes.size(), model.materials.size(), model.images.size(),
                  model.nodes.size(), model.skins.size(), model.animations.size());
    return model;
}

bool isModelFile(std::string_view path) noexcept
{
    return endsWithNoCase(path, ".gltf") || endsWithNoCase(path, ".glb") || endsWithNoCase(path, ".fbx");
}

std::optional<ModelData> loadModelFile(const VirtualFileSystem& files, std::string_view virtualPath,
                                       std::string* error, std::vector<std::string>* dependencies)
{
    return endsWithNoCase(virtualPath, ".fbx") ? loadFbx(files, virtualPath, error, dependencies)
                                               : loadGltf(files, virtualPath, error, dependencies);
}

} // namespace illusion
