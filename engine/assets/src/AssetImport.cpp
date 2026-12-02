#include "AssetImport.hpp"

#include <illusion/core/Hash.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/platform/FileSystem.hpp>

#include <algorithm>
#include <cctype>
#include <format>
#include <utility>

namespace illusion::detail
{
namespace
{

std::string_view fontErrorMessage(FontError error) noexcept
{
    switch (error)
    {
    case FontError::InvalidFont:
        return "not a TrueType or OpenType font that can be read";
    case FontError::InvalidSettings:
        return "the import settings are out of range";
    case FontError::NoGlyphs:
        return "the font has none of the requested code points";
    case FontError::AtlasFull:
        return "the glyphs do not fit into the largest atlas; bake fewer code points or a smaller pixelSize";
    }
    return "the font cannot be baked";
}

} // namespace

std::string_view modelImporter(std::string_view virtualPath) noexcept
{
    constexpr std::string_view kFbx = ".fbx";
    const bool fbx =
        virtualPath.size() >= kFbx.size() &&
        std::equal(kFbx.begin(), kFbx.end(), virtualPath.end() - kFbx.size(), [](char a, char b) {
            return a == static_cast<char>(std::tolower(static_cast<unsigned char>(b)));
        });
    return fbx ? kFbxImporter : kModelImporter;
}

std::string imageImportKey(const ImageImportSettings& settings)
{
    std::string key = std::format("{}|srgb={}|mips={}", kImageImporter, settings.srgb ? 1 : 0,
                                  settings.generateMips ? 1 : 0);
    if (settings.compression != TextureCompression::None)
    {
        key += std::format("|compression={}", textureCompressionName(settings.compression));
    }
    return key;
}

std::string assetCachePath(std::string_view cacheMount, std::string_view virtualPath,
                           std::string_view importKey)
{
    const std::string normalized =
        VirtualFileSystem::normalizePath(virtualPath).value_or(std::string(virtualPath));
    const u64 key = fnv1a64(std::format("{}|{}", importKey, normalized));
    return std::format("{}:/imported/{:016x}.illasset", cacheMount, key);
}

std::optional<AssetFile> parseCache(std::span<const std::byte> bytes, AssetType type, u32 version)
{
    std::optional<AssetFile> file = readAssetFile(bytes);
    if (!file || file->type != type || file->version != version || file->dependencies.empty())
    {
        return std::nullopt;
    }
    return file;
}

bool dependenciesUnchanged(const AssetFile& file, std::span<const std::vector<std::byte>> contents)
{
    if (contents.size() != file.dependencies.size())
    {
        return false;
    }
    for (usize i = 0; i < contents.size(); ++i)
    {
        if (xxhash64(contents[i]) != file.dependencies[i].contentHash)
        {
            return false;
        }
    }
    return true;
}

bool readDependency(const VirtualFileSystem& files, const std::string& path, std::vector<std::byte>& out)
{
    const FileError result = files.readFile(path, out);
    if (result == FileError::NotFound && isImportSettingsPath(path))
    {
        out.clear();
        return true;
    }
    return result == FileError::None;
}

bool readImportSettingsFile(const VirtualFileSystem& files, std::string_view assetPath,
                            std::vector<std::byte>& out, std::string* error)
{
    const std::string path = importSettingsPath(assetPath);
    if (const FileError result = files.readFile(path, out); result != FileError::None)
    {
        out.clear();
        if (result != FileError::NotFound)
        {
            if (error != nullptr)
            {
                *error = std::format("{}: {}", path, fileErrorName(result));
            }
            return false;
        }
    }
    return true;
}

std::optional<ImportSettings> parseImportSettingsFile(std::span<const std::byte> sidecar,
                                                      std::string_view assetPath, ImportSettingsKind kind,
                                                      std::string* error)
{
    if (sidecar.empty())
    {
        return ImportSettings{};
    }
    Expected<ImportSettings, ImportSettingsError> settings = parseImportSettings(
        std::string_view(reinterpret_cast<const char*>(sidecar.data()), sidecar.size()), kind);
    if (!settings)
    {
        if (error != nullptr)
        {
            *error = std::format("{}{}{}: {}", assetPath, kImportSettingsSuffix, settings.error().pointer,
                                 settings.error().message);
        }
        return std::nullopt;
    }
    return *settings;
}

std::optional<Image> importImage(std::span<const std::byte> source, std::span<const std::byte> sidecar,
                                 const std::string& path, const ImageImportSettings& settings,
                                 AssetFile& cooked, std::string* error, JobSystem* jobs)
{
    ILL_PROFILE_SCOPE();
    const std::optional<ImportSettings> sidecarSettings =
        parseImportSettingsFile(sidecar, path, ImportSettingsKind::Texture, error);
    if (!sidecarSettings)
    {
        return std::nullopt;
    }
    const ImageImportSettings effective = effectiveImageImport(settings, sidecarSettings->texture);
    std::string decodeError;
    std::optional<Image> image = decodeImage(source, effective.srgb, &decodeError);
    if (!image)
    {
        if (error != nullptr)
        {
            *error = std::format("{}: {}", path, decodeError);
        }
        return std::nullopt;
    }
    if (effective.generateMips)
    {
        generateMips(*image);
    }
    limitImageSize(*image, sidecarSettings->texture.maxSize);
    if (effective.compression != TextureCompression::None)
    {
        std::optional<Image> compressed =
            compressImage(*image, effective.compression, sidecarSettings->texture.quality, jobs);
        if (!compressed)
        {
            if (error != nullptr)
            {
                *error = std::format("{}: the image cannot be compressed", path);
            }
            return std::nullopt;
        }
        image = std::move(compressed);
    }
    cooked.type = AssetType::Image;
    cooked.version = kImageFormatVersion;
    cooked.dependencies = {AssetDependency{path, xxhash64(source)},
                           AssetDependency{importSettingsPath(path), xxhash64(sidecar)}};
    cooked.payload = serializeImage(*image);
    return image;
}

std::optional<Font> importFont(std::span<const std::byte> source, std::span<const std::byte> sidecar,
                               const std::string& path, AssetFile& cooked, std::string* error)
{
    ILL_PROFILE_SCOPE();
    const std::optional<ImportSettings> settings =
        parseImportSettingsFile(sidecar, path, ImportSettingsKind::Font, error);
    if (!settings)
    {
        return std::nullopt;
    }
    Expected<Font, FontError> font = Font::bake(source, fontBakeSettings(settings->font));
    if (!font)
    {
        if (error != nullptr)
        {
            *error = std::format("{}: {}", path, fontErrorMessage(font.error()));
        }
        return std::nullopt;
    }
    cooked.type = AssetType::Font;
    cooked.version = kFontFormatVersion;
    cooked.dependencies = {AssetDependency{path, xxhash64(source)},
                           AssetDependency{importSettingsPath(path), xxhash64(sidecar)}};
    cooked.payload = serializeFont(*font);
    return std::move(*font);
}

std::vector<TextureCompression> modelImageCompressions(const ModelData& model)
{
    enum Use : u8
    {
        kNormal = 1,
        kOcclusion = 2,
        kOther = 4,
    };
    std::vector<u8> uses(model.images.size(), 0);
    const auto use = [&](const TextureRef& texture, u8 bit) {
        if (texture.isSet() && static_cast<usize>(texture.image) < uses.size())
        {
            uses[static_cast<usize>(texture.image)] |= bit;
        }
    };
    for (const MaterialData& material : model.materials)
    {
        use(material.baseColorTexture, kOther);
        use(material.metallicRoughnessTexture, kOther);
        use(material.emissiveTexture, kOther);
        use(material.normalTexture, kNormal);
        use(material.occlusionTexture, kOcclusion);
    }
    std::vector<TextureCompression> compressions(uses.size(), TextureCompression::None);
    for (usize i = 0; i < uses.size(); ++i)
    {
        switch (uses[i])
        {
        case 0:
            break;
        case kNormal:
            compressions[i] = TextureCompression::BC5;
            break;
        case kOcclusion:
            compressions[i] = TextureCompression::BC4;
            break;
        default:
            compressions[i] = TextureCompression::BC7;
            break;
        }
    }
    return compressions;
}

std::optional<ModelData> importModel(const VirtualFileSystem& files, std::string_view path, AssetFile& cooked,
                                     std::string* error, JobSystem* jobs)
{
    ILL_PROFILE_SCOPE();
    const std::string normalized = VirtualFileSystem::normalizePath(path).value_or(std::string(path));
    std::vector<std::byte> sidecar;
    if (!readImportSettingsFile(files, normalized, sidecar, error))
    {
        return std::nullopt;
    }
    const std::optional<ImportSettings> settings =
        parseImportSettingsFile(sidecar, normalized, ImportSettingsKind::Model, error);
    if (!settings)
    {
        return std::nullopt;
    }
    std::vector<std::string> sources;
    std::optional<ModelData> model = loadModelFile(files, path, error, &sources);
    if (!model)
    {
        return std::nullopt;
    }
    for (usize s = 0; s < settings->model.skins.size(); ++s)
    {
        const std::string at = std::format("{}{}/model/skins/{}", normalized, kImportSettingsSuffix, s);
        if (s >= model->skins.size())
        {
            if (error != nullptr)
            {
                *error = std::format("{}: the model has {} skins", at, model->skins.size());
            }
            return std::nullopt;
        }
        Skeleton& skin = model->skins[s];
        if (Expected<void, std::string> applied = applyRigOverrides(skin.rig, skin, settings->model.skins[s]);
            !applied)
        {
            if (error != nullptr)
            {
                *error = std::format("{}/{}", at, applied.error());
            }
            return std::nullopt;
        }
    }
    scaleModel(*model, settings->model.scale);
    const MeshLodSettings lods{.levels = settings->model.lodCount, .reduction = settings->model.lodReduction};
    for (MeshData& mesh : model->meshes)
    {
        generateLods(mesh, lods);
    }
    if (settings->model.compressTextures)
    {
        const std::vector<TextureCompression> compressions = modelImageCompressions(*model);
        for (usize i = 0; i < model->images.size(); ++i)
        {
            if (compressions[i] == TextureCompression::None || !model->images[i].isValid())
            {
                continue;
            }
            std::optional<Image> compressed =
                compressImage(model->images[i], compressions[i], settings->model.textureQuality, jobs);
            if (!compressed)
            {
                if (error != nullptr)
                {
                    *error = std::format("{}: image {} cannot be compressed", normalized, i);
                }
                return std::nullopt;
            }
            model->images[i] = std::move(*compressed);
        }
    }
    cooked.type = AssetType::Model;
    cooked.version = kModelFormatVersion;
    cooked.dependencies.clear();
    cooked.payload.clear();
    std::vector<std::byte> bytes;
    for (const std::string& source : sources)
    {
        if (files.readFile(source, bytes) != FileError::None)
        {
            cooked.dependencies.clear();
            return model; // loaded, but not cacheable
        }
        cooked.dependencies.push_back(AssetDependency{source, xxhash64(bytes)});
    }
    if (!cooked.dependencies.empty())
    {
        cooked.dependencies.push_back(AssetDependency{importSettingsPath(normalized), xxhash64(sidecar)});
    }
    cooked.payload = serializeModel(*model);
    return model;
}

} // namespace illusion::detail
