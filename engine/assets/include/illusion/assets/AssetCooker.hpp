#pragma once

/// @file
/// Cooking: importing every asset of a directory ahead of time, so a game can ship the import cache
/// (packed into an archive, see Archive.hpp) instead of the source files.

#include <illusion/assets/ShaderCompiler.hpp>
#include <illusion/core/Base.hpp>

#include <string>
#include <string_view>
#include <vector>

namespace illusion
{

class JobSystem;
class VirtualFileSystem;

/// Outcome of cookAssets().
struct CookResult
{
    u32 images = 0;                                  ///< Images cooked (default import settings).
    u32 models = 0;                                  ///< Models cooked (glTF, FBX; with their images).
    u32 materials = 0;                               ///< Material files checked (their textures are cooked).
    u32 fonts = 0;                                   ///< Fonts cooked (.ttf, .otf).
    u32 shaders = 0;                                 ///< Material shaders compiled (.shader).
    u32 probes = 0;                                  ///< Baked probe files compressed to BC6H (.probes).
    u32 terrains = 0;                                ///< Terrain tiles checked (.terrain; shipped as they are).
    std::vector<std::string> errors;                 ///< One message per file that failed.
    std::vector<ShaderDiagnostic> shaderDiagnostics; ///< What the shader compiler reported, in file order.
};

/// Imports every image (.png, .jpg, .jpeg, .tga, .bmp, .hdr), model (.gltf, .glb, .fbx) and font (.ttf,
/// .otf) under the virtual directory @p directory (for example "game:/") into the import cache on
/// @p cacheMount.
/// Standalone images are cooked with the default ImageImportSettings (uncompressed, unless their sidecar
/// names a compression); other settings are imported on first use. Material files (.material) are parsed,
/// and their textures cooked with the settings and compression the renderer uses (see
/// materialTextureUses()); the material files themselves are read directly, so ship them with the game's
/// files. Models are cooked with their images compressed by use (ModelImportSettings). Every import honours
/// the asset's import settings sidecar (ImportSettings.hpp); an invalid sidecar fails its asset, and a
/// sidecar whose asset does not exist or has no import settings is reported as an error. Material shaders
/// (.shader) are compiled with @p shaderCompiler; without one each is an error. Baked probe files (.probes)
/// are cooked with their cube maps compressed to BC6H (AssetDatabase::loadProbes()), which the renderer
/// prefers on devices with BC formats; ship the files too. Terrain tiles (.terrain) are only checked: they
/// ship as they are. Files are visited in sorted
/// order, so the result is deterministic. Image compression runs on @p jobs when given (the same bytes).
[[nodiscard]] CookResult cookAssets(VirtualFileSystem& files, std::string_view directory,
                                    std::string_view cacheMount,
                                    const ShaderCompiler* shaderCompiler = nullptr,
                                    JobSystem* jobs = nullptr);

} // namespace illusion
