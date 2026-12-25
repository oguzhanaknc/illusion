#pragma once

/// @file
/// GPU-side meshes, textures, materials and lighting environments, referenced by small handles from ECS
/// components.
///
/// Uploads are synchronous (the call returns when the data is on the GPU); UploadQueue spreads models over
/// frames. Handles carry the generation of their slot: a released handle is stale at once, and its GPU
/// memory and slot are reused once the GPU finished the work submitted before the release (see
/// RenderResources::collect()). See docs/adr/0045-asset-catalog-and-file-watching.md.

#include <illusion/assets/Atmosphere.hpp>
#include <illusion/assets/Environment.hpp>
#include <illusion/assets/Model.hpp>
#include <illusion/assets/ShaderAsset.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/render/ReadbackRing.hpp>

#include <nvrhi/nvrhi.h>

#include <array>
#include <memory>
#include <span>
#include <string>
#include <vector>

namespace illusion
{

class RenderDevice;

/// Most layers of a texture array (RenderResources::createTextureArray()).
inline constexpr u32 kMaxTextureArrayLayers = 256;

/// Handle to a GPU mesh. Index 0 is never valid.
struct MeshHandle
{
    u32 index = 0;      ///< Slot (1-based; 0 = none).
    u32 generation = 0; ///< Use of the slot the handle was made for; a released handle is stale.
    /// Handles are equal when they refer to the same slot.
    friend bool operator==(const MeshHandle&, const MeshHandle&) noexcept = default;
};

/// Handle to a GPU texture.
struct TextureHandle
{
    u32 index = 0;      ///< Slot (1-based; 0 = none).
    u32 generation = 0; ///< Use of the slot the handle was made for; a released handle is stale.
    /// Handles are equal when they refer to the same slot.
    friend bool operator==(const TextureHandle&, const TextureHandle&) noexcept = default;
};

/// Handle to a material.
struct MaterialHandle
{
    u32 index = 0;      ///< Slot (1-based; 0 = the default material).
    u32 generation = 0; ///< Use of the slot the handle was made for; a released handle is stale.
    /// Handles are equal when they refer to the same slot.
    friend bool operator==(const MaterialHandle&, const MaterialHandle&) noexcept = default;
};

/// Handle to a material shader (see RenderResources::createShader()).
struct ShaderHandle
{
    u32 index = 0;      ///< Slot (1-based; 0 = none, which materials read as the standard shader).
    u32 generation = 0; ///< Use of the slot the handle was made for; a released handle is stale.
    /// Handles are equal when they refer to the same slot.
    friend bool operator==(const ShaderHandle&, const ShaderHandle&) noexcept = default;
};

/// Handle to a lighting environment (see RenderResources::createEnvironment()).
struct EnvironmentHandle
{
    u32 index = 0;      ///< Slot (1-based; 0 = none).
    u32 generation = 0; ///< Use of the slot the handle was made for; a released handle is stale.
    /// Handles are equal when they refer to the same slot.
    friend bool operator==(const EnvironmentHandle&, const EnvironmentHandle&) noexcept = default;
};

/// Resolution of the cube maps baked by RenderResources::createEnvironment().
struct EnvironmentDesc
{
    u32 cubeSize = 512; ///< Face size of the background cube map (rounded down to a power of two).
    u32 specularSize =
        256; ///< Face size of the prefiltered specular cube map (rounded down to a power of two).
    u32 sampleCount = 128; ///< GGX samples per texel when prefiltering (at least 1).
    /// Store bakes in a bake cache (RenderAssetCache) as BC6H; the session that bakes draws the half-float
    /// bake, later sessions upload the compressed one.
    bool compress = true;
};

/// The value of a material shader parameter, by name (MaterialDesc::shaderParameters).
struct ShaderParameterValue
{
    std::string name{};                               ///< Field of the shader's Parameters.
    std::array<f32, 4> value{0.0f, 0.0f, 0.0f, 0.0f}; ///< Components (ints and bools as numbers).
};

/// A texture of a material shader, by name (MaterialDesc::shaderTextures).
struct ShaderTextureValue
{
    std::string name{};      ///< Texture field of the shader's Parameters.
    TextureHandle texture{}; ///< The image (empty: the field's fallback).
};

/// A material: its shader and parameters with GPU textures (unset textures use neutral defaults).
///
/// The standard shader (an empty `shader` or RenderResources::standardShader()) takes its parameters and the
/// five textures from `parameters`, and so does the foliage shader, which an empty `shader` picks for
/// materials with diffuse transmission; every shader takes the alpha mode, two-sidedness and the wrap modes
/// of MaterialData::baseColorTexture from it. `shaderParameters` and `shaderTextures` then set the shader's
/// fields by name: fields they leave out keep the shader's defaults (for the standard shader, the values of
/// `parameters`), and names the shader does not declare are ignored, so a material outlives edits of its
/// shader.
struct MaterialDesc
{
    MaterialData parameters;         ///< Factors, alpha mode, wrapping; texture image indices are ignored.
    TextureHandle baseColor;         ///< sRGB base colour texture.
    TextureHandle metallicRoughness; ///< Roughness (G) and metalness (B).
    TextureHandle normal;            ///< Tangent-space normal map.
    TextureHandle occlusion;         ///< Occlusion (R).
    TextureHandle emissive;          ///< sRGB emissive texture.
    ShaderHandle shader{};           ///< The material shader (empty: the standard or foliage shader).
    std::vector<ShaderParameterValue> shaderParameters{}; ///< Values of the shader's parameters by name.
    std::vector<ShaderTextureValue> shaderTextures{}; ///< Textures of the shader's texture fields by name.
    bool receiveDecals = true; ///< Decals land on its opaque and alpha-masked surfaces (ADR 0066).
};

/// Handles created by uploading a ModelData, indexed like its meshes, images and materials.
struct ModelHandles
{
    std::vector<MeshHandle> meshes;        ///< One per ModelData mesh.
    std::vector<TextureHandle> textures;   ///< One per ModelData image (unset for unused images).
    std::vector<MaterialHandle> materials; ///< One per ModelData material.
};

/// Memory use of the shared resources (see RenderResources::statistics()).
struct RenderResourceStatistics
{
    u32 vertices = 0;         ///< Vertices in use in the vertex pool.
    u32 vertexCapacity = 0;   ///< Vertices the vertex pool holds.
    u32 indices = 0;          ///< Indices in use in the index pool.
    u32 indexCapacity = 0;    ///< Indices the index pool holds.
    u32 freeRanges = 0;       ///< Free ranges inside the used part of both pools (fragmentation).
    u32 retiring = 0;         ///< Released resources waiting for the GPU before they are freed.
    u32 materialCapacity = 0; ///< Records the material table holds.
    u32 textures = 0;         ///< Textures stored, the default textures included (as textureCount()).
    /// Bytes of the textures' levels on the GPU (released textures count until they are freed).
    u64 textureBytes = 0;
    /// Bytes the same textures would take uncompressed (RGBA8, or RGBA32F for float images).
    u64 textureBytesUncompressed = 0;
    u64 environmentBytes = 0; ///< Bytes of the environments' cube maps on the GPU (as textureBytes).
    /// Bytes the same environments would take as RGBA16F cube maps.
    u64 environmentBytesUncompressed = 0;
    /// Bytes of the texture levels left out by mip streaming (see RenderResources::setTextureMips()).
    u64 streamingSavedBytes = 0;
};

/// Owns GPU resources. Not thread-safe; use from the render thread.
class RenderResources : NonCopyable
{
public:
    /// Creates the resource store and its default textures and material.
    explicit RenderResources(RenderDevice& device);
    ~RenderResources();

