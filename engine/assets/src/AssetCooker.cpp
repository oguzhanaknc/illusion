#include "AssetImport.hpp"

#include <illusion/assets/AssetCooker.hpp>
#include <illusion/assets/AssetDatabase.hpp>
#include <illusion/assets/ImportSettings.hpp>
#include <illusion/assets/MaterialAsset.hpp>
#include <illusion/assets/ShaderCompiler.hpp>
#include <illusion/assets/TerrainData.hpp>
#include <illusion/core/AssetId.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/platform/FileSystem.hpp>

#include <algorithm>
#include <array>
#include <cctype>
#include <format>
#include <fstream>
#include <sstream>

namespace illusion
{
namespace
{

std::string lowerExtension(std::string_view name)
{
    const usize dot = name.rfind('.');
    std::string extension(dot == std::string_view::npos ? std::string_view() : name.substr(dot));
    std::transform(extension.begin(), extension.end(), extension.begin(),
                   [](char c) { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return extension;
}

bool isImage(std::string_view extension)
{
    constexpr std::array<std::string_view, 6> kImages = {".png", ".jpg", ".jpeg", ".tga", ".bmp", ".hdr"};
    return std::find(kImages.begin(), kImages.end(), extension) != kImages.end();
}

// The built-in material shader @p path (`builtin:/shader/<name>`), which engines compile in, compiled from
// its source in the shader library (`illusion/<Name>.shader`) for its parameter layout.
std::optional<ShaderAsset> loadBuiltinShader(const ShaderCompiler& compiler, std::string_view path,
                                             std::string& error)
{
    constexpr std::string_view kPrefix = "builtin:/shader/";
    std::string name(path.starts_with(kPrefix) ? path.substr(kPrefix.size()) : std::string_view());
    if (name.empty() || !std::all_of(name.begin(), name.end(), [](char c) { return c >= 'a' && c <= 'z'; }))
    {
        error = std::format("{}: not a built-in shader", path);
        return std::nullopt;
    }
    name[0] = static_cast<char>(std::toupper(static_cast<unsigned char>(name[0])));
    std::ifstream file(compiler.desc().library / "illusion" / (name + std::string(kShaderAssetExtension)),
                       std::ios::binary);
    if (!file)
    {
        error = std::format("{}: not a built-in shader", path);
        return std::nullopt;
    }
    std::ostringstream source;
    source << file.rdbuf();
    ShaderCompileResult compiled = compiler.compile(path, source.str());
    if (!compiled.succeeded())
    {
        error =
            std::format("{}: {}", path,
                        compiled.diagnostics.empty() ? std::string("it does not compile")
                                                     : formatShaderDiagnostic(compiled.diagnostics.front()));
        return std::nullopt;
    }
    return std::move(compiled.shader);
}

// Checks a terrain tile: it ships as it is (ADR 0074), so a malformed file fails the cook instead of the
// game.
void checkTerrain(VirtualFileSystem& files, const std::string& path, CookResult& result)
{
    std::vector<std::byte> bytes;
    if (const FileError error = files.readFile(path, bytes); error != FileError::None)
    {
        result.errors.push_back(std::format("{}: {}", path, fileErrorName(error)));
        return;
    }
    const Expected<TerrainTileData, TerrainDataError> tile = decodeTerrainData(bytes);
    if (!tile)
    {
        result.errors.push_back(
            std::format("{}: not a terrain tile ({})", path, terrainDataErrorName(tile.error())));
        return;
    }
    ++result.terrains;
}

// Checks a material file and cooks its textures with the settings the renderer loads them with.
void cookMaterial(VirtualFileSystem& files, AssetDatabase& database, const ShaderCompiler* compiler,
                  const std::string& path, CookResult& result)
{
    std::vector<std::byte> bytes;
    if (const FileError error = files.readFile(path, bytes); error != FileError::None)
    {
        result.errors.push_back(std::format("{}: {}", path, fileErrorName(error)));
        return;
    }
    const Expected<MaterialAsset, std::string> material =
        parseMaterialAsset(std::string_view(reinterpret_cast<const char*>(bytes.data()), bytes.size()));
    if (!material)
    {
        result.errors.push_back(std::format("{}: {}", path, material.error()));
        return;
    }
    ++result.materials;
    for (const MaterialTextureUse& use : materialTextureUses(material->textures))
    {
        std::string error;
        if (use.texture && !database.loadImage(use.texture.path(),
                                               {.srgb = use.srgb, .compression = use.compression}, &error))
        {
            result.errors.push_back(std::format("{}: {}", path, error));
        }
    }
    if (material->shader.empty())
    {
        return;
    }
    // The textures of its shader's parameters are imported as the shader's usages say.
    std::string error;
    const std::optional<ShaderAsset> shader =
        isOnBuiltinMount(material->shader.path())
            ? (compiler != nullptr ? loadBuiltinShader(*compiler, material->shader.path(), error)
                                   : std::nullopt)
            : database.loadShader(material->shader.path(), compiler, nullptr, &error);
    if (!shader)
    {
        if (compiler != nullptr) // without one, cookShader() has said that shaders cannot be cooked
        {
            result.errors.push_back(std::format("{}: its shader does not load: {}", path, error));
        }
        return;
    }
    const Expected<MaterialParameters, std::string> parameters =
        resolveMaterialParameters(*material, *shader);
    if (!parameters)
    {
        result.errors.push_back(std::format("{}: {}", path, parameters.error()));
        return;
    }
    for (const MaterialTextureParameter& texture : parameters->textures)
    {
        if (texture.texture &&
            !database.loadImage(texture.texture.path(),
                                {.srgb = texture.use.srgb, .compression = texture.use.compression}, &error))
        {
            result.errors.push_back(std::format("{}: {}", path, error));
        }
    }
}

// What a standalone image is cooked with: uncompressed, unless its sidecar names a compression. An unreadable
// or invalid sidecar is reported by the import itself.
ImageImportSettings standaloneImageImport(const VirtualFileSystem& files, const std::string& path)
{
    std::vector<std::byte> sidecar;
    std::optional<ImportSettings> settings;
    if (detail::readImportSettingsFile(files, path, sidecar, nullptr))
    {
        settings = detail::parseImportSettingsFile(sidecar, path, ImportSettingsKind::Texture, nullptr);
    }
    ImageImportSettings import;
    if (settings)
    {
        import.compression =
            detail::sidecarCompression(settings->texture.compression).value_or(TextureCompression::None);
    }
    return import;
}

// Compiles a material shader into the cache.
void cookShader(AssetDatabase& database, const ShaderCompiler* compiler, const std::string& path,
                CookResult& result)
{
    if (compiler == nullptr)
    {
        result.errors.push_back(
            std::format("{}: cooking material shaders needs the shader compiler (slangc)", path));
        return;
    }
    std::string error;
    if (database.loadShader(path, compiler, &result.shaderDiagnostics, &error))
    {
        ++result.shaders;
    }
    else
    {
        result.errors.push_back(std::move(error));
    }
}

void cookDirectory(VirtualFileSystem& files, AssetDatabase& database, const ShaderCompiler* compiler,
                   const std::string& directory, CookResult& result)
{
    std::vector<DirectoryEntry> entries;
    if (const FileError error = files.list(directory, entries); error != FileError::None)
    {
        result.errors.push_back(std::format("{}: {}", directory, fileErrorName(error)));
        return;
    }
    for (const DirectoryEntry& entry : entries)
    {
        const std::string path =
            directory.ends_with('/') ? directory + entry.name : directory + "/" + entry.name;
        if (entry.isDirectory)
        {
            cookDirectory(files, database, compiler, path, result);
            continue;
        }
        const std::string extension = lowerExtension(entry.name);
        std::string error;
        if (isImportSettingsPath(path))
        {
            // Read with the asset they belong to; one without such an asset is a mistake worth reporting.
            const std::string_view owner = importSettingsOwner(path);
            if (importSettingsKindOf(owner) == ImportSettingsKind::None)
            {
                result.errors.push_back(
                    std::format("{}: {} files have no import settings", path, lowerExtension(owner)));
            }
            else if (!files.exists(owner))
            {
                result.errors.push_back(std::format("{}: the asset {} does not exist", path, owner));
            }
        }
        else if (extension == ".gltf" || extension == ".glb" || extension == ".fbx")
        {
            if (database.loadModel(path, &error))
            {
                ++result.models;
            }
            else
            {
                result.errors.push_back(error);
            }
        }
        else if (extension == ".ttf" || extension == ".otf")
        {
            if (database.loadFont(path, &error))
            {
                ++result.fonts;
            }
            else
            {
                result.errors.push_back(error);
            }
        }
        else if (extension == kShaderAssetExtension)
        {
            cookShader(database, compiler, path, result);
        }
        else if (extension == kMaterialAssetExtension)
        {
            cookMaterial(files, database, compiler, path, result);
        }
        else if (extension == kProbeDataExtension)
        {
            if (database.loadProbes(path, &error))
            {
                ++result.probes;
            }
            else
            {
                result.errors.push_back(error);
            }
        }
        else if (extension == kTerrainDataExtension)
        {
            checkTerrain(files, path, result);
        }
        else if (isImage(extension))
        {
            if (database.loadImage(path, standaloneImageImport(files, path), &error))
            {
                ++result.images;
            }
            else
            {
                result.errors.push_back(error);
            }
        }
    }
}

} // namespace

CookResult cookAssets(VirtualFileSystem& files, std::string_view directory, std::string_view cacheMount,
                      const ShaderCompiler* shaderCompiler, JobSystem* jobs)
{
    ILL_PROFILE_SCOPE();
    CookResult result;
    AssetDatabase database(files, std::string(cacheMount));
    database.setJobSystem(jobs);
    cookDirectory(files, database, shaderCompiler, std::string(directory), result);
    return result;
}

} // namespace illusion
