#pragma once

/// @file
/// CPU-side models (meshes, PBR materials, images, node hierarchy), glTF 2.0 and FBX import.

#include <illusion/assets/Image.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace illusion
{

class VirtualFileSystem;

/// How a material's alpha is used.
enum class AlphaMode : u8
{
    Opaque, ///< Alpha is ignored.
    Mask,   ///< Pixels with alpha below MaterialData::alphaCutoff are discarded.
    Blend,  ///< Alpha blending (rendered after opaque objects).
};

/// Texture addressing outside [0, 1].
enum class TextureWrap : u8
{
    Repeat,       ///< Tile.
    ClampToEdge,  ///< Clamp.
    MirrorRepeat, ///< Tile with mirroring.
};

/// A texture used by a material.
struct TextureRef
{
    i32 image = -1;                          ///< Index into ModelData::images, or -1 for none.
    TextureWrap wrapU = TextureWrap::Repeat; ///< Horizontal wrapping.
    TextureWrap wrapV = TextureWrap::Repeat; ///< Vertical wrapping.

    /// Returns true if a texture is assigned.
    [[nodiscard]] bool isSet() const noexcept { return image >= 0; }
};

/// Physically based metallic-roughness material (the glTF 2.0 model).
struct MaterialData
{
    std::string name;                        ///< Material name.
    Vec4 baseColorFactor{1.0f};              ///< Linear base colour multiplier.
    f32 metallicFactor = 1.0f;               ///< Metalness multiplier.
    f32 roughnessFactor = 1.0f;              ///< Perceptual roughness multiplier.
    Vec3 emissiveFactor{0.0f};               ///< Linear emissive colour.
    f32 normalScale = 1.0f;                  ///< Normal map strength.
    f32 occlusionStrength = 1.0f;            ///< Ambient occlusion strength.
    f32 alphaCutoff = 0.5f;                  ///< Mask threshold.
    AlphaMode alphaMode = AlphaMode::Opaque; ///< Alpha usage.
    bool doubleSided = false;                ///< Disables back-face culling.
    /// Bend in the scene's Wind: metres of sideways offset per m/s of wind at 1 m above the object's
    /// origin, growing with the height squared (trees, grass stems). 0 keeps the object rigid.
    f32 windSway = 0.0f;
    /// Flutter in the Wind: metres of fast, small jitter per m/s of wind (leaves, grass blades).
    f32 windFlutter = 0.0f;
    /// Thin-surface translucency (KHR_materials_diffuse_transmission): the fraction of diffuse light that
    /// passes through the surface to the other side, so that leaves glow when lit from behind. 0 is opaque
    /// to light, 1 sends all diffuse light through. Metals do not transmit.
    f32 diffuseTransmission = 0.0f;
    /// Linear tint of the light that passes through (multiplied with the base colour).
    Vec3 diffuseTransmissionColor{1.0f};
    TextureRef baseColorTexture;         ///< sRGB base colour (+ alpha).
    TextureRef metallicRoughnessTexture; ///< Linear: roughness in G, metalness in B.
    TextureRef normalTexture;            ///< Tangent-space normal map.
    TextureRef occlusionTexture;         ///< Linear: occlusion in R.
    TextureRef emissiveTexture;          ///< sRGB emissive colour.
};

/// A node of the model hierarchy.
struct ModelNode
{
    std::string name;       ///< Node name.
    Mat4 localMatrix{1.0f}; ///< Transform relative to the parent.
    i32 parent = -1;        ///< Parent node index, or -1 for a root.
    i32 mesh = -1;          ///< Mesh index, or -1.
};

/// A model: everything a glTF or FBX file describes that the engine renders.
struct ModelData
{
    std::vector<MeshData> meshes;          ///< Meshes.
    std::vector<MaterialData> materials;   ///< Materials.
    std::vector<Image> images;             ///< Decoded images with full mip chains.
    std::vector<ModelNode> nodes;          ///< Nodes, parents before children.
    std::vector<Skeleton> skins;           ///< Skeletons of the glTF skins (`#skin/N`).
    std::vector<AnimationClip> animations; ///< Animations (`#animation/<name>`).

    /// World matrix of every node (parent chain applied), indexed like `nodes`.
    [[nodiscard]] std::vector<Mat4> worldMatrices() const;

    /// Bounds of all mesh instances in model space.
    [[nodiscard]] Aabb bounds() const;
};

/// Scales @p model uniformly by @p scale: vertex positions, bounds, node translations, and the translations
/// of joints, inverse bind matrices, skeleton roots and translation channels, so that the node hierarchy,
/// single meshes placed on their own and posed skinned meshes all come out @p scale times as large.
void scaleModel(ModelData& model, f32 scale);

/// generateLods() for every mesh of @p model. With MeshLodMode::Assembly, vertices where the submeshes of
/// different nodes touch (as the nodes place them) are kept, so that a wall cut into several meshes stays
/// closed whatever level each of them draws.
void generateLods(ModelData& model, const MeshLodSettings& settings);

/// Loads a glTF 2.0 file (.gltf with external or embedded buffers, or binary .glb) through @p files.
/// Supports triangle meshes, metallic-roughness materials, PNG and JPEG textures, and the node
/// hierarchy of the default scene. Unsupported required extensions (Draco, meshopt, KTX2) are errors.
/// Returns std::nullopt and sets @p error on failure. When @p dependencies is given, it receives the
/// normalized virtual paths of every file read (the model, external buffers and images).
[[nodiscard]] std::optional<ModelData> loadGltf(const VirtualFileSystem& files, std::string_view virtualPath,
                                                std::string* error = nullptr,
                                                std::vector<std::string>* dependencies = nullptr);

/// Loads an FBX file (binary or ASCII, 6.x and 7.x) through @p files into the same data as loadGltf()
/// (docs/adr/0070-fbx-import.md): units in metres, +y up, right-handed, +z forward; polygons triangulated;
/// pivots and geometric transforms baked into nodes and vertices; skins cut to four normalised influences
/// per vertex; every take resampled at the file's frame rate into a clip named after it. Textures are read
/// from the file when embedded, else next to it (a missing texture is a warning). Returns std::nullopt and
/// sets @p error on failure. When @p dependencies is given, it receives the normalized virtual paths of every
/// file read (the model and its external textures).
[[nodiscard]] std::optional<ModelData> loadFbx(const VirtualFileSystem& files, std::string_view virtualPath,
                                               std::string* error = nullptr,
                                               std::vector<std::string>* dependencies = nullptr);

/// True for a model file the engine imports: `.gltf`, `.glb` or `.fbx` (any case).
[[nodiscard]] bool isModelFile(std::string_view path) noexcept;

/// Loads the model at @p virtualPath with loadFbx() for `.fbx` files and loadGltf() otherwise.
[[nodiscard]] std::optional<ModelData> loadModelFile(const VirtualFileSystem& files,
                                                     std::string_view virtualPath,
                                                     std::string* error = nullptr,
                                                     std::vector<std::string>* dependencies = nullptr);

} // namespace illusion