    /// Uploads a mesh, and the MeshData::skin stream of a skinned one for the skinning pass.
    [[nodiscard]] MeshHandle createMesh(const MeshData& mesh, const char* debugName = "Mesh");

    /// Uploads an image with all its mips. Block-compressed images are uploaded as they are when the device
    /// samples BC formats (GpuInfo::textureCompressionBC) and decoded on the CPU otherwise.
    [[nodiscard]] TextureHandle createTexture(const Image& image, const char* debugName = "Texture");

    /// Uploads the levels of @p image from @p firstMip on (clamped to the last level), as createTexture()
    /// does; setTextureMips() changes the resident range later.
    [[nodiscard]] TextureHandle createTexture(const Image& image, u32 firstMip,
                                              const char* debugName = "Texture");

    /// Makes the levels `[firstMip, textureMipCount())` of @p texture resident (@p firstMip clamped to the
    /// last level): creates a texture for the new range, copies the levels both ranges share on the GPU,
    /// uploads the added ones from @p image, and binds it in place of the old texture once the GPU has
    /// finished writing it (in a later collect()), so materials never draw a half-written texture; the old
    /// texture is retired then. The handle stays valid; textureFirstMip() and statistics() report the new
    /// range at once, and both textures count until the old one is freed. Changing it again before the swap
    /// copies from the newest texture and replaces the pending one. @p image must be the image the texture
    /// was created from (same format, size and level count); it is needed only when levels are added. Returns
    /// false and changes nothing for an empty, invalid, released or default texture, a texture array, a raise
    /// without an image or a different image.
    bool setTextureMips(TextureHandle texture, u32 firstMip, const Image* image = nullptr);

