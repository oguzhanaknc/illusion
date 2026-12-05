#pragma once

// Helpers shared by the core command modules.

#include <illusion/core/Json.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/editor/EditorStrings.hpp>
#include <illusion/editor/core/CoreCommands.hpp>
#include <illusion/editor/core/EditorContext.hpp>

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace illusion::editor::detail
{

/// Registration functions of the modules (called by registerCoreCommands()).
void registerEditorCommands(CommandRegistry& registry);
void registerProjectCommands(CommandRegistry& registry);
void registerSceneCommands(CommandRegistry& registry);
void registerEntityCommands(CommandRegistry& registry);
void registerComponentCommands(CommandRegistry& registry);
void registerHierarchyCommands(CommandRegistry& registry);
void registerSelectionCommands(CommandRegistry& registry);
void registerViewCommands(CommandRegistry& registry);
void registerViewportCommands(CommandRegistry& registry);
void registerHistoryCommands(CommandRegistry& registry);
void registerTransactionCommands(CommandRegistry& registry);
void registerTransformCommands(CommandRegistry& registry);
void registerGizmoCommands(CommandRegistry& registry);
void registerClipboardCommands(CommandRegistry& registry);
void registerAssetCommands(CommandRegistry& registry);
void registerMaterialCommands(CommandRegistry& registry);
void registerPrefabCommands(CommandRegistry& registry);
void registerLogCommands(CommandRegistry& registry);
void registerProfilerCommands(CommandRegistry& registry);
void registerSettingsCommands(CommandRegistry& registry);
void registerUiCommands(CommandRegistry& registry);
void registerPlayCommands(CommandRegistry& registry);
void registerParticleCommands(CommandRegistry& registry);
void registerGameUiCommands(CommandRegistry& registry);
void registerInputCommands(CommandRegistry& registry);
void registerGamepadCommands(CommandRegistry& registry);
void registerSavesCommands(CommandRegistry& registry);
void registerModuleCommands(CommandRegistry& registry);
void registerNavCommands(CommandRegistry& registry);
void registerCameraCommands(CommandRegistry& registry);
void registerDecalCommands(CommandRegistry& registry);
void registerProbeCommands(CommandRegistry& registry);
/// Reflects the params and results of the probe commands (a separate unit keeps CoreCommands.cpp small enough
/// to compile).
void reflectProbeCommandTypes(StructRegistry& structs);
void registerGameCommands(CommandRegistry& registry);
void registerAiCommands(CommandRegistry& registry);
void registerAnimationCommands(CommandRegistry& registry);
void registerExportCommands(CommandRegistry& registry);
void registerToolCommands(CommandRegistry& registry);

/// A virtual path for a file inside a project mount; other files keep the text the tool printed.
std::string virtualFile(const std::string& printed, const Project& project);

/// Logs @p diagnostics and adds the first ones (up to 200 in all) to @p out with virtual paths, counting
/// errors and warnings.
void reportDiagnostics(std::span<const BuildDiagnostic> diagnostics, const Project* project,
                       std::vector<ModuleDiagnostic>& out, u32& errors, u32& warnings);

/// The text of @p key in the current locale.
std::string localized(text::Localization& localization, text::TextKey key);

/// Parses the JSON of a JsonText parameter at @p pointer.
Expected<JsonDocument, CommandError> parseParam(const JsonText& value, std::string_view pointer);

/// Fails with PreconditionFailed when no project is open.
Expected<void, CommandError> requireProject(CommandContext& context);

/// The references to assets: paths that do not exist (`asset.find_missing`); fails without a project.
Expected<AssetFindMissingResult, CommandError> findMissingAssets(CommandContext& context);

/// Matches @p text against @p pattern with `*` (any run) and `?` (one byte).
bool globMatch(std::string_view pattern, std::string_view text) noexcept;

/// Standard base64 (with padding) of @p bytes, for images in results.
std::string encodeBase64(std::string_view bytes);

/// Joins a directory path and an entry name: "assets:/" + "a" and "assets:/x" + "a".
std::string joinPath(std::string_view directory, std::string_view name);

/// Facts about the open scene.
SceneInfoResult sceneInfo(EditorContext& editor);

/// The world placement of @p entity derived through its chain of LocalTransforms, as
/// updateTransformHierarchy() derives it (Transforms of children are stale within a command that moved their
/// parents).
Transform worldTransformOf(World& world, Entity entity);

/// Drops the entities that have an ancestor in @p entities: they move with it.
void dropDescendants(World& world, std::vector<Entity>& entities);

/// Resolves the entity references of the params member "/entities", which must name at least one entity.
Expected<std::vector<Entity>, CommandError> resolveEntityList(CommandContext& context,
                                                              const std::vector<std::string>& references);

/// The reflected @p value of @p type as compact JSON (entity fields through @p entities).
Expected<std::string, CommandError> writeReflected(const TypeReflection& type, const void* value,
                                                   const EntityResolver* entities = nullptr);

} // namespace illusion::editor::detail
