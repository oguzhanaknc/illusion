#include "../PathText.hpp"
#include "../ReflectedObject.hpp"
#include "CommandSupport.hpp"

#include <illusion/assets/AssetCooker.hpp>
#include <illusion/assets/ImportSettings.hpp>
#include <illusion/assets/MaterialAsset.hpp>
#include <illusion/ecs/Prefab.hpp>
#include <illusion/editor/core/AssetCatalog.hpp>
#include <illusion/editor/core/ThumbnailCache.hpp>
#include <illusion/editor/core/ThumbnailHost.hpp>
#include <illusion/platform/Archive.hpp>

#include <algorithm>
#include <fstream>
#include <iterator>
#include <random>
#include <tuple>

namespace illusion::editor::detail
{
namespace
{

// Checks that @p path is under `assets:/` (and, with @p allowRoot false, is not the mount itself).
Expected<void, CommandError> checkAssetPath(CommandContext& context, std::string_view path,
                                            std::string_view pointer, bool allowRoot)
{
    if (Expected<void, CommandError> open = requireProject(context); !open)
    {
        return open;
    }
    std::filesystem::path real;
    if (!path.starts_with(kAssetsRoot) || context.editor().files().resolve(path, real) != FileError::None)
    {
        return unexpected(CommandError::invalid(
            std::string(pointer), "must be a path in the assets: mount, e.g. \"assets:/models/ship.glb\""));
    }
    if (!allowRoot && path == kAssetsRoot)
    {
        return unexpected(
            CommandError::invalid(std::string(pointer), "must not be the assets: mount itself"));
    }
    return {};
}

Expected<FileStat, CommandError> existing(CommandContext& context, std::string_view path)
{
    FileStat stat;
    const FileError error = context.editor().files().stat(path, stat);
    if (error == FileError::NotFound)
    {
        return unexpected(
            CommandError::make(ErrorKind::NotFound, "'" + std::string(path) + "' does not exist"));
    }
    if (error != FileError::None)
    {
        return unexpected(CommandError::make(ErrorKind::IoError, "cannot read '" + std::string(path) + "' (" +
                                                                     std::string(fileErrorName(error)) +
                                                                     ")"));
    }
    return stat;
}

// Sidecars are edited through asset.set_import_settings and travel with their asset, never on their own.
Expected<void, CommandError> notImportSettings(std::string_view path, std::string_view pointer)
{
    if (isImportSettingsPath(path))
    {
        return unexpected(
            CommandError::invalid(std::string(pointer), "must not be an import settings file (" +
                                                            std::string(kImportSettingsSuffix) +
                                                            "); use asset.set_import_settings on its asset"));
    }
    return {};
}

// The text of the sidecar of @p asset, or std::nullopt if it has none.
Expected<std::optional<std::string>, CommandError> readSidecar(CommandContext& context,
                                                               std::string_view asset)
{
    const std::string path = importSettingsPath(asset);
    std::string text;
    const FileError error = context.editor().files().readText(path, text);
    if (error == FileError::NotFound)
    {
        return std::optional<std::string>();
    }
    if (error != FileError::None)
    {
        return unexpected(CommandError::make(
            ErrorKind::IoError, "cannot read '" + path + "' (" + std::string(fileErrorName(error)) + ")"));
    }
    return std::optional<std::string>(std::move(text));
}

void sortReferences(std::vector<AssetReference>& references)
{
    std::sort(references.begin(), references.end(), [](const AssetReference& a, const AssetReference& b) {
        return std::tie(a.source, a.entity, a.owner, a.field, a.asset) <
               std::tie(b.source, b.entity, b.owner, b.field, b.asset);
    });
}

// Warns about the files the reference index could not read: references in them are not known.
void warnProblems(CommandContext& context, const ReferenceIndex& index)
{
    for (const std::string& problem : index.problems())
    {
        context.warn("references in " + problem + " are not known");
    }
}

// The manifest's startup scene as a reference, if it refers to @p path.
std::optional<AssetReference> startupReference(CommandContext& context, std::string_view path)
{
    const Project* project = context.editor().project();
    const std::string& startup = project != nullptr ? project->manifest().startupScene : std::string();
    if (startup.empty() || !refersTo(startup, path))
    {
        return std::nullopt;
    }
    return AssetReference{startup, std::string(kProjectFileName), {}, {}, "/startupScene"};
}

// References to @p path in the project files (except the open scene's), in the open scene and in the
// manifest.
std::vector<AssetReference> referencesTo(CommandContext& context, std::string_view path)
{
    EditorContext& editor = context.editor();
    const std::string& open = editor.document().path();
    std::vector<AssetReference> references;
    if (std::optional<AssetReference> startup = startupReference(context, path))
    {
        references.push_back(std::move(*startup));
    }
    const ReferenceIndex& index = editor.references();
    warnProblems(context, index);
    index.referencesTo(path, open, references);
    std::vector<AssetReference> live;
    worldReferences(editor.world(), editor.entities(), editor.sceneSettings(), open, live);
    for (AssetReference& reference : live)
    {
        if (refersTo(reference.asset, path))
        {
            references.push_back(std::move(reference));
        }
    }
    sortReferences(references);
    return references;
}

// The open scene's path must not be @p path or inside it: its file is what the edited World is saved to.
Expected<void, CommandError> notOpenScene(CommandContext& context, std::string_view path,
                                          std::string_view what)
{
    const std::string& open = context.editor().document().path();
    if (!open.empty() && refersTo(open, path))
    {
        return unexpected(CommandError::make(
            ErrorKind::PreconditionFailed,
            "the open scene " + open + " cannot be " + std::string(what) +
                "; save it under another name (scene.save_as) or open another scene first"));
    }
    return {};
}

// Moves the references to @p from in the open scene to @p to. Returns how many changed.
Expected<u32, CommandError> moveWorldReferences(CommandContext& context, std::string_view from,
                                                std::string_view to)
{
    World& world = context.world();
    const ComponentRegistry& registry = world.registry();
    std::vector<Entity> entities;
    world.entities(entities);
    u32 moved = 0;
    for (const Entity entity : entities)
    {
        // Assigning values is not a structural change, so the Component list stays valid.
        for (const ComponentId type : world.componentsOf(entity))
        {
            const TypeReflection* reflection = registry.reflection(type);
            // A PrefabInstance names the prefab its record is saved with.
            if (reflection == nullptr ||
                (reflection->meta.transient && type != componentId<PrefabInstance>()) ||
                reflection->size == 0 || !hasAssetFields(*reflection))
            {
                continue;
            }
            bool refers = false;
            forEachAssetRef(*reflection, world.componentData(entity, type),
                            [&](AssetRef& reference, std::string_view) {
                                refers = refers || (!reference.empty() && refersTo(reference.path(), from));
                            });
            if (!refers)
            {
                continue;
            }
            ReflectedObject value(reflection);
            reflection->ops->assign(value.data(), world.componentData(entity, type));
            u32 changed = 0;
            forEachAssetRef(*reflection, value.data(), [&](AssetRef& reference, std::string_view) {
                if (!reference.empty() && refersTo(reference.path(), from))
                {
                    reference = AssetRef(movedReference(reference.path(), from, to));
                    ++changed;
                }
            });
            if (changed == 0)
            {
                continue;
            }
            Expected<bool, CommandError> assigned =
                context.edit().assignComponent(entity, type, value.data());
            if (!assigned)
            {
                return unexpected(std::move(assigned).error());
            }
            moved += changed;
        }
    }
    std::vector<PreservedValue> settings(context.editor().sceneSettings().begin(),
                                         context.editor().sceneSettings().end());
    for (PreservedValue& setting : settings)
    {
        const u32 changed = rewriteSettingReferences(setting, from, to);
        if (changed == 0)
        {
            continue;
        }
        Expected<bool, CommandError> set =
            context.edit().setSetting(setting.type, setting.value.text, setting.version);
        if (!set)
        {
            return unexpected(std::move(set).error());
        }
        moved += changed;
    }
    return moved;
}

Expected<AssetListResult, CommandError> assetList(CommandContext& context, const AssetListParams& params)
{
    const std::string path = params.path.value_or(std::string(kAssetsRoot));
    if (Expected<void, CommandError> valid = checkAssetPath(context, path, "/path", true); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (params.kind && std::find(kAssetKinds.begin(), kAssetKinds.end(), *params.kind) == kAssetKinds.end())
    {
        CommandError error = CommandError::invalid(
            "/kind",
            "must be Folder, Scene, Prefab, Material, Model, Texture, Environment, AudioClip, Font or Other");
        error.suggestions = closestMatches(
            *params.kind, std::vector<std::string_view>(kAssetKinds.begin(), kAssetKinds.end()));
        return unexpected(std::move(error));
    }
    if (Expected<FileStat, CommandError> stat = existing(context, path); !stat)
    {
        return unexpected(std::move(stat).error());
    }
    std::vector<DirectoryEntry> entries;
    VirtualFileSystem& files = context.editor().files();
    const FileError error =
        params.recursive.value_or(false) ? files.listRecursive(path, entries) : files.list(path, entries);
    if (error != FileError::None)
    {
        return unexpected(CommandError::make(
            ErrorKind::IoError, "cannot list '" + path + "' (" + std::string(fileErrorName(error)) + ")"));
    }
    AssetListResult result;
    for (const DirectoryEntry& entry : entries)
    {
        std::string entryPath = joinPath(path, entry.name);
        if (!entry.isDirectory && isImportSettingsPath(entryPath))
        {
            continue; // Part of its asset (see asset.info), not an asset of its own.
        }
        const std::string_view kind = assetKindOf(entryPath, entry.isDirectory);
        if (!params.kind || *params.kind == kind)
        {
            result.assets.push_back(AssetEntry{std::move(entryPath), std::string(kind), entry.size});
        }
    }
    std::sort(result.assets.begin(), result.assets.end(),
              [](const AssetEntry& a, const AssetEntry& b) { return a.path < b.path; });
    return result;
}

Expected<std::vector<std::string>, CommandError> dependenciesOf(CommandContext& context,
                                                                std::string_view path)
{
    EditorContext& editor = context.editor();
    std::vector<AssetReference> references;
    if (path == editor.document().path())
    {
        worldReferences(editor.world(), editor.entities(), editor.sceneSettings(), path, references);
    }
    else
    {
        const std::string extension = lowerExtension(path);
        const bool sceneLayout = extension == kSceneExtension || extension == kPrefabExtension;
        if (sceneLayout || extension == kMaterialAssetExtension)
        {
            std::string text;
            if (const FileError error = editor.files().readText(path, text); error != FileError::None)
            {
                return unexpected(
                    CommandError::make(ErrorKind::IoError, "cannot read '" + std::string(path) + "' (" +
                                                               std::string(fileErrorName(error)) + ")"));
            }
            Expected<void, std::string> scanned =
                sceneLayout ? sceneReferences(text, path, references, editor.prefabSource())
                            : materialReferences(text, path, references);
            if (!scanned)
            {
                return unexpected(CommandError::invalid("/path", "cannot be read: " + scanned.error()));
            }
        }
    }
    std::vector<std::string> dependencies;
    for (AssetReference& reference : references)
    {
        dependencies.push_back(std::move(reference.asset));
    }
    std::sort(dependencies.begin(), dependencies.end());
    dependencies.erase(std::unique(dependencies.begin(), dependencies.end()), dependencies.end());
    return dependencies;
}

Expected<AssetInfoResult, CommandError> assetInfo(CommandContext& context, const FilePathParams& params)
{
    if (Expected<void, CommandError> valid = checkAssetPath(context, params.path, "/path", true); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (Expected<void, CommandError> valid = notImportSettings(params.path, "/path"); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    Expected<FileStat, CommandError> stat = existing(context, params.path);
    if (!stat)
    {
        return unexpected(std::move(stat).error());
    }
    AssetInfoResult result;
    result.path = params.path;
    result.kind = std::string(assetKindOf(params.path, stat->isDirectory));
    result.size = stat->size;
    result.references = static_cast<u32>(referencesTo(context, params.path).size());
    if (!stat->isDirectory)
    {
        Expected<std::vector<std::string>, CommandError> dependencies = dependenciesOf(context, params.path);
        if (!dependencies)
        {
            return unexpected(std::move(dependencies).error());
        }
        result.dependencies = static_cast<u32>(dependencies->size());
        const ImportSettingsKind kind = importSettingsKindOf(params.path);
        if (kind != ImportSettingsKind::None)
        {
            Expected<std::optional<std::string>, CommandError> sidecar = readSidecar(context, params.path);
            if (!sidecar)
            {
                return unexpected(std::move(sidecar).error());
            }
            Expected<ImportSettings, ImportSettingsError> settings =
                *sidecar ? parseImportSettings(**sidecar, kind)
                         : Expected<ImportSettings, ImportSettingsError>();
            if (settings)
            {
                result.importSettings = JsonText{importSettingsValue(*settings, kind)};
            }
            else
            {
                context.warn(importSettingsPath(params.path) + settings.error().pointer +
                             " is invalid: " + settings.error().message);
            }
        }
    }
    return result;
}

Expected<FilePathResult, CommandError> assetCreateFolder(CommandContext& context,
                                                         const FilePathParams& params)
{
    if (Expected<void, CommandError> valid = checkAssetPath(context, params.path, "/path", false); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (Expected<void, CommandError> created = context.edit().createDirectory(params.path); !created)
    {
        return unexpected(std::move(created).error());
    }
    return FilePathResult{params.path};
}

Expected<AssetMoveResult, CommandError> assetMove(CommandContext& context, const AssetMoveParams& params)
{
    if (Expected<void, CommandError> valid = checkAssetPath(context, params.from, "/from", false); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (Expected<void, CommandError> valid = checkAssetPath(context, params.to, "/to", false); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (Expected<FileStat, CommandError> stat = existing(context, params.from); !stat)
    {
        return unexpected(std::move(stat).error());
    }
    if (refersTo(params.to, params.from))
    {
        return unexpected(CommandError::invalid("/to", "must not be inside the moved folder"));
    }
    if (context.editor().files().exists(params.to))
    {
        return unexpected(CommandError::make(ErrorKind::AlreadyExists, "'" + params.to + "' exists already"));
    }
    for (const auto& [path, pointer] :
         {std::pair{std::string_view(params.from), "/from"}, std::pair{std::string_view(params.to), "/to"}})
    {
        if (Expected<void, CommandError> valid = notImportSettings(path, pointer); !valid)
        {
            return unexpected(std::move(valid).error());
        }
    }
    // A file's sidecar moves with it (a folder's sidecars are inside it).
    const std::string fromSidecar = importSettingsPath(params.from);
    const std::string toSidecar = importSettingsPath(params.to);
    const bool moveSidecar = context.editor().files().exists(fromSidecar);
    if (moveSidecar)
    {
        if (importSettingsKindOf(params.to) != importSettingsKindOf(params.from))
        {
            return unexpected(CommandError::make(
                ErrorKind::PreconditionFailed,
                "'" + params.from + "' has import settings that '" + params.to +
                    "' could not use; reset them first with asset.set_import_settings {\"value\": null}"));
        }
        if (context.editor().files().exists(toSidecar))
        {
            return unexpected(
                CommandError::make(ErrorKind::AlreadyExists, "'" + toSidecar + "' exists already"));
        }
    }
    if (Expected<void, CommandError> allowed = notOpenScene(context, params.from, "moved"); !allowed)
    {
        return unexpected(std::move(allowed).error());
    }
    if (std::optional<AssetReference> startup = startupReference(context, params.from))
    {
        return unexpected(CommandError::make(ErrorKind::PreconditionFailed,
                                             "the project's startup scene " + startup->asset + " (named in " +
                                                 std::string(kProjectFileName) + ") cannot be moved"));
    }
    EditorContext& editor = context.editor();
    const ReferenceIndex& index = editor.references();
    warnProblems(context, index);
    const std::vector<std::string> referring = index.filesReferring(params.from, editor.document().path());
    AssetMoveResult result;
    result.from = params.from;
    result.to = params.to;
    for (const std::string& file : referring)
    {
        const std::vector<AssetReference>* held = index.referencesIn(file);
        result.references +=
            static_cast<u32>(std::count_if(held->begin(), held->end(), [&](const AssetReference& r) {
                return refersTo(r.asset, params.from);
            }));
    }

    if (Expected<void, CommandError> moved = context.edit().moveFile(params.from, params.to); !moved)
    {
        return unexpected(std::move(moved).error());
    }
    if (moveSidecar)
    {
        if (Expected<void, CommandError> moved = context.edit().moveFile(fromSidecar, toSidecar); !moved)
        {
            return unexpected(std::move(moved).error());
        }
    }
    for (const std::string& file : referring)
    {
        // A referring file inside a moved folder moved with it.
        const std::string current =
            refersTo(file, params.from) ? movedReference(file, params.from, params.to) : file;
        std::string text;
        if (const FileError error = editor.files().readText(current, text); error != FileError::None)
        {
            return unexpected(CommandError::make(ErrorKind::IoError, "cannot read '" + current + "' (" +
                                                                         std::string(fileErrorName(error)) +
                                                                         ")"));
        }
        const std::string extension = lowerExtension(current);
        Expected<std::optional<std::string>, std::string> rewritten =
            extension == kSceneExtension || extension == kPrefabExtension
                ? rewriteSceneReferences(text, params.from, params.to, editor.prefabSource())
            : extension == kMaterialAssetExtension
                ? rewriteMaterialReferences(text, params.from, params.to)
                : rewriteSettingsFileReferences(text, params.from, params.to);
        if (!rewritten)
        {
            return unexpected(CommandError::make(ErrorKind::Internal, "cannot update the references in '" +
                                                                          current +
                                                                          "': " + rewritten.error()));
        }
        if (!*rewritten)
        {
            continue;
        }
        if (Expected<bool, CommandError> written = context.edit().writeFile(current, **rewritten); !written)
        {
            return unexpected(std::move(written).error());
        }
        result.updated.push_back(current);
    }
    Expected<u32, CommandError> open = moveWorldReferences(context, params.from, params.to);
    if (!open)
    {
        return unexpected(std::move(open).error());
    }
    result.references += *open;
    std::sort(result.updated.begin(), result.updated.end());
    if (*open > 0)
    {
        context.warn("references in the open scene now point to " + params.to +
                     "; save the scene to keep them");
    }
    return result;
}

Expected<AssetDeleteResult, CommandError> assetDelete(CommandContext& context,
                                                      const AssetDeleteParams& params)
{
    if (Expected<void, CommandError> valid = checkAssetPath(context, params.path, "/path", false); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (Expected<void, CommandError> valid = notImportSettings(params.path, "/path"); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (Expected<FileStat, CommandError> stat = existing(context, params.path); !stat)
    {
        return unexpected(std::move(stat).error());
    }
    if (Expected<void, CommandError> allowed = notOpenScene(context, params.path, "deleted"); !allowed)
    {
        return unexpected(std::move(allowed).error());
    }
    std::vector<AssetReference> references = referencesTo(context, params.path);
    // Files inside a deleted folder go with it: their references to each other do not count.
    std::erase_if(references, [&](const AssetReference& reference) {
        return !reference.source.empty() && reference.source != context.editor().document().path() &&
               refersTo(reference.source, params.path);
    });
    if (!references.empty() && !params.force.value_or(false))
    {
        CommandError error = CommandError::make(
            ErrorKind::PreconditionFailed,
            "'" + params.path + "' is referenced " + std::to_string(references.size()) + " times (first in " +
                (references.front().source.empty() ? std::string("the open scene")
                                                   : references.front().source) +
                "); see asset.references, or pass force to delete it anyway");
        return unexpected(std::move(error));
    }
    if (Expected<void, CommandError> deleted = context.edit().deleteFile(params.path); !deleted)
    {
        return unexpected(std::move(deleted).error());
    }
    // The sidecar goes with its asset, in the same undo step.
    if (const std::string sidecar = importSettingsPath(params.path); context.editor().files().exists(sidecar))
    {
        if (Expected<void, CommandError> deleted = context.edit().deleteFile(sidecar); !deleted)
        {
            return unexpected(std::move(deleted).error());
        }
    }
    return AssetDeleteResult{params.path, std::move(references)};
}

// The bytes of the external file at @p path (an absolute path outside the project mounts).
Expected<std::vector<std::byte>, CommandError> readExternal(const std::filesystem::path& path)
{
    std::error_code code;
    if (!std::filesystem::is_regular_file(path, code))
    {
        return unexpected(
            CommandError::make(ErrorKind::NotFound, "file '" + detail::pathText(path) + "' does not exist"));
    }
    std::ifstream in(path, std::ios::binary | std::ios::ate);
    if (!in)
    {
        return unexpected(
            CommandError::make(ErrorKind::IoError, "cannot read '" + detail::pathText(path) + "'"));
    }
    const std::streamsize size = in.tellg();
    std::vector<std::byte> bytes(static_cast<usize>(std::max<std::streamsize>(size, 0)));
    if (size > 0)
    {
        in.seekg(0);
        in.read(reinterpret_cast<char*>(bytes.data()), size);
        if (!in)
        {
            return unexpected(
                CommandError::make(ErrorKind::IoError, "cannot read '" + detail::pathText(path) + "'"));
        }
    }
    return bytes;
}

Expected<AssetImportResult, CommandError> assetImport(CommandContext& context,
                                                      const AssetImportParams& params)
{
    if (params.files.empty())
    {
        return unexpected(CommandError::invalid("/files", "must name at least one file to import"));
    }
    const std::string destination = params.destination.value_or(std::string(kAssetsRoot));
    if (Expected<void, CommandError> valid = checkAssetPath(context, destination, "/destination", true);
        !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (Expected<FileStat, CommandError> stat = existing(context, destination); !stat)
    {
        return unexpected(std::move(stat).error());
    }
    else if (!stat->isDirectory)
    {
        return unexpected(
            CommandError::invalid("/destination", "must be a folder, e.g. \"assets:/textures\""));
    }
    AssetImportResult result;
    result.imported.reserve(params.files.size());
    for (usize i = 0; i < params.files.size(); ++i)
    {
        const std::string& source = params.files[i];
        const std::filesystem::path file(std::u8string(source.begin(), source.end()));
        if (source.empty() || !file.is_absolute())
        {
            return unexpected(CommandError::invalid("/files/" + std::to_string(i),
                                                    "must be an absolute path of a file on this machine"));
        }
        const std::string name = detail::pathText(file.filename());
        if (name.empty() || name == "." || name == "..")
        {
            return unexpected(CommandError::invalid("/files/" + std::to_string(i), "names no file"));
        }
        const std::string target = joinPath(destination, name);
        if (context.editor().files().exists(target) && !params.overwrite.value_or(false))
        {
            return unexpected(CommandError::make(
                ErrorKind::AlreadyExists, "'" + target + "' exists already; pass overwrite to replace it"));
        }
        Expected<std::vector<std::byte>, CommandError> bytes = readExternal(file);
        if (!bytes)
        {
            return unexpected(std::move(bytes).error());
        }
        if (Expected<bool, CommandError> written = context.edit().writeFile(target, *bytes); !written)
        {
            return unexpected(std::move(written).error());
        }
        result.imported.push_back(target);
    }
    return result;
}

Expected<AssetRelinkResult, CommandError> assetRelink(CommandContext& context,
                                                      const AssetRelinkParams& params)
{
    if (Expected<void, CommandError> valid = checkAssetPath(context, params.from, "/from", false); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (Expected<void, CommandError> valid = checkAssetPath(context, params.to, "/to", false); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (params.from == params.to)
    {
        return unexpected(CommandError::invalid("/to", "must differ from the path being relinked"));
    }
    if (Expected<void, CommandError> valid = notImportSettings(params.from, "/from"); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (Expected<void, CommandError> valid = notImportSettings(params.to, "/to"); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (Expected<FileStat, CommandError> stat = existing(context, params.to); !stat)
    {
        return unexpected(std::move(stat).error());
    }
    if (Expected<void, CommandError> allowed = notOpenScene(context, params.from, "relinked"); !allowed)
    {
        return unexpected(std::move(allowed).error());
    }
    EditorContext& editor = context.editor();
    const ReferenceIndex& index = editor.references();
    warnProblems(context, index);
    const std::vector<std::string> referring = index.filesReferring(params.from, editor.document().path());
    AssetRelinkResult result;
    result.from = params.from;
    result.to = params.to;
    for (const std::string& file : referring)
    {
        const std::vector<AssetReference>* held = index.referencesIn(file);
        result.references +=
            static_cast<u32>(std::count_if(held->begin(), held->end(), [&](const AssetReference& r) {
                return refersTo(r.asset, params.from);
            }));
        std::string text;
        if (const FileError error = editor.files().readText(file, text); error != FileError::None)
        {
            return unexpected(
                CommandError::make(ErrorKind::IoError,
                                   "cannot read '" + file + "' (" + std::string(fileErrorName(error)) + ")"));
        }
        const std::string extension = lowerExtension(file);
        Expected<std::optional<std::string>, std::string> rewritten =
            extension == kSceneExtension || extension == kPrefabExtension
                ? rewriteSceneReferences(text, params.from, params.to, editor.prefabSource())
            : extension == kMaterialAssetExtension
                ? rewriteMaterialReferences(text, params.from, params.to)
                : rewriteSettingsFileReferences(text, params.from, params.to);
        if (!rewritten)
        {
            return unexpected(CommandError::make(ErrorKind::Internal, "cannot update the references in '" +
                                                                          file + "': " + rewritten.error()));
        }
        if (!*rewritten)
        {
            continue;
        }
        if (Expected<bool, CommandError> written = context.edit().writeFile(file, **rewritten); !written)
        {
            return unexpected(std::move(written).error());
        }
        result.updated.push_back(file);
    }
    Expected<u32, CommandError> open = moveWorldReferences(context, params.from, params.to);
    if (!open)
    {
        return unexpected(std::move(open).error());
    }
    result.references += *open;
    std::sort(result.updated.begin(), result.updated.end());
    if (*open > 0)
    {
        context.warn("references in the open scene now point to " + params.to +
                     "; save the scene to keep them");
    }
    return result;
}

Expected<AssetCookResult, CommandError> assetCook(CommandContext& context, const NoParams&)
{
    if (Expected<void, CommandError> open = requireProject(context); !open)
    {
        return unexpected(std::move(open).error());
    }
    const CookResult cooked = cookAssets(context.editor().files(), "assets:/", "cache:/");
    AssetCookResult result;
    result.images = cooked.images;
    result.models = cooked.models;
    result.materials = cooked.materials;
    result.fonts = cooked.fonts;
    result.errors = cooked.errors;
    for (const std::string& error : result.errors)
    {
        context.warn(error);
    }
    return result;
}

Expected<AssetPackResult, CommandError> assetPack(CommandContext& context, const AssetPackParams& params)
{
    if (Expected<void, CommandError> open = requireProject(context); !open)
    {
        return unexpected(std::move(open).error());
    }
    if (params.path.empty())
    {
        return unexpected(CommandError::invalid("/path", "must name the target .illpak"));
    }
    std::filesystem::path assets;
    if (context.editor().files().resolve("assets:/", assets) != FileError::None)
    {
        return unexpected(CommandError::make(ErrorKind::IoError, "cannot resolve assets:/"));
    }
    std::filesystem::path target;
    if (params.path.find(":/") != std::string::npos)
    {
        if (context.editor().files().resolve(params.path, target) != FileError::None)
        {
            return unexpected(CommandError::invalid("/path",
                                                    "must be a project path such as "
                                                    "\"settings:/game.illpak\" or an absolute path"));
        }
    }
    else
    {
        target = std::filesystem::path(std::u8string(params.path.begin(), params.path.end()));
        if (!target.is_absolute())
        {
            return unexpected(CommandError::invalid("/path",
                                                    "must be a project path such as "
                                                    "\"settings:/game.illpak\" or an absolute path"));
        }
    }
    std::error_code code;
    const std::filesystem::path temp = std::filesystem::temp_directory_path(code) /
                                       ("illusion-pack-" + std::to_string(std::random_device{}()));
    if (const FileError error = packDirectory(assets, temp); error != FileError::None)
    {
        return unexpected(CommandError::make(
            ErrorKind::IoError, "cannot pack assets:/ (" + std::string(fileErrorName(error)) + ")"));
    }
    Expected<std::vector<std::byte>, CommandError> bytes = readExternal(temp);
    std::filesystem::remove(temp, code);
    if (!bytes)
    {
        return unexpected(std::move(bytes).error());
    }
    if (Expected<bool, CommandError> written = context.edit().writeFile(params.path, *bytes); !written)
    {
        return unexpected(std::move(written).error());
    }
    return AssetPackResult{params.path};
}

Expected<AssetReferencesResult, CommandError> assetReferences(CommandContext& context,
                                                              const FilePathParams& params)
{
    if (Expected<void, CommandError> valid = checkAssetPath(context, params.path, "/path", true); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    return AssetReferencesResult{referencesTo(context, params.path)};
}

Expected<AssetDependenciesResult, CommandError> assetDependencies(CommandContext& context,
                                                                  const FilePathParams& params)
{
    if (Expected<void, CommandError> valid = checkAssetPath(context, params.path, "/path", false); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (params.path != context.editor().document().path())
    {
        Expected<FileStat, CommandError> stat = existing(context, params.path);
        if (!stat)
        {
            return unexpected(std::move(stat).error());
        }
        if (stat->isDirectory)
        {
            return unexpected(CommandError::invalid("/path", "must be a file, not a folder"));
        }
    }
    Expected<std::vector<std::string>, CommandError> dependencies = dependenciesOf(context, params.path);
    if (!dependencies)
    {
        return unexpected(std::move(dependencies).error());
    }
    return AssetDependenciesResult{std::move(dependencies).value()};
}

Expected<AssetFindMissingResult, CommandError> assetFindMissing(CommandContext& context, const NoParams&)
{
    if (Expected<void, CommandError> open = requireProject(context); !open)
    {
        return unexpected(std::move(open).error());
    }
    EditorContext& editor = context.editor();
    const AssetCatalog& catalog = editor.assets();
    const std::string& openScene = editor.document().path();
    std::vector<AssetReference> found;
    if (std::optional<AssetReference> startup = startupReference(context, kAssetsRoot))
    {
        found.push_back(std::move(*startup));
    }
    const ReferenceIndex& index = editor.references();
    warnProblems(context, index);
    index.referencesTo(kAssetsRoot, openScene, found);
    std::vector<AssetReference> live;
    worldReferences(editor.world(), editor.entities(), editor.sceneSettings(), openScene, live);
    std::move(live.begin(), live.end(), std::back_inserter(found));
    for (const auto& [path, record] : catalog.records())
    {
        if (lowerExtension(path) == ".gltf")
        {
            for (const std::string& dependency : record.dependencies)
            {
                found.push_back(AssetReference{dependency, path, {}, {}, {}});
            }
        }
    }
    AssetFindMissingResult result;
    for (AssetReference& reference : found)
    {
        const std::string_view path = std::string_view(reference.asset).substr(0, reference.asset.find('#'));
        if (refersTo(path, kAssetsRoot) && path != kAssetsRoot && catalog.find(path) == nullptr)
        {
            result.assets.emplace_back(path);
            result.references.push_back(std::move(reference));
        }
    }
    sortReferences(result.references);
    std::sort(result.assets.begin(), result.assets.end());
    result.assets.erase(std::unique(result.assets.begin(), result.assets.end()), result.assets.end());
    return result;
}

// The settings kind of the existing asset file @p path ("/path"), or why it has no import settings.
Expected<ImportSettingsKind, CommandError> importedAsset(CommandContext& context, std::string_view path,
                                                         bool allowRoot)
{
    if (Expected<void, CommandError> valid = checkAssetPath(context, path, "/path", allowRoot); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    if (Expected<void, CommandError> valid = notImportSettings(path, "/path"); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    Expected<FileStat, CommandError> stat = existing(context, path);
    if (!stat)
    {
        return unexpected(std::move(stat).error());
    }
    if (stat->isDirectory)
    {
        return ImportSettingsKind::None;
    }
    const ImportSettingsKind kind = importSettingsKindOf(path);
    if (kind == ImportSettingsKind::None)
    {
        return unexpected(CommandError::invalid(
            "/path",
            "must be a texture (.png, .jpg, .jpeg, .tga, .bmp, .hdr) or a model (.gltf, .glb, .fbx); other "
            "assets are not imported"));
    }
    return kind;
}

Expected<AssetImportSettingsResult, CommandError>
assetSetImportSettings(CommandContext& context, const AssetSetImportSettingsParams& params)
{
    Expected<ImportSettingsKind, CommandError> kind = importedAsset(context, params.path, false);
    if (!kind)
    {
        return unexpected(std::move(kind).error());
    }
    if (*kind == ImportSettingsKind::None)
    {
        return unexpected(CommandError::invalid("/path", "must be a file, not a folder"));
    }
    Expected<JsonDocument, CommandError> patch = parseParam(params.value, "/value");
    if (!patch)
    {
        return unexpected(std::move(patch).error());
    }
    Expected<std::optional<std::string>, CommandError> before = readSidecar(context, params.path);
    if (!before)
    {
        return unexpected(std::move(before).error());
    }
    const std::string sidecar = importSettingsPath(params.path);
    ImportSettings settings;
    if (*before)
    {
        Expected<ImportSettings, ImportSettingsError> current = parseImportSettings(**before, *kind);
        if (current)
        {
            settings = *current;
        }
        else if (!patch->root().isNull())
        {
            return unexpected(CommandError::make(ErrorKind::PreconditionFailed,
                                                 "'" + sidecar + "' is invalid (" + current.error().pointer +
                                                     ": " + current.error().message +
                                                     "); reset it with {\"value\": null} first"));
        }
    }
    if (Expected<void, ImportSettingsError> merged = mergeImportSettings(settings, patch->root(), *kind);
        !merged)
    {
        return unexpected(CommandError::invalid("/value" + merged.error().pointer, merged.error().message));
    }
    AssetImportSettingsResult result;
    result.path = params.path;
    result.value.text = importSettingsValue(settings, *kind);
    const std::string text = writeImportSettings(settings, *kind);
    if (text.empty())
    {
        // Every setting is a default: no sidecar.
        if (*before)
        {
            if (Expected<void, CommandError> deleted = context.edit().deleteFile(sidecar); !deleted)
            {
                return unexpected(std::move(deleted).error());
            }
            result.changed = true;
        }
        return result;
    }
    result.sidecar = sidecar;
    if (*before && **before == text)
    {
        return result;
    }
    if (Expected<bool, CommandError> written = context.edit().writeFile(sidecar, text); !written)
    {
        return unexpected(std::move(written).error());
    }
    result.changed = true;
    return result;
}

Expected<AssetReimportResult, CommandError> assetReimport(CommandContext& context,
                                                          const FilePathParams& params)
{
    Expected<ImportSettingsKind, CommandError> kind = importedAsset(context, params.path, true);
    if (!kind)
    {
        return unexpected(std::move(kind).error());
    }
    AssetReimportResult result;
    if (*kind != ImportSettingsKind::None)
    {
        result.assets.push_back(params.path);
    }
    else
    {
        std::vector<DirectoryEntry> entries;
        if (const FileError error = context.editor().files().listRecursive(params.path, entries);
            error != FileError::None)
        {
            return unexpected(CommandError::make(ErrorKind::IoError, "cannot list '" + params.path + "' (" +
                                                                         std::string(fileErrorName(error)) +
                                                                         ")"));
        }
        for (const DirectoryEntry& entry : entries)
        {
            std::string path = joinPath(params.path, entry.name);
            if (!entry.isDirectory && importSettingsKindOf(path) != ImportSettingsKind::None)
            {
                result.assets.push_back(std::move(path));
            }
        }
        std::sort(result.assets.begin(), result.assets.end());
    }
    for (const std::string& path : result.assets)
    {
        context.editor().requestReimport(path);
    }
    return result;
}

// How often a thumbnail is made again because its asset changed while it was made.
constexpr u32 kMaxThumbnailAttempts = 4;

// Fills the file fields of @p result for the thumbnail at @p thumbnail.
void setThumbnailFile(CommandContext& context, AssetThumbnailResult& result, std::string thumbnail)
{
    std::filesystem::path real;
    (void)context.editor().files().resolve(thumbnail, real);
    result.thumbnail = std::move(thumbnail);
    result.file = pathText(real);
    result.width = kThumbnailSize;
    result.height = kThumbnailSize;
}

// Waits for the thumbnail renderer, then stores the image in the cache. A cache hit is finished at once.
class ThumbnailTask final : public CommandTask<AssetThumbnailResult>
{
public:
    ThumbnailTask(EditorContext& editor, AssetThumbnailResult result, ThumbnailKind kind, u64 key) noexcept
        : m_editor(&editor)
        , m_result(std::move(result))
        , m_kind(kind)
        , m_key(key)
    {
    }

    ~ThumbnailTask() override
    {
        if (m_ticket != 0 && m_editor->thumbnailHost() == m_host)
        {
            m_host->cancelThumbnail(m_ticket);
        }
    }

    ThumbnailTask(const ThumbnailTask&) = delete;
    ThumbnailTask& operator=(const ThumbnailTask&) = delete;

    // Asks the renderer for the thumbnail.
    [[nodiscard]] Expected<void, CommandError> request()
    {
        m_host = m_editor->thumbnailHost();
        if (m_host == nullptr)
        {
            return unexpected(
                CommandError::make(ErrorKind::Unsupported, "thumbnails need the GPU of the editor window"));
        }
        Expected<u64, CommandError> ticket =
            m_host->requestThumbnail(ThumbnailRequest{m_result.path, m_kind});
        if (!ticket)
        {
            return unexpected(std::move(ticket).error());
        }
        m_ticket = *ticket;
        return {};
    }

    Expected<std::optional<AssetThumbnailResult>, CommandError> update(CommandContext& context,
                                                                       CommandProgress& progress) override
    {
        if (m_result.cached)
        {
            return std::optional<AssetThumbnailResult>(std::move(m_result));
        }
        if (m_ticket == 0)
        {
            if (Expected<void, CommandError> requested = request(); !requested)
            {
                return unexpected(std::move(requested).error());
            }
        }
        if (context.editor().thumbnailHost() != m_host)
        {
            m_ticket = 0;
            return unexpected(CommandError::make(ErrorKind::Unsupported, "the thumbnail renderer closed"));
        }
        std::optional<Expected<ThumbnailImage, CommandError>> done = m_host->thumbnail(m_ticket);
        if (!done)
        {
            progress.message = "rendering the thumbnail";
            return std::optional<AssetThumbnailResult>{};
        }
        m_ticket = 0;
        if (!*done)
        {
            return unexpected(std::move(*done).error());
        }
        // The asset may have changed while the thumbnail was made: make it again then.
        const u64 key = thumbnailKey(context.editor().assets(), m_result.path);
        if (key == 0)
        {
            return unexpected(
                CommandError::make(ErrorKind::NotFound, "'" + m_result.path + "' was removed meanwhile"));
        }
        if (key != m_key)
        {
            m_key = key;
            if (++m_attempts >= kMaxThumbnailAttempts)
            {
                return unexpected(CommandError::make(
                    ErrorKind::Conflict, "'" + m_result.path + "' keeps changing; try again later"));
            }
            progress.message = "the asset changed; rendering again";
            return std::optional<AssetThumbnailResult>{};
        }
        Expected<std::string, CommandError> stored =
            context.editor().thumbnails().store(m_result.path, m_key, done->value());
        if (!stored)
        {
            return unexpected(std::move(stored).error());
        }
        setThumbnailFile(context, m_result, std::move(stored).value());
        return std::optional<AssetThumbnailResult>(std::move(m_result));
    }

private:
    EditorContext* m_editor;
    AssetThumbnailResult m_result;
    ThumbnailKind m_kind;
    u64 m_key;
    ThumbnailHost* m_host = nullptr;
    u64 m_ticket = 0; // 0: none requested
    u32 m_attempts = 0;
};

Expected<std::unique_ptr<CommandTask<AssetThumbnailResult>>, CommandError>
assetThumbnail(CommandContext& context, const AssetThumbnailParams& params)
{
    if (Expected<void, CommandError> valid = checkAssetPath(context, params.path, "/path", false); !valid)
    {
        return unexpected(std::move(valid).error());
    }
    const std::optional<ThumbnailKind> kind = thumbnailKindOf(params.path);
    if (!kind)
    {
        return unexpected(CommandError::invalid("/path",
                                                "must be a model (.gltf, .glb, .fbx), a material file "
                                                "(.material), a texture (.png, .jpg, .jpeg, .tga, "
                                                ".bmp) or an environment (.hdr)"));
    }
    Expected<FileStat, CommandError> stat = existing(context, params.path);
    if (!stat)
    {
        return unexpected(std::move(stat).error());
    }
    if (stat->isDirectory)
    {
        return unexpected(CommandError::invalid("/path", "must be a file, not a folder"));
    }
    const u64 key = thumbnailKey(context.editor().assets(), params.path);
    if (key == 0)
    {
        return unexpected(
            CommandError::make(ErrorKind::NotFound, "'" + params.path + "' is not in the asset catalog yet"));
    }
    AssetThumbnailResult result;
    result.path = params.path;
    result.kind = std::string(thumbnailKindName(*kind));
    if (!params.refresh.value_or(false) && context.editor().thumbnails().find(params.path, key))
    {
        result.cached = true;
        setThumbnailFile(context, result, thumbnailPath(key));
        return std::unique_ptr<CommandTask<AssetThumbnailResult>>(
            std::make_unique<ThumbnailTask>(context.editor(), std::move(result), *kind, key));
    }
    auto task = std::make_unique<ThumbnailTask>(context.editor(), std::move(result), *kind, key);
    if (Expected<void, CommandError> requested = task->request(); !requested)
    {
        return unexpected(std::move(requested).error());
    }
    return std::unique_ptr<CommandTask<AssetThumbnailResult>>(std::move(task));
}

} // namespace

Expected<AssetFindMissingResult, CommandError> findMissingAssets(CommandContext& context)
{
    return assetFindMissing(context, NoParams{});
}

void registerAssetCommands(CommandRegistry& registry)
{
    registry.add<&assetList>({
        .name = "asset.list",
        .title = strings::kCommandAssetListTitle,
        .description = strings::kCommandAssetListDescription,
        .agentSummary = "Lists the assets and folders in an assets: folder with their kinds, optionally "
                        "recursive or of one kind. Example: {\"path\": \"assets:/\", \"recursive\": true, "
                        "\"kind\": \"Material\"}.",
        .category = "Asset",
        .icon = "folder_open",
        .flags = {.readOnly = true, .idempotent = true},
        .mode = CommandMode::Any,
    });
    registry.add<&assetInfo>({
        .name = "asset.info",
        .title = strings::kCommandAssetInfoTitle,
        .description = strings::kCommandAssetInfoDescription,
        .agentSummary = "Returns an asset's kind, size and how many references it has and makes. Example: "
                        "{\"path\": \"assets:/materials/red.material\"}.",
        .category = "Asset",
        .icon = "info",
        .flags = {.readOnly = true, .idempotent = true},
        .mode = CommandMode::Any,
    });
    registry.add<&assetCreateFolder>({
        .name = "asset.create_folder",
        .title = strings::kCommandAssetCreateFolderTitle,
        .description = strings::kCommandAssetCreateFolderDescription,
        .agentSummary = "Creates a folder (and missing parents) in assets:. Example: {\"path\": "
                        "\"assets:/materials\"}.",
        .category = "Asset",
        .icon = "create_new_folder",
        .flags = {.undoable = true},
        .permission = PermissionClass::Files,
        .palette = true,
    });
    registry.add<&assetMove>({
        .name = "asset.move",
        .title = strings::kCommandAssetMoveTitle,
        .description = strings::kCommandAssetMoveDescription,
        .agentSummary =
            "Moves or renames an asset or folder and updates every reference to it in scenes, materials and "
            "the open scene, as one undo step. Example: {\"from\": \"assets:/red.material\", \"to\": "
            "\"assets:/materials/red.material\"}.",
        .category = "Asset",
        .icon = "drive_file_move",
        .flags = {.undoable = true},
        .permission = PermissionClass::Files,
    });
    registry.add<&assetDelete>({
        .name = "asset.delete",
        .title = strings::kCommandAssetDeleteTitle,
        .description = strings::kCommandAssetDeleteDescription,
        .agentSummary = "Deletes an asset or folder unless something refers to it (force deletes anyway and "
                        "returns the dangling references); undo brings it back. Example: {\"path\": "
                        "\"assets:/old.material\"}.",
        .category = "Asset",
        .icon = "delete",
        .flags = {.destructive = true, .undoable = true},
        .permission = PermissionClass::Files,
    });
    registry.add<&assetImport>({
        .name = "asset.import",
        .title = strings::kCommandAssetImportTitle,
        .description = strings::kCommandAssetImportDescription,
        .agentSummary =
            "Copies external files (absolute paths, e.g. an OS file drop) into a folder of the assets: "
            "mount, "
            "as one undo step. Example: {\"files\": [\"C:/downloads/wood.png\"], \"destination\": "
            "\"assets:/textures\"}.",
        .category = "Asset",
        .icon = "download",
        .flags = {.undoable = true},
        .permission = PermissionClass::Files,
    });
    registry.add<&assetRelink>({
        .name = "asset.relink",
        .title = strings::kCommandAssetRelinkTitle,
        .description = strings::kCommandAssetRelinkDescription,
        .agentSummary =
            "Rewrites every reference to one asset path so it points to another, without moving the file "
            "(for a rename made outside the editor), as one undo step. Example: {\"from\": "
            "\"assets:/old.png\", \"to\": \"assets:/textures/new.png\"}.",
        .category = "Asset",
        .icon = "link",
        .flags = {.undoable = true},
        .permission = PermissionClass::Files,
    });
    registry.add<&assetCook>({
        .name = "asset.cook",
        .title = strings::kCommandAssetCookTitle,
        .description = strings::kCommandAssetCookDescription,
        .agentSummary =
            "Imports every texture and model under assets:/ into the project's import cache, reporting how "
            "many were cooked and which files failed. Example: {}.",
        .category = "Asset",
        .icon = "local_fire_department",
        .flags = {.readOnly = true, .idempotent = true},
        .permission = PermissionClass::Files,
    });
    registry.add<&assetPack>({
        .name = "asset.pack",
        .title = strings::kCommandAssetPackTitle,
        .description = strings::kCommandAssetPackDescription,
        .agentSummary =
            "Packs everything under assets:/ into a .illpak archive at the given project path, as one undo "
            "step. Example: {\"path\": \"settings:/game.illpak\"}.",
        .category = "Asset",
        .icon = "archive",
        .flags = {.undoable = true},
        .permission = PermissionClass::Files,
    });
    registry.add<&assetReferences>({
        .name = "asset.references",
        .title = strings::kCommandAssetReferencesTitle,
        .description = strings::kCommandAssetReferencesDescription,
        .agentSummary =
            "Lists the references to an asset (or to anything in a folder) in scenes, materials and "
            "the open scene, with the entity, Component and field of each. Example: {\"path\": "
            "\"assets:/materials/red.material\"}.",
        .category = "Asset",
        .icon = "link",
        .flags = {.readOnly = true, .idempotent = true},
        .mode = CommandMode::Any,
    });
    registry.add<&assetFindMissing>({
        .name = "asset.find_missing",
        .title = strings::kCommandAssetFindMissingTitle,
        .description = strings::kCommandAssetFindMissingDescription,
        .agentSummary =
            "Lists every reference to an assets: path that does not exist (in scenes, materials, "
            "settings, the open scene, the manifest and glTF buffers and images), with where it is. "
            "Example: {}.",
        .category = "Asset",
        .icon = "link_off",
        .flags = {.readOnly = true, .idempotent = true},
        .mode = CommandMode::Any,
        .palette = true,
    });
    registry.add<&assetSetImportSettings>({
        .name = "asset.set_import_settings",
        .title = strings::kCommandAssetSetImportSettingsTitle,
        .description = strings::kCommandAssetSetImportSettingsDescription,
        .agentSummary =
            "Merges import settings into a texture's or model's <file>.import.json sidecar (written only "
            "while a setting differs from its default, deleted when all are defaults; null resets) and "
            "reloads it. Texture: colorSpace auto|srgb|linear, generateMips, maxSize (0 = none), "
            "compression auto|none|bc7|bc5|bc4|bc6h (GPU block compression; auto = as the material asks), "
            "quality fast|normal|high (encoder effort). Model: scale, lodCount (levels of detail per mesh, "
            "0-3; 0 = none), lodReduction (0.1-0.9), lodMode general|assembly (assembly = walls, roofs and "
            "other solid parts put together), compressTextures (compress its images by use), "
            "textureQuality fast|normal|high, skins (one entry per #skin/N: generate, bones = joint to "
            "bone name or \"\" to unmap, translation = joint to Skeleton|Scaled|Animation; rig maps). "
            "Example: {\"path\": \"assets:/textures/rock_n.png\", "
            "\"value\": {\"texture\": {\"colorSpace\": \"linear\", \"compression\": \"bc5\", "
            "\"quality\": \"high\"}}}.",
        .category = "Asset",
        .icon = "tune",
        .flags = {.idempotent = true, .undoable = true},
        .permission = PermissionClass::Files,
    });
    registry.add<&assetReimport>({
        .name = "asset.reimport",
        .title = strings::kCommandAssetReimportTitle,
        .description = strings::kCommandAssetReimportDescription,
        .agentSummary = "Imports a texture or model (or every one in a folder) again on the next frame, "
                        "ignoring the import cache even if nothing changed; returns the assets. Example: "
                        "{\"path\": \"assets:/models/ship.glb\"}.",
        .category = "Asset",
        .icon = "refresh",
        .flags = {.idempotent = true},
        .mode = CommandMode::Any,
        .palette = true,
    });
    registry.addAsync<&assetThumbnail>({
        .name = "asset.thumbnail",
        .title = strings::kCommandAssetThumbnailTitle,
        .description = strings::kCommandAssetThumbnailDescription,
        .agentSummary =
            "Makes (or finds in the cache) a 256x256 PNG preview of a model, material file (on a sphere), "
            "texture or .hdr environment and returns its path; thumbnails are cached in .illusion/thumbnails "
            "by content and made again after the asset or what it uses changes. Example: {\"path\": "
            "\"assets:/models/ship.glb\"}.",
        .category = "Asset",
        .icon = "image",
        .flags = {.readOnly = true, .idempotent = true},
        .mode = CommandMode::Any,
    });
    registry.add<&assetDependencies>({
        .name = "asset.dependencies",
        .title = strings::kCommandAssetDependenciesTitle,
        .description = strings::kCommandAssetDependenciesDescription,
        .agentSummary = "Lists the assets a scene or material refers to (for the open scene, its unsaved "
                        "state). Example: {\"path\": \"assets:/scenes/main.scene\"}.",
        .category = "Asset",
        .icon = "account_tree",
        .flags = {.readOnly = true, .idempotent = true},
        .mode = CommandMode::Any,
    });
}

} // namespace illusion::editor::detail