    /// Uploads @p layers as one texture array for the `[TextureArray]` fields of material shaders: all of one
    /// format, size and level count (decoded on the CPU as createTexture() does). Returns an empty handle,
    /// with a warning in the log, for no layers, more than kMaxTextureArrayLayers or layers that differ. The
    /// handle is released with releaseTexture(); a 2D texture field given an array (or an array field a 2D
    /// texture) samples its fallback.
    [[nodiscard]] TextureHandle createTextureArray(std::span<const Image> layers,
                                                   const char* debugName = "Texture array");

    /// Layers of @p texture if it is a texture array, else 0 (also for an invalid or released handle).
    [[nodiscard]] u32 textureLayerCount(TextureHandle texture) const noexcept;

    /// First resident level of @p texture (0 for an invalid or released handle).
    [[nodiscard]] u32 textureFirstMip(TextureHandle texture) const noexcept;

    /// Levels of the image @p texture was created from (0 for an invalid or released handle).
    [[nodiscard]] u32 textureMipCount(TextureHandle texture) const noexcept;

    /// Creates a material.
    [[nodiscard]] MaterialHandle createMaterial(const MaterialDesc& desc);

    /// Creates the GPU shaders of every variant of the material shader @p shader (a compiled or cooked
    /// ShaderAsset); renderers build its pipelines when they first draw it and keep them. Returns an empty
    /// handle, with an error in the log, when a variant is missing or the device rejects its SPIR-V.
    [[nodiscard]] ShaderHandle createShader(const ShaderAsset& shader, const char* debugName = "Shader");

    /// Replaces @p shader with a new version of it (hot reload): renderers build its pipelines again in the
    /// next frame they draw, and its materials are laid out again from their parameters by name. Returns
    /// false and keeps the previous version when createShader() would fail. @p shader must be valid
    /// (asserted).
    bool updateShader(ShaderHandle shader, const ShaderAsset& asset);

    /// Releases @p shader like releaseMesh(); its materials draw with the standard (or foliage) shader from
    /// then on. The built-in shaders cannot be released (asserted). An empty handle is ignored.
    void releaseShader(ShaderHandle shader);

    /// The standard material shader (builtin:/shader/standard), which the engine compiles in.
    [[nodiscard]] ShaderHandle standardShader() const noexcept { return ShaderHandle{1}; }

