#pragma once

/// @file
/// Import settings sidecars: `<asset>.import.json` files next to a texture, model or font that change how it
/// is imported. A sidecar exists only while a setting differs from its default, and holds only those
/// settings:
///
/// ```json
/// {
///   "format": "illusion.import",
///   "version": 3,
///   "texture": {"colorSpace": "linear", "maxSize": 1024, "compression": "bc5", "quality": "high"}
/// }
/// ```
///
/// AssetDatabase, AssetStreamer and so cookAssets() read the sidecar of every image, model and font they
/// import, and record it as a source of the cooked file: editing, adding or removing a sidecar invalidates
/// the import cache. Cache entries stay keyed by the settings the caller asked for, so a game that ships only
/// the cooked cache finds them without the sidecars.

#include <illusion/assets/Font.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/assets/Rig.hpp>
#include <illusion/assets/TextureCompression.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Expected.hpp>

#include <iterator>
#include <string>
#include <string_view>
#include <vector>

namespace illusion
{

class JsonValue;
struct ImageImportSettings;

/// Suffix of import settings sidecars: the sidecar of "assets:/a.png" is "assets:/a.png.import.json".
inline constexpr std::string_view kImportSettingsSuffix = ".import.json";

/// Version of the sidecar format written by writeImportSettings().
inline constexpr u32 kImportSettingsVersion = 4;

/// Which settings an asset has, decided by its extension.
enum class ImportSettingsKind : u8
{
    None,    ///< Not imported (scenes, materials, audio, ...): no sidecar.
    Texture, ///< Images (.png, .jpg, .jpeg, .tga, .bmp, .hdr).
    Model,   ///< Models (.gltf, .glb, .fbx).
    Font,    ///< TrueType and OpenType fonts (.ttf, .otf).
};

/// How the colour data of an 8-bit image is decoded.
enum class ImportColorSpace : u8
{
    Auto,   ///< As the user of the image asks (sRGB for base colour and emissive, linear for the rest).
    Srgb,   ///< Always sRGB.
    Linear, ///< Always linear.
};

/// Block compression of a texture in its sidecar.
enum class ImportCompression : u8
{
    Auto, ///< As the user of the image asks (see materialTextureUses()).
    None, ///< Never compressed.
    BC7,  ///< Always TextureCompression::BC7.
    BC5,  ///< Always TextureCompression::BC5.
    BC4,  ///< Always TextureCompression::BC4.
    BC6H, ///< Always TextureCompression::BC6H.
};

/// Settings of a texture sidecar ("texture" member).
struct TextureImportSettings
{
    ImportColorSpace colorSpace = ImportColorSpace::Auto; ///< Overrides the colour space users ask for.
    bool generateMips = true; ///< false imports only the top level, even when a user asks for mips.
    u32 maxSize = 0;          ///< Halve the image until no side exceeds this (0: no limit; else 1 to 16384).
    /// Overrides the compression users ask for; a user that asks for None (a CPU reader) still gets pixels.
    ImportCompression compression = ImportCompression::Auto;
    TextureQuality quality = TextureQuality::Normal; ///< Encoder effort when the image is compressed.

    /// Compares every setting.
    friend bool operator==(const TextureImportSettings&, const TextureImportSettings&) = default;
};

/// Settings of a model sidecar ("model" member).
struct ModelImportSettings
{
    f32 scale = 1.0f; ///< Uniform scale of positions and node translations (greater than 0, at most 1000).
    /// Coarser levels of detail generated per submesh (0 to kMaxSubmeshLods; 0 turns them off). See
    /// generateLods().
    u32 lodCount = 3;
    /// Fraction of the previous level's triangles each level aims for (0.1 to 0.9).
    f32 lodReduction = 0.5f;
    MeshLodMode lodMode = MeshLodMode::General; ///< What the meshes are for generateLods() (version 4).
    bool compressTextures = true; ///< Compress the model's images by their use in its materials.
    TextureQuality textureQuality = TextureQuality::Normal; ///< Encoder effort for the model's images.
    /// Rig map settings per skin (`#skin/N` is entry N); empty keeps every generated map (version 3).
    std::vector<SkinImportSettings> skins;