    /// The error material shader (builtin:/shader/error), an unlit magenta checker for materials whose shader
    /// does not compile; the engine compiles it in.
    [[nodiscard]] ShaderHandle errorShader() const noexcept { return ShaderHandle{2}; }

    /// The foliage material shader (builtin:/shader/foliage): the standard shader in the TwoSidedFoliage
    /// shading model, which materials with an empty shader and MaterialData::diffuseTransmission above zero
    /// draw with.
    [[nodiscard]] ShaderHandle foliageShader() const noexcept { return ShaderHandle{3}; }

    /// The standard decal shader (builtin:/shader/decal, ADR 0066): base colour, normal, occlusion,
    /// roughness, metallic and emission from textures and factors, with an atlas frame per Decal::variant.
    [[nodiscard]] ShaderHandle decalShader() const noexcept { return ShaderHandle{4}; }

    /// The standard terrain shader (builtin:/shader/terrain, ADR 0074), which terrains without a material
    /// draw with.
    [[nodiscard]] ShaderHandle terrainShader() const noexcept { return ShaderHandle{5}; }

    /// The water shader (builtin:/shader/water, ADR 0078): lakes and streams on any mesh, in the Water
    /// shading model.
    [[nodiscard]] ShaderHandle waterShader() const noexcept { return ShaderHandle{6}; }

    /// The patch every terrain node is drawn with (makeTerrainPatchMesh(), ADR 0074); it cannot be released.
    [[nodiscard]] MeshHandle terrainPatch() const noexcept;

    /// The parameter layout and shading model of @p shader (without SPIR-V), or nullptr for an invalid or
    /// released handle.
    [[nodiscard]] const ShaderAsset* shaderLayout(ShaderHandle shader) const noexcept;

    /// The shader @p material draws with (the default material's for an invalid or released handle).
    [[nodiscard]] ShaderHandle materialShader(MaterialHandle material) const noexcept;

    /// Uploads every mesh, used image and material of @p model.
    [[nodiscard]] ModelHandles uploadModel(const ModelData& model);

    /// Creates the materials of @p model with the textures already in @p handles (one per image) and appends
    /// them to `handles.materials`: the last step of uploadModel(), for uploads spread over frames.
    void createModelMaterials(const ModelData& model, ModelHandles& handles);

    /// Bakes a lighting environment from an equirectangular image (any format; use RGBA32F from an HDR
    /// file for real lighting): a background cube map, a GGX-prefiltered specular cube map and diffuse
    /// irradiance as spherical harmonics. Runs on the GPU and returns when the bake is done.
    [[nodiscard]] EnvironmentHandle createEnvironment(const Image& equirect, const EnvironmentDesc& desc = {},
                                                      const char* debugName = "Environment");

    /// Creates a lighting environment from a bake read back before (readEnvironment()) without baking it
    /// again, for example from a bake cache. @p baked must be valid (BakedEnvironment::isValid(), asserted).
    /// A compressed bake is uploaded as BC6H, or decoded on the CPU as for createTexture().
    [[nodiscard]] EnvironmentHandle createEnvironment(const BakedEnvironment& baked,
                                                      const char* debugName = "Environment");

    /// Creates an environment for a sky that changes every frame (SkyAtmosphere): cube maps that
    /// updateAtmosphereEnvironment() redraws in place, so the Handle and the binding sets that use it stay
    /// valid. Face sizes are rounded down to powers of two; the reflections are at most @p cubeSize.
    [[nodiscard]] EnvironmentHandle createAtmosphereEnvironment(u32 cubeSize = 64, u32 specularSize = 64,
                                                                const char* debugName = "Atmosphere");

    /// Records into @p commands the redraw of @p environment (made by createAtmosphereEnvironment()) from
    /// the sky @p atmosphere, and sets its diffuse irradiance to @p irradiance (for example from
    /// atmosphereIrradiance()). Reflections are prefiltered with @p sampleCount samples. Does nothing for
    /// other environments; does not allocate.
    void updateAtmosphereEnvironment(nvrhi::ICommandList* commands, EnvironmentHandle environment,
                                     const AtmosphereDesc& atmosphere, const ShIrradiance& irradiance,
                                     u32 sampleCount = 32);

    /// Starts copying the cube maps of @p environment to the CPU: records the copies after the work already
    /// submitted (its bake) and an event query, and returns a ticket for readEnvironment(). Returns 0 for an
    /// empty, invalid or released handle and for an environment uploaded from a compressed bake (block
    /// formats are not read back). Never waits.
    [[nodiscard]] u64 requestEnvironmentReadback(EnvironmentHandle environment);

    /// Finishes the readback @p ticket. Pending while the GPU copies; Ready fills @p out and consumes the
    /// ticket; Invalid for an unknown ticket or a mapping failure (the ticket is consumed). With @p block it
    /// waits for the copy (tools and tests).
    [[nodiscard]] ReadbackStatus readEnvironment(u64 ticket, BakedEnvironment& out, bool block = false);

    /// Changes material @p material in place: the handle stays the same, the constants and the material
    /// table record are rewritten, and the binding set is made again only when a texture or the wrapping
    /// changed. The default material can be changed too. @p material must be valid (asserted).
    void updateMaterial(MaterialHandle material, const MaterialDesc& desc);

    /// Releases @p mesh. The handle is stale at once (handles to released resources draw nothing and
    /// assert when released or updated again); its ranges in the geometry pools are reused once the GPU
    /// finished the work submitted before this call. An empty handle is ignored.
    void releaseMesh(MeshHandle mesh);

    /// Releases @p texture like releaseMesh(). Materials that use it keep drawing it until they are
    /// updated or released, so update them first. The default textures cannot be released.
    void releaseTexture(TextureHandle texture);

    /// Releases @p material like releaseMesh(). The default material cannot be released (asserted).
    void releaseMaterial(MaterialHandle material);

    /// Releases @p environment like releaseMesh().
    void releaseEnvironment(EnvironmentHandle environment);

    /// Releases every mesh, texture and material of @p model.
    void releaseModel(const ModelHandles& model);

    /// Frees released resources whose GPU work has finished and returns how many. The create functions
    /// call it too; call it once per frame so memory is returned without waiting for the next upload.
    u32 collect();

    /// True if @p handle refers to a resource that was created and not released.
    [[nodiscard]] bool isValid(MeshHandle handle) const noexcept;
    /// @copydoc isValid(MeshHandle) const
    [[nodiscard]] bool isValid(TextureHandle handle) const noexcept;
    /// @copydoc isValid(MeshHandle) const
    [[nodiscard]] bool isValid(MaterialHandle handle) const noexcept;
    /// @copydoc isValid(MeshHandle) const
    [[nodiscard]] bool isValid(EnvironmentHandle handle) const noexcept;
    /// @copydoc isValid(MeshHandle) const
    [[nodiscard]] bool isValid(ShaderHandle handle) const noexcept;

    /// Diffuse irradiance of @p environment (zero for an invalid or released handle).
    [[nodiscard]] const ShIrradiance& irradiance(EnvironmentHandle environment) const noexcept;

    /// Number of submeshes of @p mesh (0 for an invalid or released handle).
    [[nodiscard]] u32 submeshCount(MeshHandle mesh) const noexcept;

    /// Bounds of submesh @p submesh of @p mesh in object space (empty for an invalid or released handle).
    [[nodiscard]] const Aabb& submeshBounds(MeshHandle mesh, u32 submesh) const noexcept;

    /// The default material (white, rough, non-metallic).
    [[nodiscard]] MaterialHandle defaultMaterial() const noexcept { return MaterialHandle{1}; }