    /// Compares every setting.
    friend bool operator==(const ModelImportSettings&, const ModelImportSettings&) = default;
};

/// Settings of a font sidecar ("font" member): how Font::bake() makes its atlas (see FontBakeSettings).
struct FontImportSettings
{
    u32 pixelSize = FontBakeSettings{}.pixelSize; ///< Pixels per em in the atlas, 16 to 128.
    u32 spread = FontBakeSettings{}.spread;       ///< Distance field spread in atlas pixels, 2 to 16.
    /// Code points to bake, 1 to kMaxFontImportRanges ranges, written as `[first, last]` pairs.
    std::vector<CodePointRange> ranges{std::begin(kDefaultFontRanges), std::end(kDefaultFontRanges)};

    /// Compares every setting.
    friend bool operator==(const FontImportSettings&, const FontImportSettings&) = default;
};

/// Most code point ranges a font sidecar may list.
inline constexpr u32 kMaxFontImportRanges = 64;

/// The bake settings of @p settings; its ranges stay borrowed from @p settings.
[[nodiscard]] FontBakeSettings fontBakeSettings(const FontImportSettings& settings) noexcept;

/// The settings of one sidecar; only the member that matches the asset's kind is used.
struct ImportSettings
{
    TextureImportSettings texture{}; ///< Used for ImportSettingsKind::Texture.
    ModelImportSettings model{};     ///< Used for ImportSettingsKind::Model.
    FontImportSettings font{};       ///< Used for ImportSettingsKind::Font.

    /// True if every setting has its default (the asset needs no sidecar).
    [[nodiscard]] bool isDefault() const noexcept { return *this == ImportSettings{}; }

    /// Compares every setting.
    friend bool operator==(const ImportSettings&, const ImportSettings&) = default;
};

/// Why a sidecar or a settings patch was rejected.
struct ImportSettingsError
{
    std::string pointer; ///< JSON pointer of the offending value ("" for the whole document).
    std::string message; ///< What is wrong with it.
};

/// The settings kind of the asset at @p path (by extension, in any case).
[[nodiscard]] ImportSettingsKind importSettingsKindOf(std::string_view path) noexcept;

/// True if @p path names an import settings sidecar (ends with kImportSettingsSuffix).
[[nodiscard]] bool isImportSettingsPath(std::string_view path) noexcept;

/// The sidecar path of the asset at @p assetPath.
[[nodiscard]] std::string importSettingsPath(std::string_view assetPath);

/// The asset a sidecar at @p sidecarPath belongs to (the path without the suffix); @p sidecarPath must be a
/// sidecar path.
[[nodiscard]] std::string_view importSettingsOwner(std::string_view sidecarPath) noexcept;

/// Merges the JSON merge patch @p patch (RFC 7386) into @p settings: an object whose members name the
/// settings of @p kind ("texture", "model" or "font"), with null resetting a member or a whole section to its
/// defaults. A null @p patch resets everything. Unknown members, members of another kind, wrong types and
/// out-of-range values are rejected and leave @p settings unchanged.
[[nodiscard]] Expected<void, ImportSettingsError>
mergeImportSettings(ImportSettings& settings, const JsonValue& patch, ImportSettingsKind kind);

/// Parses the text of a sidecar of an asset of @p kind ("format": "illusion.import", versions 1 to
/// kImportSettingsVersion); validates like mergeImportSettings().
[[nodiscard]] Expected<ImportSettings, ImportSettingsError> parseImportSettings(std::string_view text,
                                                                                ImportSettingsKind kind);

/// The sidecar text of @p settings for an asset of @p kind, with only the settings that differ from their
/// defaults; empty if every setting is a default (the sidecar should not exist).
[[nodiscard]] std::string writeImportSettings(const ImportSettings& settings, ImportSettingsKind kind);

/// Every setting of @p kind as compact JSON, defaults included, e.g.
/// `{"texture":{"colorSpace":"auto","generateMips":true,"maxSize":0,"compression":"auto","quality":"normal"}}`
/// or
/// `{"model":{"scale":1.0,"lodCount":3,"lodReduction":0.5,"lodMode":"general","compressTextures":true,
/// "textureQuality":"normal","skins":[]}}`;
/// "{}" for ImportSettingsKind::None.
[[nodiscard]] std::string importSettingsValue(const ImportSettings& settings, ImportSettingsKind kind);

/// What an image is imported with: @p requested (what its user asks for) changed by @p settings. The
/// compression of @p settings applies only when @p requested asks for one.
[[nodiscard]] ImageImportSettings effectiveImageImport(const ImageImportSettings& requested,
                                                       const TextureImportSettings& settings) noexcept;

} // namespace illusion