    /// Number of meshes, textures, materials, environments and shaders currently stored (released ones are
    /// not counted; the textures include the three default textures, the materials the default material, the
    /// shaders the four built-in shaders).
    [[nodiscard]] u32 meshCount() const noexcept;
    /// @copydoc meshCount
    [[nodiscard]] u32 textureCount() const noexcept;
    /// @copydoc meshCount
    [[nodiscard]] u32 materialCount() const noexcept;
    /// @copydoc meshCount
    [[nodiscard]] u32 environmentCount() const noexcept;
    /// @copydoc meshCount
    [[nodiscard]] u32 shaderCount() const noexcept;

    /// Memory use of the geometry pools, textures and environments, and resources waiting to be freed.
    [[nodiscard]] RenderResourceStatistics statistics() const noexcept;

    /// @cond INTERNAL
    struct GpuMesh;
    struct GpuMaterial;
    struct GpuEnvironment;
    struct GpuShader;
    // The shader in slot @p index, or nullptr for a free slot.
    [[nodiscard]] const GpuShader* shader(u32 index) const noexcept;
    // Number of shader slots, live and free (the size of a table indexed by GpuMaterial::shader).
    [[nodiscard]] u32 shaderSlots() const noexcept;
    [[nodiscard]] const GpuMesh* mesh(MeshHandle handle) const noexcept;
    // The default material for an invalid or released handle.
    [[nodiscard]] const GpuMaterial* material(MaterialHandle handle) const noexcept;
    // The binding set of @p handle's material (the default material's for an invalid or released handle).
    [[nodiscard]] nvrhi::IBindingSet* materialBindingSet(MaterialHandle handle) const noexcept;
    // The standard or the error shader's set with its default parameters, for draws with that shader in place
    // of the material's own; unlike the default material's it always fits the shader's pipelines.
    [[nodiscard]] nvrhi::IBindingSet* defaultBindingSet(ShaderHandle shader) const noexcept;
    // The texture of @p handle, or nullptr for an invalid or released handle.
    [[nodiscard]] nvrhi::ITexture* texture(TextureHandle handle) const noexcept;
    // The binding layout of the materials that use a shader with the layout @p shader.
    [[nodiscard]] nvrhi::IBindingLayout* materialBindingLayout(const ShaderAsset& shader) const noexcept;
    /// The environment of @p handle, or a black environment for an invalid handle.
    [[nodiscard]] const GpuEnvironment& environment(EnvironmentHandle handle) const noexcept;
    [[nodiscard]] nvrhi::ITexture* brdfLut() const noexcept;
    [[nodiscard]] nvrhi::IBuffer* vertexPool() const noexcept;
    [[nodiscard]] nvrhi::IBuffer* indexPool() const noexcept;
    // The SkinVertex streams of skinned meshes (null until one is uploaded).
    [[nodiscard]] nvrhi::IBuffer* skinPool() const noexcept;
    // Vertex colours (RGBA8) parallel to the vertex pool, white for meshes without colours.
    [[nodiscard]] nvrhi::IBuffer* colorPool() const noexcept;
    [[nodiscard]] nvrhi::IBuffer* materialTable() const noexcept;
    [[nodiscard]] nvrhi::ISampler* materialSampler(u32 index) const noexcept;
    [[nodiscard]] bool bindless() const noexcept;
    // True if block-compressed images are uploaded as they are (false: decoded on the CPU).
    [[nodiscard]] bool compressedTextures() const noexcept;
    [[nodiscard]] nvrhi::IBindingLayout* bindlessLayout() const noexcept;
    [[nodiscard]] nvrhi::IDescriptorTable* bindlessTextures() const noexcept;
    // The texture arrays of bindless passes (space 2), indexed by texture slot like bindlessTextures().
    [[nodiscard]] nvrhi::IBindingLayout* bindlessArrayLayout() const noexcept;
    [[nodiscard]] nvrhi::IDescriptorTable* bindlessTextureArrays() const noexcept;
    // Increments whenever a pool or the material table is recreated or an environment slot changes owner
    // (binding sets must be rebuilt).
    [[nodiscard]] u32 generation() const noexcept;
    /// @endcond

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace illusion
