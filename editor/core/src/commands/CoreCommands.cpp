#include "CommandSupport.hpp"

#include <illusion/core/Hash.hpp>
#include <illusion/ecs/StructRegistry.hpp>
#include <illusion/editor/core/Preferences.hpp>
#include <illusion/text/MessageFormat.hpp>
#include <illusion/text/TextOutput.hpp>

#include <format>
#include <mutex>

namespace illusion::editor
{

void reflectCoreCommandTypes(StructRegistry& structs)
{
    static std::once_flag once;
    std::call_once(once, [&structs] {
        reflectStruct<EntitySummary>("editor.EntitySummary", 1, structs)
            .field("id", &EntitySummary::id)
            .field("name", &EntitySummary::name)
            .field("path", &EntitySummary::path);

        reflectStruct<ListCommandsParams>("editor.ListCommandsParams", 1, structs)
            .field("category", &ListCommandsParams::category)
            .field("query", &ListCommandsParams::query);
        reflectStruct<CommandSummary>("editor.CommandSummary", 1, structs)
            .field("name", &CommandSummary::name)
            .field("version", &CommandSummary::version)
            .field("title", &CommandSummary::title)
            .field("summary", &CommandSummary::summary)
            .field("category", &CommandSummary::category)
            .field("permission", &CommandSummary::permission)
            .field("flags", &CommandSummary::flags);
        reflectStruct<ListCommandsResult>("editor.ListCommandsResult", 1, structs)
            .field("commands", &ListCommandsResult::commands);
        reflectStruct<DescribeParams>("editor.DescribeParams", 1, structs)
            .field("command", &DescribeParams::command);
        reflectStruct<DescribeResult>("editor.DescribeResult", 1, structs)
            .field("command", &DescribeResult::command)
            .field("description", &DescribeResult::description)
            .field("icon", &DescribeResult::icon)
            .field("mode", &DescribeResult::mode)
            .field("shortcut", &DescribeResult::shortcut)
            .field("params", &DescribeResult::params)
            .field("result", &DescribeResult::result);
        reflectStruct<BatchStep>("editor.BatchStep", 1, structs)
            .field("as", &BatchStep::as)
            .field("method", &BatchStep::method)
            .field("params", &BatchStep::params);
        reflectStruct<BatchParams>("editor.BatchParams", 1, structs)
            .field("label", &BatchParams::label)
            .field("atomic", &BatchParams::atomic)
            .field("steps", &BatchParams::steps);
        reflectStruct<BatchStepResult>("editor.BatchStepResult", 1, structs)
            .field("result", &BatchStepResult::result)
            .field("error", &BatchStepResult::error);
        reflectStruct<BatchResult>("editor.BatchResult", 1, structs)
            .field("steps", &BatchResult::steps)
            .field("failed", &BatchResult::failed);
        reflectStruct<WaitParams>("editor.WaitParams", 1, structs).field("frames", &WaitParams::frames);
        reflectStruct<WaitResult>("editor.WaitResult", 1, structs).field("frames", &WaitResult::frames);

        reflectStruct<ProjectInfoResult>("editor.ProjectInfoResult", 1, structs)
            .field("name", &ProjectInfoResult::name)
            .field("version", &ProjectInfoResult::version)
            .field("engineVersion", &ProjectInfoResult::engineVersion)
            .field("root", &ProjectInfoResult::root)
            .field("startupScene", &ProjectInfoResult::startupScene)
            .field("modules", &ProjectInfoResult::modules)
            .field("mounts", &ProjectInfoResult::mounts);
        reflectStruct<FilePathParams>("editor.FilePathParams", 1, structs)
            .field("path", &FilePathParams::path);
        reflectStruct<FileListParams>("editor.FileListParams", 1, structs)
            .field("path", &FileListParams::path)
            .field("recursive", &FileListParams::recursive);
        reflectStruct<FileEntry>("editor.FileEntry", 1, structs)
            .field("path", &FileEntry::path)
            .field("isDirectory", &FileEntry::isDirectory)
            .field("size", &FileEntry::size);
        reflectStruct<FileListResult>("editor.FileListResult", 1, structs)
            .field("entries", &FileListResult::entries);
        reflectStruct<FileReadResult>("editor.FileReadResult", 1, structs)
            .field("path", &FileReadResult::path)
            .field("text", &FileReadResult::text);
        reflectStruct<FileStatResult>("editor.FileStatResult", 1, structs)
            .field("path", &FileStatResult::path)
            .field("exists", &FileStatResult::exists)
            .field("isDirectory", &FileStatResult::isDirectory)
            .field("size", &FileStatResult::size);
        reflectStruct<FileWriteParams>("editor.FileWriteParams", 1, structs)
            .field("path", &FileWriteParams::path)
            .field("text", &FileWriteParams::text);
        reflectStruct<FileWriteResult>("editor.FileWriteResult", 1, structs)
            .field("path", &FileWriteResult::path)
            .field("created", &FileWriteResult::created);
        reflectStruct<FileMoveParams>("editor.FileMoveParams", 1, structs)
            .field("from", &FileMoveParams::from)
            .field("to", &FileMoveParams::to);
        reflectStruct<FilePathResult>("editor.FilePathResult", 1, structs)
            .field("path", &FilePathResult::path);
        reflectStruct<ProjectCreateParams>("editor.ProjectCreateParams", 1, structs)
            .field("directory", &ProjectCreateParams::directory)
            .field("name", &ProjectCreateParams::name)
            .field("template", &ProjectCreateParams::templateName)
            .field("discardChanges", &ProjectCreateParams::discardChanges);
        reflectStruct<ProjectOpenParams>("editor.ProjectOpenParams", 1, structs)
            .field("directory", &ProjectOpenParams::directory)
            .field("discardChanges", &ProjectOpenParams::discardChanges);
        reflectStruct<RecoverParams>("editor.RecoverParams", 1, structs)
            .field("journal", &RecoverParams::journal);
        reflectStruct<RecoverResult>("editor.RecoverResult", 1, structs)
            .field("journal", &RecoverResult::journal)
            .field("scene", &RecoverResult::scene)
            .field("operations", &RecoverResult::operations);

        reflectStruct<SceneNewParams>("editor.SceneNewParams", 1, structs)
            .field("discardChanges", &SceneNewParams::discardChanges);
        reflectStruct<SceneOpenParams>("editor.SceneOpenParams", 1, structs)
            .field("path", &SceneOpenParams::path)
            .field("discardChanges", &SceneOpenParams::discardChanges);
        reflectStruct<SceneSaveAsParams>("editor.SceneSaveAsParams", 1, structs)
            .field("path", &SceneSaveAsParams::path)
            .field("overwrite", &SceneSaveAsParams::overwrite);
        reflectStruct<SceneInfoResult>("editor.SceneInfoResult", 1, structs)
            .field("path", &SceneInfoResult::path)
            .field("name", &SceneInfoResult::name)
            .field("revision", &SceneInfoResult::revision)
            .field("dirty", &SceneInfoResult::dirty)
            .field("entities", &SceneInfoResult::entities)
            .field("roots", &SceneInfoResult::roots)
            .field("hash", &SceneInfoResult::hash);
        reflectStruct<SceneFileResult>("editor.SceneFileResult", 1, structs)
            .field("path", &SceneFileResult::path)
            .field("entities", &SceneFileResult::entities);
        reflectStruct<SceneTreeParams>("editor.SceneTreeParams", 1, structs)
            .field("root", &SceneTreeParams::root)
            .field("depth", &SceneTreeParams::depth);
        reflectStruct<TreeNode>("editor.TreeNode", 1, structs)
            .field("id", &TreeNode::id)
            .field("name", &TreeNode::name)
            .field("path", &TreeNode::path)
            .field("depth", &TreeNode::depth)
            .field("children", &TreeNode::children)
            .field("enabled", &TreeNode::enabled);
        reflectStruct<SceneTreeResult>("editor.SceneTreeResult", 1, structs)
            .field("nodes", &SceneTreeResult::nodes);
        reflectStruct<SceneQueryParams>("editor.SceneQueryParams", 1, structs)
            .field("has", &SceneQueryParams::has)
            .field("without", &SceneQueryParams::without)
            .field("name", &SceneQueryParams::name)
            .field("under", &SceneQueryParams::under)
            .field("limit", &SceneQueryParams::limit)
            .field("cursor", &SceneQueryParams::cursor);
        reflectStruct<SceneQueryResult>("editor.SceneQueryResult", 1, structs)
            .field("entities", &SceneQueryResult::entities)
            .field("total", &SceneQueryResult::total)
            .field("next", &SceneQueryResult::next);

        reflectStruct<EntityFindParams>("editor.EntityFindParams", 1, structs)
            .field("name", &EntityFindParams::name)
            .field("limit", &EntityFindParams::limit);
        reflectStruct<EntityCreateParams>("editor.EntityCreateParams", 1, structs)
            .field("name", &EntityCreateParams::name)
            .field("parent", &EntityCreateParams::parent)
            .field("index", &EntityCreateParams::index)
            .field("components", &EntityCreateParams::components);
        reflectStruct<EntityResult>("editor.EntityResult", 1, structs).field("entity", &EntityResult::entity);
        reflectStruct<EntitiesParams>("editor.EntitiesParams", 1, structs)
            .field("entities", &EntitiesParams::entities);
        reflectStruct<EntityDestroyResult>("editor.EntityDestroyResult", 1, structs)
            .field("destroyed", &EntityDestroyResult::destroyed);
        reflectStruct<EntitiesResult>("editor.EntitiesResult", 1, structs)
            .field("entities", &EntitiesResult::entities);
        reflectStruct<EntityRenameParams>("editor.EntityRenameParams", 1, structs)
            .field("entity", &EntityRenameParams::entity)
            .field("name", &EntityRenameParams::name);
        reflectStruct<EntitySetEnabledParams>("editor.EntitySetEnabledParams", 1, structs)
            .field("entity", &EntitySetEnabledParams::entity)
            .field("enabled", &EntitySetEnabledParams::enabled);
        reflectStruct<EntityGetParams>("editor.EntityGetParams", 1, structs)
            .field("entity", &EntityGetParams::entity)
            .field("components", &EntityGetParams::components);
        reflectStruct<EntityGetResult>("editor.EntityGetResult", 1, structs)
            .field("entity", &EntityGetResult::entity)
            .field("enabled", &EntityGetResult::enabled)
            .field("parent", &EntityGetResult::parent)
            .field("children", &EntityGetResult::children)
            .field("components", &EntityGetResult::components);

        reflectStruct<ComponentTypesParams>("editor.ComponentTypesParams", 1, structs)
            .field("category", &ComponentTypesParams::category);
        reflectStruct<ComponentTypeInfo>("editor.ComponentTypeInfo", 1, structs)
            .field("name", &ComponentTypeInfo::name)
            .field("displayName", &ComponentTypeInfo::displayName)
            .field("category", &ComponentTypeInfo::category)
            .field("icon", &ComponentTypeInfo::icon)
            .field("description", &ComponentTypeInfo::description)
            .field("tag", &ComponentTypeInfo::tag)
            .field("runtime", &ComponentTypeInfo::runtime);
        reflectStruct<ComponentTypesResult>("editor.ComponentTypesResult", 1, structs)
            .field("types", &ComponentTypesResult::types);
        reflectStruct<ComponentTypeParams>("editor.ComponentTypeParams", 1, structs)
            .field("type", &ComponentTypeParams::type);
        reflectStruct<ComponentSchemaResult>("editor.ComponentSchemaResult", 1, structs)
            .field("type", &ComponentSchemaResult::type)
            .field("version", &ComponentSchemaResult::version)
            .field("schema", &ComponentSchemaResult::schema);
        reflectStruct<ComponentAddParams>("editor.ComponentAddParams", 1, structs)
            .field("entity", &ComponentAddParams::entity)
            .field("type", &ComponentAddParams::type)
            .field("value", &ComponentAddParams::value);
        reflectStruct<ComponentAddResult>("editor.ComponentAddResult", 1, structs)
            .field("entity", &ComponentAddResult::entity)
            .field("added", &ComponentAddResult::added);
        reflectStruct<ComponentRefParams>("editor.ComponentRefParams", 1, structs)
            .field("entity", &ComponentRefParams::entity)
            .field("type", &ComponentRefParams::type);
        reflectStruct<ComponentGetParams>("editor.ComponentGetParams", 1, structs)
            .field("entity", &ComponentGetParams::entity)
            .field("type", &ComponentGetParams::type)
            .field("path", &ComponentGetParams::path);
        reflectStruct<ComponentGetResult>("editor.ComponentGetResult", 1, structs)
            .field("value", &ComponentGetResult::value);
        reflectStruct<ComponentSetParams>("editor.ComponentSetParams", 1, structs)
            .field("entity", &ComponentSetParams::entity)
            .field("type", &ComponentSetParams::type)
            .field("value", &ComponentSetParams::value);
        reflectStruct<ComponentSetFieldParams>("editor.ComponentSetFieldParams", 1, structs)
            .field("entity", &ComponentSetFieldParams::entity)
            .field("type", &ComponentSetFieldParams::type)
            .field("path", &ComponentSetFieldParams::path)
            .field("value", &ComponentSetFieldParams::value);
        reflectStruct<ComponentChangeResult>("editor.ComponentChangeResult", 1, structs)
            .field("entity", &ComponentChangeResult::entity)
            .field("changed", &ComponentChangeResult::changed);
        reflectStruct<ComponentResetParams>("editor.ComponentResetParams", 1, structs)
            .field("entity", &ComponentResetParams::entity)
            .field("type", &ComponentResetParams::type)
            .field("path", &ComponentResetParams::path);
        reflectStruct<ComponentCopyResult>("editor.ComponentCopyResult", 1, structs)
            .field("type", &ComponentCopyResult::type)
            .field("value", &ComponentCopyResult::value);
        reflectStruct<ComponentPasteResult>("editor.ComponentPasteResult", 1, structs)
            .field("type", &ComponentPasteResult::type)
            .field("entities", &ComponentPasteResult::entities)
            .field("added", &ComponentPasteResult::added);

        reflectStruct<SetParentParams>("editor.SetParentParams", 1, structs)
            .field("entity", &SetParentParams::entity)
            .field("parent", &SetParentParams::parent)
            .field("index", &SetParentParams::index)
            .field("keepWorld", &SetParentParams::keepWorld);
        reflectStruct<ReorderParams>("editor.ReorderParams", 1, structs)
            .field("entity", &ReorderParams::entity)
            .field("index", &ReorderParams::index);
        reflectStruct<ChildrenParams>("editor.ChildrenParams", 1, structs)
            .field("entity", &ChildrenParams::entity);

        reflectStruct<HistoryStepParams>("editor.HistoryStepParams", 1, structs)
            .field("steps", &HistoryStepParams::steps);
        reflectStruct<HistoryUndoParams>("editor.HistoryUndoParams", 1, structs)
            .field("steps", &HistoryUndoParams::steps)
            .field("scope", &HistoryUndoParams::scope);
        reflectStruct<TransactionBeginParams>("editor.TransactionBeginParams", 1, structs)
            .field("label", &TransactionBeginParams::label);
        reflectStruct<TransactionBeginResult>("editor.TransactionBeginResult", 1, structs)
            .field("label", &TransactionBeginResult::label);
        reflectStruct<TransactionEndResult>("editor.TransactionEndResult", 1, structs)
            .field("commands", &TransactionEndResult::commands)
            .field("operations", &TransactionEndResult::operations)
            .field("position", &TransactionEndResult::position)
            .field("revision", &TransactionEndResult::revision);
        reflectStruct<HistoryResult>("editor.HistoryResult", 1, structs)
            .field("steps", &HistoryResult::steps)
            .field("position", &HistoryResult::position)
            .field("revision", &HistoryResult::revision);
        reflectStruct<HistoryJumpParams>("editor.HistoryJumpParams", 1, structs)
            .field("position", &HistoryJumpParams::position);
        reflectStruct<HistoryEntry>("editor.HistoryEntry", 1, structs)
            .field("index", &HistoryEntry::index)
            .field("label", &HistoryEntry::label)
            .field("origin", &HistoryEntry::origin)
            .field("applied", &HistoryEntry::applied);
        reflectStruct<HistoryListResult>("editor.HistoryListResult", 1, structs)
            .field("steps", &HistoryListResult::steps)
            .field("position", &HistoryListResult::position)
            .field("bytes", &HistoryListResult::bytes)
            .field("budget", &HistoryListResult::budget);

        reflectStruct<SelectionResult>("editor.SelectionResult", 1, structs)
            .field("entities", &SelectionResult::entities);
        reflectStruct<ViewSetParams>("editor.ViewSetParams", 1, structs)
            .field("entities", &ViewSetParams::entities)
            .field("hidden", &ViewSetParams::hidden)
            .field("locked", &ViewSetParams::locked)
            .field("recursive", &ViewSetParams::recursive);
        reflectStruct<ViewStateResult>("editor.ViewStateResult", 1, structs)
            .field("hidden", &ViewStateResult::hidden)
            .field("locked", &ViewStateResult::locked);

        const FieldMeta angle{.unit = Unit::Degrees};
        const FieldMeta pitch{.unit = Unit::Degrees, .min = -90.0, .max = 90.0};
        const FieldMeta fov{.unit = Unit::Degrees, .min = 1.0, .max = 170.0};
        const FieldMeta extent{.min = 0.01, .max = 100000.0};
        reflectStruct<ViewportCamera>("editor.ViewportCamera", 1, structs)
            .field("pivot", &ViewportCamera::pivot)
            .field("distance", &ViewportCamera::distance, extent)
            .field("yaw", &ViewportCamera::yaw, angle)
            .field("pitch", &ViewportCamera::pitch, pitch)
            .field("fieldOfView", &ViewportCamera::fieldOfView, fov)
            .field("projection", &ViewportCamera::projection)
            .field("orthographicHeight", &ViewportCamera::orthographicHeight, extent);
        reflectStruct<ViewportVisualisers>("editor.ViewportVisualisers", 1, structs)
            .field("lights", &ViewportVisualisers::lights)
            .field("cameras", &ViewportVisualisers::cameras)
            .field("colliders", &ViewportVisualisers::colliders)
            .field("characters", &ViewportVisualisers::characters)
            .field("joints", &ViewportVisualisers::joints)
            .field("audio", &ViewportVisualisers::audio)
            .field("perception", &ViewportVisualisers::perception)
            .field("skeleton", &ViewportVisualisers::skeleton)
            .field("decals", &ViewportVisualisers::decals)
            .field("probes", &ViewportVisualisers::probes);
        reflectStruct<ViewportSettings>("editor.ViewportSettings", 1, structs)
            .field("shading", &ViewportSettings::shading)
            .field("wireframe", &ViewportSettings::wireframe)
            .field("grid", &ViewportSettings::grid)
            .field("selectionOutline", &ViewportSettings::selectionOutline)
            .field("hover", &ViewportSettings::hover)
            .field("icons", &ViewportSettings::icons)
            .field("viewCube", &ViewportSettings::viewCube)
            .field("stats", &ViewportSettings::stats)
            .field("cameraPreview", &ViewportSettings::cameraPreview)
            .field("visualisers", &ViewportSettings::visualisers)
            .field("visualiserScope", &ViewportSettings::visualiserScope)
            .field("aspect", &ViewportSettings::aspect)
            .field("width", &ViewportSettings::width)
            .field("height", &ViewportSettings::height);
        reflectStruct<ViewportParams>("editor.ViewportParams", 1, structs)
            .field("viewport", &ViewportParams::viewport);
        reflectStruct<ViewportEntry>("editor.ViewportEntry", 1, structs)
            .field("id", &ViewportEntry::id)
            .field("kind", &ViewportEntry::kind)
            .field("width", &ViewportEntry::width)
            .field("height", &ViewportEntry::height)
            .field("visible", &ViewportEntry::visible)
            .field("camera", &ViewportEntry::camera)
            .field("eye", &ViewportEntry::eye)
            .field("settings", &ViewportEntry::settings)
            .field("sceneCamera", &ViewportEntry::sceneCamera);
        reflectStruct<ViewportListResult>("editor.ViewportListResult", 1, structs)
            .field("viewports", &ViewportListResult::viewports);
        reflectStruct<ViewportCameraResult>("editor.ViewportCameraResult", 1, structs)
            .field("viewport", &ViewportCameraResult::viewport)
            .field("camera", &ViewportCameraResult::camera)
            .field("eye", &ViewportCameraResult::eye)
            .field("forward", &ViewportCameraResult::forward);
        reflectStruct<ViewportCameraSetParams>("editor.ViewportCameraSetParams", 1, structs)
            .field("viewport", &ViewportCameraSetParams::viewport)
            .field("pivot", &ViewportCameraSetParams::pivot)
            .field("distance", &ViewportCameraSetParams::distance, extent)
            .field("yaw", &ViewportCameraSetParams::yaw, angle)
            .field("pitch", &ViewportCameraSetParams::pitch, pitch)
            .field("fieldOfView", &ViewportCameraSetParams::fieldOfView, fov)
            .field("projection", &ViewportCameraSetParams::projection)
            .field("orthographicHeight", &ViewportCameraSetParams::orthographicHeight, extent)
            .field("eye", &ViewportCameraSetParams::eye)
            .field("animate", &ViewportCameraSetParams::animate);
        reflectStruct<ViewportViewParams>("editor.ViewportViewParams", 1, structs)
            .field("viewport", &ViewportViewParams::viewport)
            .field("view", &ViewportViewParams::view)
            .field("animate", &ViewportViewParams::animate);
        reflectStruct<ViewportFrameParams>("editor.ViewportFrameParams", 1, structs)
            .field("viewport", &ViewportFrameParams::viewport)
            .field("entities", &ViewportFrameParams::entities)
            .field("animate", &ViewportFrameParams::animate);
        reflectStruct<ViewportModeParams>("editor.ViewportModeParams", 1, structs)
            .field("viewport", &ViewportModeParams::viewport)
            .field("shading", &ViewportModeParams::shading)
            .field("wireframe", &ViewportModeParams::wireframe);
        reflectStruct<ViewportVisualisersParams>("editor.ViewportVisualisersParams", 1, structs)
            .field("lights", &ViewportVisualisersParams::lights)
            .field("cameras", &ViewportVisualisersParams::cameras)
            .field("colliders", &ViewportVisualisersParams::colliders)
            .field("characters", &ViewportVisualisersParams::characters)
            .field("joints", &ViewportVisualisersParams::joints)
            .field("audio", &ViewportVisualisersParams::audio)
            .field("perception", &ViewportVisualisersParams::perception)
            .field("skeleton", &ViewportVisualisersParams::skeleton)
            .field("decals", &ViewportVisualisersParams::decals)
            .field("probes", &ViewportVisualisersParams::probes);
        reflectStruct<ViewportOverlaysParams>("editor.ViewportOverlaysParams", 1, structs)
            .field("viewport", &ViewportOverlaysParams::viewport)
            .field("grid", &ViewportOverlaysParams::grid)
            .field("selectionOutline", &ViewportOverlaysParams::selectionOutline)
            .field("hover", &ViewportOverlaysParams::hover)
            .field("icons", &ViewportOverlaysParams::icons)
            .field("viewCube", &ViewportOverlaysParams::viewCube)
            .field("stats", &ViewportOverlaysParams::stats)
            .field("cameraPreview", &ViewportOverlaysParams::cameraPreview)
            .field("visualisers", &ViewportOverlaysParams::visualisers)
            .field("visualiserScope", &ViewportOverlaysParams::visualiserScope);
        reflectStruct<ViewportSettingsResult>("editor.ViewportSettingsResult", 1, structs)
            .field("viewport", &ViewportSettingsResult::viewport)
            .field("settings", &ViewportSettingsResult::settings);
        reflectStruct<ViewportProjectParams>("editor.ViewportProjectParams", 1, structs)
            .field("viewport", &ViewportProjectParams::viewport)
            .field("entity", &ViewportProjectParams::entity)
            .field("point", &ViewportProjectParams::point);
        reflectStruct<ViewportProjectResult>("editor.ViewportProjectResult", 1, structs)
            .field("x", &ViewportProjectResult::x)
            .field("y", &ViewportProjectResult::y)
            .field("depth", &ViewportProjectResult::depth)
            .field("inFront", &ViewportProjectResult::inFront)
            .field("inside", &ViewportProjectResult::inside);
        reflectStruct<ViewportPickParams>("editor.ViewportPickParams", 1, structs)
            .field("viewport", &ViewportPickParams::viewport)
            .field("x", &ViewportPickParams::x, {.min = 0.0, .max = 16384.0})
            .field("y", &ViewportPickParams::y, {.min = 0.0, .max = 16384.0})
            .field("cycle", &ViewportPickParams::cycle)
            .field("select", &ViewportPickParams::select);
        reflectStruct<ViewportPickResult>("editor.ViewportPickResult", 1, structs)
            .field("entity", &ViewportPickResult::entity)
            .field("index", &ViewportPickResult::index)
            .field("candidates", &ViewportPickResult::candidates);
        reflectStruct<ViewportIdResult>("editor.ViewportIdResult", 1, structs)
            .field("viewport", &ViewportIdResult::viewport);
        const FieldMeta resolutionWidth{.min = 16.0, .max = 7680.0};
        const FieldMeta resolutionHeight{.min = 16.0, .max = 4320.0};
        reflectStruct<ViewportAspectParams>("editor.ViewportAspectParams", 1, structs)
            .field("viewport", &ViewportAspectParams::viewport)
            .field("aspect", &ViewportAspectParams::aspect)
            .field("width", &ViewportAspectParams::width, resolutionWidth)
            .field("height", &ViewportAspectParams::height, resolutionHeight);
        const FieldMeta pixel{.min = 0.0, .max = 16384.0};
        reflectStruct<ViewportSnapParams>("editor.ViewportSnapParams", 1, structs)
            .field("viewport", &ViewportSnapParams::viewport)
            .field("x", &ViewportSnapParams::x, {.min = 0.0, .max = 16384.0})
            .field("y", &ViewportSnapParams::y, {.min = 0.0, .max = 16384.0})
            .field("to", &ViewportSnapParams::to)
            .field("exclude", &ViewportSnapParams::exclude)
            .field("tolerance", &ViewportSnapParams::tolerance, {.min = 1.0, .max = 64.0});
        reflectStruct<ViewportSnapResult>("editor.ViewportSnapResult", 1, structs)
            .field("hit", &ViewportSnapResult::hit)
            .field("kind", &ViewportSnapResult::kind)
            .field("position", &ViewportSnapResult::position)
            .field("normal", &ViewportSnapResult::normal)
            .field("rotation", &ViewportSnapResult::rotation)
            .field("entity", &ViewportSnapResult::entity);
        reflectStruct<ViewportSampleParams>("editor.ViewportSampleParams", 1, structs)
            .field("viewport", &ViewportSampleParams::viewport)
            .field("x", &ViewportSampleParams::x, pixel)
            .field("y", &ViewportSampleParams::y, pixel)
            .field("radius", &ViewportSampleParams::radius, {.min = 0.0, .max = 8.0});
        reflectStruct<ViewportSampleResult>("editor.ViewportSampleResult", 1, structs)
            .field("color", &ViewportSampleResult::color, {.hint = FieldHint::Color})
            .field("hue", &ViewportSampleResult::hue, angle)
            .field("saturation", &ViewportSampleResult::saturation)
            .field("value", &ViewportSampleResult::value)
            .field("pixels", &ViewportSampleResult::pixels);
        reflectStruct<ViewportPickRectParams>("editor.ViewportPickRectParams", 1, structs)
            .field("viewport", &ViewportPickRectParams::viewport)
            .field("x", &ViewportPickRectParams::x, pixel)
            .field("y", &ViewportPickRectParams::y, pixel)
            .field("width", &ViewportPickRectParams::width, {.min = 1.0, .max = 16384.0})
            .field("height", &ViewportPickRectParams::height, {.min = 1.0, .max = 16384.0})
            .field("select", &ViewportPickRectParams::select);
        reflectStruct<ViewportPickRectResult>("editor.ViewportPickRectResult", 1, structs)
            .field("entities", &ViewportPickRectResult::entities);
        reflectStruct<CameraBookmarkParams>("editor.CameraBookmarkParams", 1, structs)
            .field("viewport", &CameraBookmarkParams::viewport)
            .field("slot", &CameraBookmarkParams::slot, {.min = 1.0, .max = 9.0})
            .field("animate", &CameraBookmarkParams::animate);
        reflectStruct<ViewportGpuTimings>("editor.ViewportGpuTimings", 1, structs)
            .field("measured", &ViewportGpuTimings::measured)
            .field("shadows", &ViewportGpuTimings::shadows)
            .field("depth", &ViewportGpuTimings::depth)
            .field("ambientOcclusion", &ViewportGpuTimings::ambientOcclusion)
            .field("shading", &ViewportGpuTimings::shading)
            .field("post", &ViewportGpuTimings::post);
        reflectStruct<ViewportRenderStats>("editor.ViewportRenderStats", 1, structs)
            .field("frames", &ViewportRenderStats::frames)
            .field("candidates", &ViewportRenderStats::candidates)
            .field("visible", &ViewportRenderStats::visible)
            .field("drawCalls", &ViewportRenderStats::drawCalls)
            .field("triangles", &ViewportRenderStats::triangles)
            .field("shadowCasters", &ViewportRenderStats::shadowCasters)
            .field("shadowDrawCalls", &ViewportRenderStats::shadowDrawCalls)
            .field("lightsDropped", &ViewportRenderStats::lightsDropped)
            .field("particles", &ViewportRenderStats::particles)
            .field("gpu", &ViewportRenderStats::gpu);
        reflectStruct<RenderStatsResult>("editor.RenderStatsResult", 1, structs)
            .field("viewport", &RenderStatsResult::viewport)
            .field("width", &RenderStatsResult::width)
            .field("height", &RenderStatsResult::height)
            .field("stats", &RenderStatsResult::stats);
        reflectStruct<ViewportGpuInfo>("editor.ViewportGpuInfo", 1, structs)
            .field("name", &ViewportGpuInfo::name)
            .field("driver", &ViewportGpuInfo::driver)
            .field("vendorId", &ViewportGpuInfo::vendorId)
            .field("deviceId", &ViewportGpuInfo::deviceId)
            .field("apiVersion", &ViewportGpuInfo::apiVersion)
            .field("discrete", &ViewportGpuInfo::discrete)
            .field("software", &ViewportGpuInfo::software)
            .field("bindless", &ViewportGpuInfo::bindless)
            .field("validation", &ViewportGpuInfo::validation)
            .field("validationErrors", &ViewportGpuInfo::validationErrors);
        reflectStruct<RenderGpuInfoResult>("editor.RenderGpuInfoResult", 1, structs)
            .field("available", &RenderGpuInfoResult::available)
            .field("gpu", &RenderGpuInfoResult::gpu);
        reflectStruct<RenderDiagnosticsResult>("editor.RenderDiagnosticsResult", 1, structs)
            .field("available", &RenderDiagnosticsResult::available)
            .field("validation", &RenderDiagnosticsResult::validation)
            .field("validationErrors", &RenderDiagnosticsResult::validationErrors);

        reflectStruct<SettingsGetParams>("editor.SettingsGetParams", 1, structs)
            .field("type", &SettingsGetParams::type);
        reflectStruct<SettingsEntry>("editor.SettingsEntry", 1, structs)
            .field("type", &SettingsEntry::type)
            .field("known", &SettingsEntry::known)
            .field("present", &SettingsEntry::present)
            .field("version", &SettingsEntry::version)
            .field("file", &SettingsEntry::file)
            .field("value", &SettingsEntry::value);
        reflectStruct<SettingsGetResult>("editor.SettingsGetResult", 1, structs)
            .field("settings", &SettingsGetResult::settings);
        reflectStruct<SettingsSetParams>("editor.SettingsSetParams", 1, structs)
            .field("type", &SettingsSetParams::type)
            .field("value", &SettingsSetParams::value)
            .field("replace", &SettingsSetParams::replace);
        reflectStruct<SettingsSetResult>("editor.SettingsSetResult", 1, structs)
            .field("type", &SettingsSetResult::type)
            .field("changed", &SettingsSetResult::changed)
            .field("present", &SettingsSetResult::present)
            .field("value", &SettingsSetResult::value);

        const FieldMeta degrees{.unit = Unit::Degrees};
        reflectStruct<TransformGetParams>("editor.TransformGetParams", 1, structs)
            .field("entity", &TransformGetParams::entity)
            .field("space", &TransformGetParams::space);
        reflectStruct<TransformGetResult>("editor.TransformGetResult", 1, structs)
            .field("entity", &TransformGetResult::entity)
            .field("position", &TransformGetResult::position)
            .field("rotation", &TransformGetResult::rotation)
            .field("euler", &TransformGetResult::euler, degrees)
            .field("scale", &TransformGetResult::scale);
        reflectStruct<TransformSetParams>("editor.TransformSetParams", 1, structs)
            .field("entities", &TransformSetParams::entities)
            .field("space", &TransformSetParams::space)
            .field("position", &TransformSetParams::position)
            .field("rotation", &TransformSetParams::rotation)
            .field("euler", &TransformSetParams::euler, degrees)
            .field("scale", &TransformSetParams::scale);
        reflectStruct<TransformTranslateParams>("editor.TransformTranslateParams", 1, structs)
            .field("entities", &TransformTranslateParams::entities)
            .field("offset", &TransformTranslateParams::offset)
            .field("space", &TransformTranslateParams::space);
        reflectStruct<TransformRotateParams>("editor.TransformRotateParams", 1, structs)
            .field("entities", &TransformRotateParams::entities)
            .field("rotation", &TransformRotateParams::rotation)
            .field("euler", &TransformRotateParams::euler, degrees)
            .field("space", &TransformRotateParams::space)
            .field("pivot", &TransformRotateParams::pivot)
            .field("point", &TransformRotateParams::point);
        reflectStruct<TransformScaleParams>("editor.TransformScaleParams", 1, structs)
            .field("entities", &TransformScaleParams::entities)
            .field("factor", &TransformScaleParams::factor)
            .field("pivot", &TransformScaleParams::pivot)
            .field("point", &TransformScaleParams::point);
        reflectStruct<TransformResetParams>("editor.TransformResetParams", 1, structs)
            .field("entities", &TransformResetParams::entities)
            .field("position", &TransformResetParams::position)
            .field("rotation", &TransformResetParams::rotation)
            .field("scale", &TransformResetParams::scale);
        const FieldMeta grid{.min = 0.001, .max = 1000.0};
        reflectStruct<TransformSnapParams>("editor.TransformSnapParams", 1, structs)
            .field("entities", &TransformSnapParams::entities)
            .field("increment", &TransformSnapParams::increment, grid);
        reflectStruct<TransformAlignParams>("editor.TransformAlignParams", 1, structs)
            .field("entities", &TransformAlignParams::entities)
            .field("axis", &TransformAlignParams::axis)
            .field("edge", &TransformAlignParams::edge)
            .field("to", &TransformAlignParams::to);
        reflectStruct<TransformDistributeParams>("editor.TransformDistributeParams", 1, structs)
            .field("entities", &TransformDistributeParams::entities)
            .field("axis", &TransformDistributeParams::axis)
            .field("mode", &TransformDistributeParams::mode);
        reflectStruct<TransformDropParams>("editor.TransformDropParams", 1, structs)
            .field("entities", &TransformDropParams::entities)
            .field("onto", &TransformDropParams::onto);
        reflectStruct<TransformAlignViewParams>("editor.TransformAlignViewParams", 1, structs)
            .field("entities", &TransformAlignViewParams::entities)
            .field("viewport", &TransformAlignViewParams::viewport)
            .field("move", &TransformAlignViewParams::move);

        const FieldMeta snapAngle{.unit = Unit::Degrees, .min = 0.01, .max = 180.0};
        const FieldMeta snapScale{.min = 0.001, .max = 10.0};
        reflectStruct<GizmoSnap>("editor.GizmoSnap", 1, structs)
            .field("enabled", &GizmoSnap::enabled)
            .field("translate", &GizmoSnap::translate, grid)
            .field("rotate", &GizmoSnap::rotate, snapAngle)
            .field("scale", &GizmoSnap::scale, snapScale)
            .field("alignToNormal", &GizmoSnap::alignToNormal);
        reflectStruct<GizmoRuler>("editor.GizmoRuler", 1, structs)
            .field("from", &GizmoRuler::from)
            .field("to", &GizmoRuler::to);
        reflectStruct<GizmoSettings>("editor.GizmoSettings", 1, structs)
            .field("tool", &GizmoSettings::tool)
            .field("space", &GizmoSettings::space)
            .field("pivot", &GizmoSettings::pivot)
            .field("snap", &GizmoSettings::snap)
            .field("ruler", &GizmoSettings::ruler);
        reflectStruct<GizmoToolParams>("editor.GizmoToolParams", 1, structs)
            .field("tool", &GizmoToolParams::tool);
        reflectStruct<GizmoSpaceParams>("editor.GizmoSpaceParams", 1, structs)
            .field("space", &GizmoSpaceParams::space);
        reflectStruct<GizmoPivotParams>("editor.GizmoPivotParams", 1, structs)
            .field("pivot", &GizmoPivotParams::pivot);
        reflectStruct<GizmoSnapParams>("editor.GizmoSnapParams", 1, structs)
            .field("enabled", &GizmoSnapParams::enabled)
            .field("translate", &GizmoSnapParams::translate, grid)
            .field("rotate", &GizmoSnapParams::rotate, snapAngle)
            .field("scale", &GizmoSnapParams::scale, snapScale)
            .field("alignToNormal", &GizmoSnapParams::alignToNormal);
        reflectStruct<GizmoMeasureParams>("editor.GizmoMeasureParams", 1, structs)
            .field("from", &GizmoMeasureParams::from)
            .field("to", &GizmoMeasureParams::to)
            .field("entities", &GizmoMeasureParams::entities)
            .field("show", &GizmoMeasureParams::show);
        reflectStruct<Measurement>("editor.Measurement", 1, structs)
            .field("from", &Measurement::from)
            .field("to", &Measurement::to)
            .field("delta", &Measurement::delta)
            .field("distance", &Measurement::distance)
            .field("horizontal", &Measurement::horizontal)
            .field("elevation", &Measurement::elevation, {.unit = Unit::Degrees, .min = -90.0, .max = 90.0});
        reflectStruct<GizmoModalParams>("editor.GizmoModalParams", 1, structs)
            .field("operation", &GizmoModalParams::operation);

        reflectStruct<ClipboardResult>("editor.ClipboardResult", 1, structs)
            .field("entities", &ClipboardResult::entities)
            .field("text", &ClipboardResult::text);
        reflectStruct<ClipboardPasteParams>("editor.ClipboardPasteParams", 1, structs)
            .field("parent", &ClipboardPasteParams::parent)
            .field("index", &ClipboardPasteParams::index)
            .field("text", &ClipboardPasteParams::text);

        reflectStruct<AssetReference>("editor.AssetReference", 1, structs)
            .field("asset", &AssetReference::asset)
            .field("source", &AssetReference::source)
            .field("entity", &AssetReference::entity)
            .field("owner", &AssetReference::owner)
            .field("field", &AssetReference::field);
        reflectStruct<AssetListParams>("editor.AssetListParams", 1, structs)
            .field("path", &AssetListParams::path)
            .field("recursive", &AssetListParams::recursive)
            .field("kind", &AssetListParams::kind);
        reflectStruct<AssetEntry>("editor.AssetEntry", 1, structs)
            .field("path", &AssetEntry::path)
            .field("kind", &AssetEntry::kind)
            .field("size", &AssetEntry::size);
        reflectStruct<AssetListResult>("editor.AssetListResult", 1, structs)
            .field("assets", &AssetListResult::assets);
        reflectStruct<AssetInfoResult>("editor.AssetInfoResult", 1, structs)
            .field("path", &AssetInfoResult::path)
            .field("kind", &AssetInfoResult::kind)
            .field("size", &AssetInfoResult::size)
            .field("references", &AssetInfoResult::references)
            .field("dependencies", &AssetInfoResult::dependencies)
            .field("importSettings", &AssetInfoResult::importSettings);
        reflectStruct<AssetMoveParams>("editor.AssetMoveParams", 1, structs)
            .field("from", &AssetMoveParams::from)
            .field("to", &AssetMoveParams::to);
        reflectStruct<AssetMoveResult>("editor.AssetMoveResult", 1, structs)
            .field("from", &AssetMoveResult::from)
            .field("to", &AssetMoveResult::to)
            .field("references", &AssetMoveResult::references)
            .field("updated", &AssetMoveResult::updated);
        reflectStruct<AssetDeleteParams>("editor.AssetDeleteParams", 1, structs)
            .field("path", &AssetDeleteParams::path)
            .field("force", &AssetDeleteParams::force);
        reflectStruct<AssetDeleteResult>("editor.AssetDeleteResult", 1, structs)
            .field("path", &AssetDeleteResult::path)
            .field("dangling", &AssetDeleteResult::dangling);
        reflectStruct<AssetImportParams>("editor.AssetImportParams", 1, structs)
            .field("files", &AssetImportParams::files)
            .field("destination", &AssetImportParams::destination)
            .field("overwrite", &AssetImportParams::overwrite);
        reflectStruct<AssetImportResult>("editor.AssetImportResult", 1, structs)
            .field("imported", &AssetImportResult::imported);
        reflectStruct<AssetRelinkParams>("editor.AssetRelinkParams", 1, structs)
            .field("from", &AssetRelinkParams::from)
            .field("to", &AssetRelinkParams::to);
        reflectStruct<AssetRelinkResult>("editor.AssetRelinkResult", 1, structs)
            .field("from", &AssetRelinkResult::from)
            .field("to", &AssetRelinkResult::to)
            .field("references", &AssetRelinkResult::references)
            .field("updated", &AssetRelinkResult::updated);
        reflectStruct<AssetCookResult>("editor.AssetCookResult", 1, structs)
            .field("images", &AssetCookResult::images)
            .field("models", &AssetCookResult::models)
            .field("materials", &AssetCookResult::materials)
            .field("fonts", &AssetCookResult::fonts)
            .field("errors", &AssetCookResult::errors);
        reflectStruct<AssetPackParams>("editor.AssetPackParams", 1, structs)
            .field("path", &AssetPackParams::path);
        reflectStruct<AssetPackResult>("editor.AssetPackResult", 1, structs)
            .field("path", &AssetPackResult::path);
        reflectStruct<AssetReferencesResult>("editor.AssetReferencesResult", 1, structs)
            .field("references", &AssetReferencesResult::references);
        reflectStruct<AssetDependenciesResult>("editor.AssetDependenciesResult", 1, structs)
            .field("dependencies", &AssetDependenciesResult::dependencies);
        reflectStruct<AssetFindMissingResult>("editor.AssetFindMissingResult", 1, structs)
            .field("references", &AssetFindMissingResult::references)
            .field("assets", &AssetFindMissingResult::assets);
        reflectStruct<AssetSetImportSettingsParams>("editor.AssetSetImportSettingsParams", 1, structs)
            .field("path", &AssetSetImportSettingsParams::path)
            .field("value", &AssetSetImportSettingsParams::value);
        reflectStruct<AssetImportSettingsResult>("editor.AssetImportSettingsResult", 1, structs)
            .field("path", &AssetImportSettingsResult::path)
            .field("sidecar", &AssetImportSettingsResult::sidecar)
            .field("value", &AssetImportSettingsResult::value)
            .field("changed", &AssetImportSettingsResult::changed);
        reflectStruct<AssetReimportResult>("editor.AssetReimportResult", 1, structs)
            .field("assets", &AssetReimportResult::assets);
        reflectStruct<AssetThumbnailParams>("editor.AssetThumbnailParams", 1, structs)
            .field("path", &AssetThumbnailParams::path)
            .field("refresh", &AssetThumbnailParams::refresh);
        reflectStruct<AssetThumbnailResult>("editor.AssetThumbnailResult", 1, structs)
            .field("path", &AssetThumbnailResult::path)
            .field("kind", &AssetThumbnailResult::kind)
            .field("thumbnail", &AssetThumbnailResult::thumbnail)
            .field("file", &AssetThumbnailResult::file)
            .field("width", &AssetThumbnailResult::width)
            .field("height", &AssetThumbnailResult::height)
            .field("cached", &AssetThumbnailResult::cached);

        reflectStruct<PrefabCreateParams>("editor.PrefabCreateParams", 1, structs)
            .field("entity", &PrefabCreateParams::entity)
            .field("path", &PrefabCreateParams::path)
            .field("overwrite", &PrefabCreateParams::overwrite)
            .field("replace", &PrefabCreateParams::replace);
        reflectStruct<PrefabCreateResult>("editor.PrefabCreateResult", 1, structs)
            .field("path", &PrefabCreateResult::path)
            .field("created", &PrefabCreateResult::created)
            .field("entities", &PrefabCreateResult::entities)
            .field("instance", &PrefabCreateResult::instance);
        reflectStruct<PrefabInstantiateParams>("editor.PrefabInstantiateParams", 1, structs)
            .field("path", &PrefabInstantiateParams::path)
            .field("parent", &PrefabInstantiateParams::parent)
            .field("index", &PrefabInstantiateParams::index)
            .field("position", &PrefabInstantiateParams::position, {.unit = Unit::Meters});
        reflectStruct<PrefabInstanceResult>("editor.PrefabInstanceResult", 1, structs)
            .field("root", &PrefabInstanceResult::root)
            .field("instance", &PrefabInstanceResult::instance)
            .field("prefab", &PrefabInstanceResult::prefab)
            .field("entities", &PrefabInstanceResult::entities);
        reflectStruct<PrefabEntityParams>("editor.PrefabEntityParams", 1, structs)
            .field("entity", &PrefabEntityParams::entity);
        reflectStruct<PrefabUnpackResult>("editor.PrefabUnpackResult", 1, structs)
            .field("entities", &PrefabUnpackResult::entities);
        reflectStruct<PrefabOverridesResult>("editor.PrefabOverridesResult", 1, structs)
            .field("root", &PrefabOverridesResult::root)
            .field("instance", &PrefabOverridesResult::instance)
            .field("prefab", &PrefabOverridesResult::prefab)
            .field("overrides", &PrefabOverridesResult::overrides);
        reflectStruct<PrefabApplyParams>("editor.PrefabApplyParams", 1, structs)
            .field("entity", &PrefabApplyParams::entity)
            .field("component", &PrefabApplyParams::component)
            .field("field", &PrefabApplyParams::field)
            .field("all", &PrefabApplyParams::all);
        reflectStruct<PrefabApplyResult>("editor.PrefabApplyResult", 1, structs)
            .field("path", &PrefabApplyResult::path)
            .field("components", &PrefabApplyResult::components)
            .field("instances", &PrefabApplyResult::instances);
        reflectStruct<PrefabRefreshParams>("editor.PrefabRefreshParams", 1, structs)
            .field("path", &PrefabRefreshParams::path);
        reflectStruct<PrefabRefreshResult>("editor.PrefabRefreshResult", 1, structs)
            .field("prefabs", &PrefabRefreshResult::prefabs)
            .field("instances", &PrefabRefreshResult::instances);
        reflectStruct<PrefabOpenParams>("editor.PrefabOpenParams", 1, structs)
            .field("path", &PrefabOpenParams::path)
            .field("discardChanges", &PrefabOpenParams::discardChanges);
        reflectStruct<PrefabCloseParams>("editor.PrefabCloseParams", 1, structs)
            .field("discardChanges", &PrefabCloseParams::discardChanges);
        reflectStruct<PrefabRevertParams>("editor.PrefabRevertParams", 1, structs)
            .field("entity", &PrefabRevertParams::entity)
            .field("component", &PrefabRevertParams::component)
            .field("field", &PrefabRevertParams::field);
        reflectStruct<PrefabRevertResult>("editor.PrefabRevertResult", 1, structs)
            .field("components", &PrefabRevertResult::components);
        reflectStruct<MaterialCreateParams>("editor.MaterialCreateParams", 1, structs)
            .field("path", &MaterialCreateParams::path)
            .field("value", &MaterialCreateParams::value)
            .field("overwrite", &MaterialCreateParams::overwrite);
        reflectStruct<ShaderDiagnosticInfo>("editor.ShaderDiagnosticInfo", 1, structs)
            .field("file", &ShaderDiagnosticInfo::file)
            .field("line", &ShaderDiagnosticInfo::line)
            .field("column", &ShaderDiagnosticInfo::column)
            .field("severity", &ShaderDiagnosticInfo::severity)
            .field("code", &ShaderDiagnosticInfo::code)
            .field("message", &ShaderDiagnosticInfo::message);
        reflectStruct<MaterialParameterInfo>("editor.MaterialParameterInfo", 1, structs)
            .field("name", &MaterialParameterInfo::name)
            .field("type", &MaterialParameterInfo::type)
            .field("color", &MaterialParameterInfo::color)
            .field("minimum", &MaterialParameterInfo::minimum)
            .field("maximum", &MaterialParameterInfo::maximum)
            .field("defaultValue", &MaterialParameterInfo::defaultValue)
            .field("usage", &MaterialParameterInfo::usage);
        reflectStruct<MaterialShaderInfo>("editor.MaterialShaderInfo", 1, structs)
            .field("path", &MaterialShaderInfo::path)
            .field("status", &MaterialShaderInfo::status)
            .field("shadingModel", &MaterialShaderInfo::shadingModel)
            .field("worldOffset", &MaterialShaderInfo::worldOffset)
            .field("parameters", &MaterialShaderInfo::parameters)
            .field("diagnostics", &MaterialShaderInfo::diagnostics)
            .field("error", &MaterialShaderInfo::error);
        reflectStruct<MaterialGetResult>("editor.MaterialGetResult", 1, structs)
            .field("path", &MaterialGetResult::path)
            .field("value", &MaterialGetResult::value)
            .field("shader", &MaterialGetResult::shader);
        reflectStruct<MaterialSetParams>("editor.MaterialSetParams", 1, structs)
            .field("path", &MaterialSetParams::path)
            .field("value", &MaterialSetParams::value);
        reflectStruct<MaterialSetResult>("editor.MaterialSetResult", 1, structs)
            .field("path", &MaterialSetResult::path)
            .field("changed", &MaterialSetResult::changed);
        reflectStruct<MaterialCompileParams>("editor.MaterialCompileParams", 1, structs)
            .field("path", &MaterialCompileParams::path);
        reflectStruct<MaterialValidateParams>("editor.MaterialValidateParams", 1, structs)
            .field("path", &MaterialValidateParams::path);
        reflectStruct<MaterialValidateResult>("editor.MaterialValidateResult", 1, structs)
            .field("path", &MaterialValidateResult::path)
            .field("kind", &MaterialValidateResult::kind)
            .field("valid", &MaterialValidateResult::valid)
            .field("error", &MaterialValidateResult::error)
            .field("errorPath", &MaterialValidateResult::errorPath)
            .field("shader", &MaterialValidateResult::shader);

        reflectStruct<LogReadParams>("editor.LogReadParams", 1, structs)
            .field("since", &LogReadParams::since)
            .field("minLevel", &LogReadParams::minLevel)
            .field("category", &LogReadParams::category)
            .field("contains", &LogReadParams::contains)
            .field("limit", &LogReadParams::limit);
        reflectStruct<LogEntry>("editor.LogEntry", 1, structs)
            .field("sequence", &LogEntry::sequence)
            .field("time", &LogEntry::time, {.unit = Unit::Seconds})
            .field("level", &LogEntry::level)
            .field("category", &LogEntry::category)
            .field("text", &LogEntry::text);
        reflectStruct<LogReadResult>("editor.LogReadResult", 1, structs)
            .field("entries", &LogReadResult::entries)
            .field("last", &LogReadResult::last)
            .field("dropped", &LogReadResult::dropped);
        reflectStruct<LogSetLevelParams>("editor.LogSetLevelParams", 1, structs)
            .field("level", &LogSetLevelParams::level);
        reflectStruct<LogStateResult>("editor.LogStateResult", 1, structs)
            .field("level", &LogStateResult::level)
            .field("last", &LogStateResult::last);
        reflectStruct<ProfilerGetParams>("editor.ProfilerGetParams", 1, structs)
            .field("frames", &ProfilerGetParams::frames, {.min = 1.0, .max = 240.0});
        reflectStruct<ProfilerScopeEntry>("editor.ProfilerScopeEntry", 1, structs)
            .field("name", &ProfilerScopeEntry::name)
            .field("depth", &ProfilerScopeEntry::depth)
            .field("calls", &ProfilerScopeEntry::calls)
            .field("lastMs", &ProfilerScopeEntry::lastMs)
            .field("averageMs", &ProfilerScopeEntry::averageMs)
            .field("maxMs", &ProfilerScopeEntry::maxMs);
        reflectStruct<ProfilerGetResult>("editor.ProfilerGetResult", 1, structs)
            .field("paused", &ProfilerGetResult::paused)
            .field("frameIndex", &ProfilerGetResult::frameIndex)
            .field("frames", &ProfilerGetResult::frames)
            .field("averageMs", &ProfilerGetResult::averageMs)
            .field("maxMs", &ProfilerGetResult::maxMs)
            .field("fps", &ProfilerGetResult::fps)
            .field("truncated", &ProfilerGetResult::truncated)
            .field("scopes", &ProfilerGetResult::scopes);
        reflectStruct<ProfilerSetParams>("editor.ProfilerSetParams", 1, structs)
            .field("paused", &ProfilerSetParams::paused)
            .field("clear", &ProfilerSetParams::clear);
        reflectStruct<ProfilerSetResult>("editor.ProfilerSetResult", 1, structs)
            .field("paused", &ProfilerSetResult::paused)
            .field("frames", &ProfilerSetResult::frames);
        reflectStruct<DiagnosticEntry>("editor.DiagnosticEntry", 1, structs)
            .field("severity", &DiagnosticEntry::severity)
            .field("code", &DiagnosticEntry::code)
            .field("subject", &DiagnosticEntry::subject)
            .field("count", &DiagnosticEntry::count)
            .field("message", &DiagnosticEntry::message);
        reflectStruct<DiagnosticsResult>("editor.DiagnosticsResult", 1, structs)
            .field("errors", &DiagnosticsResult::errors)
            .field("warnings", &DiagnosticsResult::warnings)
            .field("issues", &DiagnosticsResult::issues);

        reflectStruct<UiPanelEntry>("editor.UiPanelEntry", 1, structs)
            .field("id", &UiPanelEntry::id)
            .field("title", &UiPanelEntry::title)
            .field("open", &UiPanelEntry::open)
            .field("docked", &UiPanelEntry::docked);
        reflectStruct<UiLayoutEntry>("editor.UiLayoutEntry", 1, structs)
            .field("name", &UiLayoutEntry::name)
            .field("builtIn", &UiLayoutEntry::builtIn)
            .field("active", &UiLayoutEntry::active);
        reflectStruct<UiStateResult>("editor.UiStateResult", 1, structs)
            .field("panels", &UiStateResult::panels)
            .field("layouts", &UiStateResult::layouts);
        reflectStruct<UiShowPanelParams>("editor.UiShowPanelParams", 1, structs)
            .field("panel", &UiShowPanelParams::panel)
            .field("open", &UiShowPanelParams::open);
        reflectStruct<UiLayoutParams>("editor.UiLayoutParams", 1, structs)
            .field("name", &UiLayoutParams::name);
        reflectStruct<UiPaletteParams>("editor.UiPaletteParams", 1, structs)
            .field("mode", &UiPaletteParams::mode)
            .field("query", &UiPaletteParams::query);
        reflectStruct<UiNotifyParams>("editor.UiNotifyParams", 1, structs)
            .field("message", &UiNotifyParams::message)
            .field("level", &UiNotifyParams::level);
        reflectStruct<ScreenshotParams>("editor.ScreenshotParams", 1, structs)
            .field("width", &ScreenshotParams::width, {.min = 64.0, .max = 7680.0})
            .field("height", &ScreenshotParams::height, {.min = 64.0, .max = 4320.0});
        reflectStruct<ResultImage>("editor.ResultImage", 1, structs)
            .field("mimeType", &ResultImage::mimeType)
            .field("data", &ResultImage::data);
        reflectStruct<ScreenshotResult>("editor.ScreenshotResult", 1, structs)
            .field("width", &ScreenshotResult::width)
            .field("height", &ScreenshotResult::height)
            .field("_images", &ScreenshotResult::_images);
        reflectStruct<PreferencesSetParams>("editor.PreferencesSetParams", 1, structs)
            .field("value", &PreferencesSetParams::value)
            .field("replace", &PreferencesSetParams::replace);
        reflectStruct<PreferencesResult>("editor.PreferencesResult", 1, structs)
            .field("value", &PreferencesResult::value);

        const FieldMeta steps{.min = 1.0, .max = 100000.0};
        reflectStruct<PlayStartParams>("editor.PlayStartParams", 1, structs)
            .field("mode", &PlayStartParams::mode)
            .field("fixedStep", &PlayStartParams::fixedStep)
            .field("seed", &PlayStartParams::seed);
        reflectStruct<PlayStatusResult>("editor.PlayStatusResult", 1, structs)
            .field("state", &PlayStatusResult::state)
            .field("mode", &PlayStatusResult::mode)
            .field("fixedStep", &PlayStatusResult::fixedStep)
            .field("timeScale", &PlayStatusResult::timeScale)
            .field("steps", &PlayStatusResult::steps)
            .field("time", &PlayStatusResult::time, {.unit = Unit::Seconds});
        reflectStruct<PlayBusEntry>("editor.PlayBusEntry", 1, structs)
            .field("name", &PlayBusEntry::name)
            .field("volume", &PlayBusEntry::volume)
            .field("paused", &PlayBusEntry::paused);
        reflectStruct<PlayDiagnosticsResult>("editor.PlayDiagnosticsResult", 1, structs)
            .field("running", &PlayDiagnosticsResult::running)
            .field("bodies", &PlayDiagnosticsResult::bodies)
            .field("characters", &PlayDiagnosticsResult::characters)
            .field("joints", &PlayDiagnosticsResult::joints)
            .field("physicsSteps", &PlayDiagnosticsResult::physicsSteps)
            .field("contacts", &PlayDiagnosticsResult::contacts)
            .field("activeVoices", &PlayDiagnosticsResult::activeVoices)
            .field("droppedSounds", &PlayDiagnosticsResult::droppedSounds)
            .field("stolenVoices", &PlayDiagnosticsResult::stolenVoices)
            .field("clips", &PlayDiagnosticsResult::clips)
            .field("loadingClips", &PlayDiagnosticsResult::loadingClips)
            .field("clipKilobytes", &PlayDiagnosticsResult::clipKilobytes)
            .field("masterVolume", &PlayDiagnosticsResult::masterVolume)
            .field("buses", &PlayDiagnosticsResult::buses);
        reflectStruct<NavBakeParams>("editor.NavBakeParams", 1, structs)
            .field("surface", &NavBakeParams::surface)
            .field("path", &NavBakeParams::path)
            .field("force", &NavBakeParams::force);
        reflectStruct<NavBakeSurface>("editor.NavBakeSurface", 1, structs)
            .field("entity", &NavBakeSurface::entity)
            .field("path", &NavBakeSurface::path)
            .field("tiles", &NavBakeSurface::tiles)
            .field("rebuiltTiles", &NavBakeSurface::rebuiltTiles)
            .field("bytes", &NavBakeSurface::bytes)
            .field("written", &NavBakeSurface::written)
            .field("dataChanged", &NavBakeSurface::dataChanged);
        reflectStruct<NavBakeResult>("editor.NavBakeResult", 1, structs)
            .field("surfaces", &NavBakeResult::surfaces)
            .field("rebuiltTiles", &NavBakeResult::rebuiltTiles)
            .field("written", &NavBakeResult::written);
        reflectStruct<NavStatusParams>("editor.NavStatusParams", 1, structs)
            .field("wait", &NavStatusParams::wait);
        reflectStruct<NavStatusSurface>("editor.NavStatusSurface", 1, structs)
            .field("entity", &NavStatusSurface::entity)
            .field("agentType", &NavStatusSurface::agentType)
            .field("data", &NavStatusSurface::data)
            .field("ready", &NavStatusSurface::ready);
        reflectStruct<NavStatusResult>("editor.NavStatusResult", 1, structs)
            .field("surfaces", &NavStatusResult::surfaces)
            .field("tiles", &NavStatusResult::tiles)
            .field("polygons", &NavStatusResult::polygons)
            .field("pendingTiles", &NavStatusResult::pendingTiles)
            .field("staleTiles", &NavStatusResult::staleTiles)
            .field("failures", &NavStatusResult::failures);
        reflectStruct<NavPathParams>("editor.NavPathParams", 1, structs)
            .field("from", &NavPathParams::from)
            .field("to", &NavPathParams::to)
            .field("agentType", &NavPathParams::agentType, {.min = 0.0, .max = 7.0})
            .field("areaMask", &NavPathParams::areaMask)
            .field("maxCorners", &NavPathParams::maxCorners, {.min = 2.0, .max = 1024.0});
        reflectStruct<NavRouteResult>("editor.NavRouteResult", 1, structs)
            .field("partial", &NavRouteResult::partial)
            .field("length", &NavRouteResult::length)
            .field("total", &NavRouteResult::total)
            .field("corners", &NavRouteResult::corners);
        reflectStruct<NavDebugParams>("editor.NavDebugParams", 1, structs)
            .field("enabled", &NavDebugParams::enabled)
            .field("navMesh", &NavDebugParams::navMesh)
            .field("tiles", &NavDebugParams::tiles)
            .field("links", &NavDebugParams::links)
            .field("agents", &NavDebugParams::agents)
            .field("paths", &NavDebugParams::paths)
            .field("obstacles", &NavDebugParams::obstacles);
        reflectStruct<NavDebugResult>("editor.NavDebugResult", 1, structs)
            .field("enabled", &NavDebugResult::enabled)
            .field("navMesh", &NavDebugResult::navMesh)
            .field("tiles", &NavDebugResult::tiles)
            .field("links", &NavDebugResult::links)
            .field("agents", &NavDebugResult::agents)
            .field("paths", &NavDebugResult::paths)
            .field("obstacles", &NavDebugResult::obstacles);
        reflectStruct<CameraListCamera>("editor.CameraListCamera", 1, structs)
            .field("entity", &CameraListCamera::entity)
            .field("priority", &CameraListCamera::priority)
            .field("enabled", &CameraListCamera::enabled)
            .field("inactive", &CameraListCamera::inactive)
            .field("fieldOfView", &CameraListCamera::fieldOfView)
            .field("nearPlane", &CameraListCamera::nearPlane)
            .field("dutch", &CameraListCamera::dutch)
            .field("body", &CameraListCamera::body)
            .field("aim", &CameraListCamera::aim)
            .field("noise", &CameraListCamera::noise)
            .field("follow", &CameraListCamera::follow)
            .field("lookAt", &CameraListCamera::lookAt)
            .field("customBlend", &CameraListCamera::customBlend)
            .field("live", &CameraListCamera::live);
        reflectStruct<CameraListBrain>("editor.CameraListBrain", 1, structs)
            .field("entity", &CameraListBrain::entity)
            .field("defaultBlend", &CameraListBrain::defaultBlend)
            .field("defaultDuration", &CameraListBrain::defaultDuration)
            .field("overrides", &CameraListBrain::overrides);
        reflectStruct<CameraListResult>("editor.CameraListResult", 1, structs)
            .field("world", &CameraListResult::world)
            .field("cameras", &CameraListResult::cameras)
            .field("brains", &CameraListResult::brains)
            .field("totalCameras", &CameraListResult::totalCameras)
            .field("totalBrains", &CameraListResult::totalBrains)
            .field("impulses", &CameraListResult::impulses);
        reflectStruct<CameraStatusBrain>("editor.CameraStatusBrain", 1, structs)
            .field("entity", &CameraStatusBrain::entity)
            .field("live", &CameraStatusBrain::live)
            .field("from", &CameraStatusBrain::from)
            .field("blending", &CameraStatusBrain::blending)
            .field("progress", &CameraStatusBrain::progress)
            .field("weight", &CameraStatusBrain::weight)
            .field("position", &CameraStatusBrain::position)
            .field("rotation", &CameraStatusBrain::rotation)
            .field("fieldOfView", &CameraStatusBrain::fieldOfView)
            .field("focusDistance", &CameraStatusBrain::focusDistance)
            .field("fStop", &CameraStatusBrain::fStop)
            .field("shutterAngle", &CameraStatusBrain::shutterAngle);
        reflectStruct<CameraStatusResult>("editor.CameraStatusResult", 1, structs)
            .field("world", &CameraStatusResult::world)
            .field("live", &CameraStatusResult::live)
            .field("note", &CameraStatusResult::note)
            .field("brains", &CameraStatusResult::brains)
            .field("cameras", &CameraStatusResult::cameras)
            .field("evaluated", &CameraStatusResult::evaluated);
        reflectStruct<CameraActivateParams>("editor.CameraActivateParams", 1, structs)
            .field("entity", &CameraActivateParams::entity);
        reflectStruct<CameraActivateResult>("editor.CameraActivateResult", 1, structs)
            .field("entity", &CameraActivateResult::entity)
            .field("previous", &CameraActivateResult::previous)
            .field("priority", &CameraActivateResult::priority)
            .field("changed", &CameraActivateResult::changed);
        reflectStruct<CameraPreviewParams>("editor.CameraPreviewParams", 1, structs)
            .field("entity", &CameraPreviewParams::entity)
            .field("clear", &CameraPreviewParams::clear);
        reflectStruct<CameraPreviewResult>("editor.CameraPreviewResult", 1, structs)
            .field("entity", &CameraPreviewResult::entity);
        reflectStruct<CameraFocusParams>("editor.CameraFocusParams", 1, structs)
            .field("entity", &CameraFocusParams::entity)
            .field("target", &CameraFocusParams::target)
            .field("point", &CameraFocusParams::point)
            .field("distance", &CameraFocusParams::distance);
        reflectStruct<CameraFocusResult>("editor.CameraFocusResult", 1, structs)
            .field("entity", &CameraFocusResult::entity)
            .field("component", &CameraFocusResult::component)
            .field("previous", &CameraFocusResult::previous)
            .field("distance", &CameraFocusResult::distance)
            .field("changed", &CameraFocusResult::changed);
        detail::reflectProbeCommandTypes(structs);
        reflectStruct<DecalPoolInfo>("editor.DecalPoolInfo", 1, structs)
            .field("alive", &DecalPoolInfo::alive)
            .field("capacity", &DecalPoolInfo::capacity)
            .field("materialCount", &DecalPoolInfo::materialCount)
            .field("spawned", &DecalPoolInfo::spawned)
            .field("evicted", &DecalPoolInfo::evicted)
            .field("retired", &DecalPoolInfo::retired)
            .field("materials", &DecalPoolInfo::materials);
        reflectStruct<DecalListDecal>("editor.DecalListDecal", 1, structs)
            .field("entity", &DecalListDecal::entity)
            .field("material", &DecalListDecal::material)
            .field("size", &DecalListDecal::size)
            .field("opacity", &DecalListDecal::opacity)
            .field("sortOrder", &DecalListDecal::sortOrder)
            .field("receiverLayers", &DecalListDecal::receiverLayers)
            .field("variant", &DecalListDecal::variant)
            .field("drawDistance", &DecalListDecal::drawDistance)
            .field("visible", &DecalListDecal::visible)
            .field("inactive", &DecalListDecal::inactive);
        reflectStruct<DecalListResult>("editor.DecalListResult", 1, structs)
            .field("world", &DecalListResult::world)
            .field("decals", &DecalListResult::decals)
            .field("totalDecals", &DecalListResult::totalDecals)
            .field("pool", &DecalListResult::pool);
        reflectStruct<DecalPlaceParams>("editor.DecalPlaceParams", 1, structs)
            .field("material", &DecalPlaceParams::material)
            .field("position", &DecalPlaceParams::position)
            .field("normal", &DecalPlaceParams::normal)
            .field("twist", &DecalPlaceParams::twist, {.unit = Unit::Radians})
            .field("size", &DecalPlaceParams::size, {.min = 0.0001, .max = 1000.0})
            .field("color", &DecalPlaceParams::color, {.min = 0.0, .max = 1000.0})
            .field("opacity", &DecalPlaceParams::opacity, {.min = 0.0, .max = 1.0})
            .field("sortOrder", &DecalPlaceParams::sortOrder)
            .field("receiverLayers", &DecalPlaceParams::receiverLayers, {.min = 0.0, .max = 255.0})
            .field("variant", &DecalPlaceParams::variant)
            .field("name", &DecalPlaceParams::name);
        reflectStruct<DecalPlaceResult>("editor.DecalPlaceResult", 1, structs)
            .field("entity", &DecalPlaceResult::entity)
            .field("position", &DecalPlaceResult::position)
            .field("rotation", &DecalPlaceResult::rotation);
        reflectStruct<DecalPoolParams>("editor.DecalPoolParams", 1, structs)
            .field("clear", &DecalPoolParams::clear);
        reflectStruct<DecalPoolResult>("editor.DecalPoolResult", 1, structs)
            .field("pool", &DecalPoolResult::pool)
            .field("cleared", &DecalPoolResult::cleared);
        reflectStruct<AiStatusParams>("editor.AiStatusParams", 1, structs)
            .field("entity", &AiStatusParams::entity)
            .field("wait", &AiStatusParams::wait);
        reflectStruct<AiStatusKey>("editor.AiStatusKey", 1, structs)
            .field("name", &AiStatusKey::name)
            .field("type", &AiStatusKey::type)
            .field("set", &AiStatusKey::set)
            .field("value", &AiStatusKey::value);
        reflectStruct<AiStatusPerceived>("editor.AiStatusPerceived", 1, structs)
            .field("entity", &AiStatusPerceived::entity)
            .field("sense", &AiStatusPerceived::sense)
            .field("position", &AiStatusPerceived::position)
            .field("age", &AiStatusPerceived::age)
            .field("current", &AiStatusPerceived::current);
        reflectStruct<AiStatusAgent>("editor.AiStatusAgent", 1, structs)
            .field("entity", &AiStatusAgent::entity)
            .field("tree", &AiStatusAgent::tree)
            .field("loaded", &AiStatusAgent::loaded)
            .field("running", &AiStatusAgent::running)
            .field("ticks", &AiStatusAgent::ticks)
            .field("blackboard", &AiStatusAgent::blackboard)
            .field("perceived", &AiStatusAgent::perceived);
        reflectStruct<AiStatusResult>("editor.AiStatusResult", 1, structs)
            .field("agents", &AiStatusResult::agents)
            .field("total", &AiStatusResult::total)
            .field("ticked", &AiStatusResult::ticked)
            .field("pending", &AiStatusResult::pending)
            .field("failures", &AiStatusResult::failures);
        reflectStruct<AiSetValueParams>("editor.AiSetValueParams", 1, structs)
            .field("entity", &AiSetValueParams::entity)
            .field("key", &AiSetValueParams::key)
            .field("value", &AiSetValueParams::value);
        reflectStruct<AiSetValueResult>("editor.AiSetValueResult", 1, structs)
            .field("entity", &AiSetValueResult::entity)
            .field("key", &AiSetValueResult::key);
        reflectStruct<AiNoiseParams>("editor.AiNoiseParams", 1, structs)
            .field("position", &AiNoiseParams::position)
            .field("radius", &AiNoiseParams::radius, {.min = 0.0, .max = 1.0e6})
            .field("instigator", &AiNoiseParams::instigator)
            .field("team", &AiNoiseParams::team, {.min = 0.0, .max = 31.0});
        reflectStruct<AiNoiseResult>("editor.AiNoiseResult", 1, structs)
            .field("position", &AiNoiseResult::position)
            .field("radius", &AiNoiseResult::radius)
            .field("team", &AiNoiseResult::team)
            .field("listeners", &AiNoiseResult::listeners);
        reflectStruct<AiValidateParams>("editor.AiValidateParams", 1, structs)
            .field("path", &AiValidateParams::path);
        reflectStruct<AiValidateResult>("editor.AiValidateResult", 1, structs)
            .field("path", &AiValidateResult::path)
            .field("valid", &AiValidateResult::valid)
            .field("error", &AiValidateResult::error)
            .field("errorPath", &AiValidateResult::errorPath)
            .field("nodes", &AiValidateResult::nodes)
            .field("keys", &AiValidateResult::keys);
        reflectStruct<AnimationListParams>("editor.AnimationListParams", 1, structs)
            .field("path", &AnimationListParams::path);
        reflectStruct<AnimationListSkin>("editor.AnimationListSkin", 1, structs)
            .field("ref", &AnimationListSkin::ref)
            .field("name", &AnimationListSkin::name)
            .field("joints", &AnimationListSkin::joints)
            .field("humanoid", &AnimationListSkin::humanoid);
        reflectStruct<AnimationListClip>("editor.AnimationListClip", 1, structs)
            .field("ref", &AnimationListClip::ref)
            .field("name", &AnimationListClip::name)
            .field("duration", &AnimationListClip::duration)
            .field("channels", &AnimationListClip::channels)
            .field("source", &AnimationListClip::source);
        reflectStruct<AnimationListResult>("editor.AnimationListResult", 1, structs)
            .field("path", &AnimationListResult::path)
            .field("skins", &AnimationListResult::skins)
            .field("clips", &AnimationListResult::clips);
        reflectStruct<AnimationStatusParams>("editor.AnimationStatusParams", 1, structs)
            .field("entity", &AnimationStatusParams::entity);
        reflectStruct<AnimationStatusParameter>("editor.AnimationStatusParameter", 1, structs)
            .field("name", &AnimationStatusParameter::name)
            .field("type", &AnimationStatusParameter::type)
            .field("value", &AnimationStatusParameter::value);
        reflectStruct<AnimationStatusLayer>("editor.AnimationStatusLayer", 1, structs)
            .field("name", &AnimationStatusLayer::name)
            .field("state", &AnimationStatusLayer::state)
            .field("normalizedTime", &AnimationStatusLayer::normalizedTime)
            .field("previous", &AnimationStatusLayer::previous)
            .field("fade", &AnimationStatusLayer::fade);
        reflectStruct<AnimationStatusAnimator>("editor.AnimationStatusAnimator", 1, structs)
            .field("entity", &AnimationStatusAnimator::entity)
            .field("skeleton", &AnimationStatusAnimator::skeleton)
            .field("clip", &AnimationStatusAnimator::clip)
            .field("graph", &AnimationStatusAnimator::graph)
            .field("speed", &AnimationStatusAnimator::speed)
            .field("time", &AnimationStatusAnimator::time)
            .field("loop", &AnimationStatusAnimator::loop)
            .field("playing", &AnimationStatusAnimator::playing)
            .field("posed", &AnimationStatusAnimator::posed)
            .field("joints", &AnimationStatusAnimator::joints)
            .field("graphLoaded", &AnimationStatusAnimator::graphLoaded)
            .field("layers", &AnimationStatusAnimator::layers)
            .field("parameters", &AnimationStatusAnimator::parameters);
        reflectStruct<AnimationStatusEvent>("editor.AnimationStatusEvent", 1, structs)
            .field("entity", &AnimationStatusEvent::entity)
            .field("name", &AnimationStatusEvent::name)
            .field("layer", &AnimationStatusEvent::layer)
            .field("state", &AnimationStatusEvent::state);
        reflectStruct<AnimationStatusResult>("editor.AnimationStatusResult", 1, structs)
            .field("world", &AnimationStatusResult::world)
            .field("live", &AnimationStatusResult::live)
            .field("note", &AnimationStatusResult::note)
            .field("animators", &AnimationStatusResult::animators)
            .field("total", &AnimationStatusResult::total)
            .field("pending", &AnimationStatusResult::pending)
            .field("failures", &AnimationStatusResult::failures)
            .field("events", &AnimationStatusResult::events);
        reflectStruct<AnimationSetParameterParams>("editor.AnimationSetParameterParams", 1, structs)
            .field("entity", &AnimationSetParameterParams::entity)
            .field("name", &AnimationSetParameterParams::name)
            .field("value", &AnimationSetParameterParams::value);
        reflectStruct<AnimationSetParameterResult>("editor.AnimationSetParameterResult", 1, structs)
            .field("entity", &AnimationSetParameterResult::entity)
            .field("parameter", &AnimationSetParameterResult::parameter);
        reflectStruct<AnimationTriggerParams>("editor.AnimationTriggerParams", 1, structs)
            .field("entity", &AnimationTriggerParams::entity)
            .field("name", &AnimationTriggerParams::name);
        reflectStruct<AnimationTriggerResult>("editor.AnimationTriggerResult", 1, structs)
            .field("entity", &AnimationTriggerResult::entity)
            .field("name", &AnimationTriggerResult::name);
        reflectStruct<AnimationScrubParams>("editor.AnimationScrubParams", 1, structs)
            .field("entity", &AnimationScrubParams::entity)
            .field("time", &AnimationScrubParams::time, {.min = 0.0, .max = 1.0e6});
        reflectStruct<AnimationScrubResult>("editor.AnimationScrubResult", 1, structs)
            .field("entity", &AnimationScrubResult::entity)
            .field("previous", &AnimationScrubResult::previous)
            .field("time", &AnimationScrubResult::time)
            .field("changed", &AnimationScrubResult::changed);
        reflectStruct<AnimationValidateParams>("editor.AnimationValidateParams", 1, structs)
            .field("path", &AnimationValidateParams::path);
        reflectStruct<AnimationValidateResult>("editor.AnimationValidateResult", 1, structs)
            .field("path", &AnimationValidateResult::path)
            .field("kind", &AnimationValidateResult::kind)
            .field("valid", &AnimationValidateResult::valid)
            .field("error", &AnimationValidateResult::error)
            .field("errorPath", &AnimationValidateResult::errorPath)
            .field("parameters", &AnimationValidateResult::parameters)
            .field("layers", &AnimationValidateResult::layers)
            .field("states", &AnimationValidateResult::states)
            .field("parts", &AnimationValidateResult::parts);
        reflectStruct<AnimationRigParams>("editor.AnimationRigParams", 1, structs)
            .field("path", &AnimationRigParams::path)
            .field("skin", &AnimationRigParams::skin);
        reflectStruct<AnimationRigJoint>("editor.AnimationRigJoint", 1, structs)
            .field("name", &AnimationRigJoint::name)
            .field("parent", &AnimationRigJoint::parent)
            .field("bone", &AnimationRigJoint::bone)
            .field("translation", &AnimationRigJoint::translation)
            .field("overridden", &AnimationRigJoint::overridden);
        reflectStruct<AnimationRigResult>("editor.AnimationRigResult", 1, structs)
            .field("path", &AnimationRigResult::path)
            .field("skin", &AnimationRigResult::skin)
            .field("ref", &AnimationRigResult::ref)
            .field("name", &AnimationRigResult::name)
            .field("generated", &AnimationRigResult::generated)
            .field("humanoid", &AnimationRigResult::humanoid)
            .field("missing", &AnimationRigResult::missing)
            .field("warnings", &AnimationRigResult::warnings)
            .field("joints", &AnimationRigResult::joints);
        reflectStruct<AnimationMapJointParams>("editor.AnimationMapJointParams", 1, structs)
            .field("path", &AnimationMapJointParams::path)
            .field("skin", &AnimationMapJointParams::skin)
            .field("joint", &AnimationMapJointParams::joint)
            .field("bone", &AnimationMapJointParams::bone)
            .field("translation", &AnimationMapJointParams::translation);
        reflectStruct<AnimationMapJointResult>("editor.AnimationMapJointResult", 1, structs)
            .field("path", &AnimationMapJointResult::path)
            .field("skin", &AnimationMapJointResult::skin)
            .field("joint", &AnimationMapJointResult::joint)
            .field("bone", &AnimationMapJointResult::bone)
            .field("translation", &AnimationMapJointResult::translation)
            .field("humanoid", &AnimationMapJointResult::humanoid)
            .field("missing", &AnimationMapJointResult::missing)
            .field("sidecar", &AnimationMapJointResult::sidecar)
            .field("changed", &AnimationMapJointResult::changed);
        reflectStruct<AnimationRetargetParams>("editor.AnimationRetargetParams", 1, structs)
            .field("clip", &AnimationRetargetParams::clip)
            .field("skeleton", &AnimationRetargetParams::skeleton);
        reflectStruct<AnimationRetargetResult>("editor.AnimationRetargetResult", 1, structs)
            .field("clip", &AnimationRetargetResult::clip)
            .field("skeleton", &AnimationRetargetResult::skeleton)
            .field("source", &AnimationRetargetResult::source)
            .field("retargeted", &AnimationRetargetResult::retargeted)
            .field("reason", &AnimationRetargetResult::reason)
            .field("channels", &AnimationRetargetResult::channels)
            .field("pairedChannels", &AnimationRetargetResult::pairedChannels)
            .field("unpaired", &AnimationRetargetResult::unpaired)
            .field("pairedJoints", &AnimationRetargetResult::pairedJoints)
            .field("unpairedJoints", &AnimationRetargetResult::unpairedJoints)
            .field("heightRatio", &AnimationRetargetResult::heightRatio);
        reflectStruct<PlaySetMixParams>("editor.PlaySetMixParams", 1, structs)
            .field("masterVolume", &PlaySetMixParams::masterVolume, {.min = 0.0, .max = 4.0})
            .field("bus", &PlaySetMixParams::bus)
            .field("volume", &PlaySetMixParams::volume, {.min = 0.0, .max = 4.0})
            .field("paused", &PlaySetMixParams::paused);
        reflectStruct<ParticlesParams>("editor.ParticlesParams", 1, structs)
            .field("entity", &ParticlesParams::entity);
        reflectStruct<ParticlesEmitParams>("editor.ParticlesEmitParams", 1, structs)
            .field("entity", &ParticlesEmitParams::entity)
            .field("count", &ParticlesEmitParams::count, {.min = 1.0, .max = 65536.0});
        reflectStruct<ParticlesResult>("editor.ParticlesResult", 1, structs)
            .field("alive", &ParticlesResult::alive)
            .field("playing", &ParticlesResult::playing)
            .field("emitted", &ParticlesResult::emitted);
        reflectStruct<ParticlesStatsParams>("editor.ParticlesStatsParams", 1, structs)
            .field("entity", &ParticlesStatsParams::entity);
        reflectStruct<ParticlesStatsResult>("editor.ParticlesStatsResult", 1, structs)
            .field("emitters", &ParticlesStatsResult::emitters)
            .field("playing", &ParticlesStatsResult::playing)
            .field("alive", &ParticlesStatsResult::alive);
        reflectStruct<GameUiCreateParams>("editor.GameUiCreateParams", 1, structs)
            .field("kind", &GameUiCreateParams::kind)
            .field("parent", &GameUiCreateParams::parent)
            .field("name", &GameUiCreateParams::name)
            .field("text", &GameUiCreateParams::text);
        reflectStruct<GameUiPart>("editor.GameUiPart", 1, structs)
            .field("role", &GameUiPart::role)
            .field("entity", &GameUiPart::entity);
        reflectStruct<GameUiCreateResult>("editor.GameUiCreateResult", 1, structs)
            .field("entity", &GameUiCreateResult::entity)
            .field("parts", &GameUiCreateResult::parts)
            .field("canvas", &GameUiCreateResult::canvas);
        reflectStruct<GameUiLayoutParams>("editor.GameUiLayoutParams", 1, structs)
            .field("entity", &GameUiLayoutParams::entity)
            .field("width", &GameUiLayoutParams::width, {.min = 1.0, .max = 16384.0})
            .field("height", &GameUiLayoutParams::height, {.min = 1.0, .max = 16384.0});
        reflectStruct<GameUiCanvasInfo>("editor.GameUiCanvasInfo", 1, structs)
            .field("entity", &GameUiCanvasInfo::entity)
            .field("order", &GameUiCanvasInfo::order)
            .field("modal", &GameUiCanvasInfo::modal)
            .field("pixelsPerUnit", &GameUiCanvasInfo::pixelsPerUnit)
            .field("size", &GameUiCanvasInfo::size)
            .field("areaMin", &GameUiCanvasInfo::areaMin)
            .field("areaMax", &GameUiCanvasInfo::areaMax);
        reflectStruct<GameUiElementInfo>("editor.GameUiElementInfo", 1, structs)
            .field("entity", &GameUiElementInfo::entity)
            .field("canvas", &GameUiElementInfo::canvas)
            .field("min", &GameUiElementInfo::min)
            .field("max", &GameUiElementInfo::max)
            .field("pixelMin", &GameUiElementInfo::pixelMin)
            .field("pixelMax", &GameUiElementInfo::pixelMax)
            .field("opacity", &GameUiElementInfo::opacity)
            .field("visible", &GameUiElementInfo::visible)
            .field("interactable", &GameUiElementInfo::interactable)
            .field("focused", &GameUiElementInfo::focused);
        reflectStruct<GameUiLayoutResult>("editor.GameUiLayoutResult", 1, structs)
            .field("world", &GameUiLayoutResult::world)
            .field("width", &GameUiLayoutResult::width)
            .field("height", &GameUiLayoutResult::height)
            .field("canvases", &GameUiLayoutResult::canvases)
            .field("elements", &GameUiLayoutResult::elements);
        reflectStruct<GameUiClickParams>("editor.GameUiClickParams", 1, structs)
            .field("entity", &GameUiClickParams::entity);
        reflectStruct<GameUiEventInfo>("editor.GameUiEventInfo", 1, structs)
            .field("type", &GameUiEventInfo::type)
            .field("entity", &GameUiEventInfo::entity)
            .field("value", &GameUiEventInfo::value);
        reflectStruct<GameUiClickResult>("editor.GameUiClickResult", 1, structs)
            .field("entity", &GameUiClickResult::entity)
            .field("pixels", &GameUiClickResult::pixels)
            .field("updates", &GameUiClickResult::updates)
            .field("events", &GameUiClickResult::events);
        reflectStruct<GameUiFocusParams>("editor.GameUiFocusParams", 1, structs)
            .field("entity", &GameUiFocusParams::entity);
        reflectStruct<GameUiFocusResult>("editor.GameUiFocusResult", 1, structs)
            .field("focused", &GameUiFocusResult::focused);
        reflectStruct<GameUiPickParams>("editor.GameUiPickParams", 1, structs)
            .field("x", &GameUiPickParams::x)
            .field("y", &GameUiPickParams::y)
            .field("width", &GameUiPickParams::width, {.min = 1.0, .max = 16384.0})
            .field("height", &GameUiPickParams::height, {.min = 1.0, .max = 16384.0});
        reflectStruct<GameUiPickResult>("editor.GameUiPickResult", 1, structs)
            .field("entity", &GameUiPickResult::entity)
            .field("path", &GameUiPickResult::path);
        reflectStruct<GameUiPlaceParams>("editor.GameUiPlaceParams", 1, structs)
            .field("entity", &GameUiPlaceParams::entity)
            .field("min", &GameUiPlaceParams::min)
            .field("max", &GameUiPlaceParams::max)
            .field("width", &GameUiPlaceParams::width, {.min = 1.0, .max = 16384.0})
            .field("height", &GameUiPlaceParams::height, {.min = 1.0, .max = 16384.0});
        reflectStruct<GameUiSetAnchorsParams>("editor.GameUiSetAnchorsParams", 1, structs)
            .field("entity", &GameUiSetAnchorsParams::entity)
            .field("preset", &GameUiSetAnchorsParams::preset)
            .field("anchorMin", &GameUiSetAnchorsParams::anchorMin, {.min = 0.0, .max = 1.0})
            .field("anchorMax", &GameUiSetAnchorsParams::anchorMax, {.min = 0.0, .max = 1.0})
            .field("keepRect", &GameUiSetAnchorsParams::keepRect)
            .field("width", &GameUiSetAnchorsParams::width, {.min = 1.0, .max = 16384.0})
            .field("height", &GameUiSetAnchorsParams::height, {.min = 1.0, .max = 16384.0});
        reflectStruct<GameUiPlacementResult>("editor.GameUiPlacementResult", 1, structs)
            .field("entity", &GameUiPlacementResult::entity)
            .field("anchorMin", &GameUiPlacementResult::anchorMin)
            .field("anchorMax", &GameUiPlacementResult::anchorMax)
            .field("offsetMin", &GameUiPlacementResult::offsetMin)
            .field("offsetMax", &GameUiPlacementResult::offsetMax)
            .field("size", &GameUiPlacementResult::size)
            .field("placedByLayout", &GameUiPlacementResult::placedByLayout);
        reflectStruct<PlayPauseParams>("editor.PlayPauseParams", 1, structs)
            .field("paused", &PlayPauseParams::paused);
        reflectStruct<PlayStepParams>("editor.PlayStepParams", 1, structs)
            .field("steps", &PlayStepParams::steps, steps);
        reflectStruct<PlayTimeScaleParams>("editor.PlayTimeScaleParams", 1, structs)
            .field("scale", &PlayTimeScaleParams::scale, {.min = 0.0, .max = 100.0});
        reflectStruct<PlayRunUntilParams>("editor.PlayRunUntilParams", 1, structs)
            .field("maxSteps", &PlayRunUntilParams::maxSteps, steps)
            .field("entity", &PlayRunUntilParams::entity)
            .field("exists", &PlayRunUntilParams::exists)
            .field("component", &PlayRunUntilParams::component)
            .field("field", &PlayRunUntilParams::field)
            .field("equals", &PlayRunUntilParams::equals);
        reflectStruct<PlayRunUntilResult>("editor.PlayRunUntilResult", 1, structs)
            .field("met", &PlayRunUntilResult::met)
            .field("steps", &PlayRunUntilResult::steps)
            .field("status", &PlayRunUntilResult::status);
        reflectStruct<PlayKeepChangesParams>("editor.PlayKeepChangesParams", 1, structs)
            .field("entities", &PlayKeepChangesParams::entities)
            .field("components", &PlayKeepChangesParams::components);
        reflectStruct<PlayKeepChangesResult>("editor.PlayKeepChangesResult", 1, structs)
            .field("entities", &PlayKeepChangesResult::entities)
            .field("components", &PlayKeepChangesResult::components);

        reflectStruct<ModuleLoadParams>("editor.ModuleLoadParams", 1, structs)
            .field("path", &ModuleLoadParams::path);
        reflectStruct<ModuleUnloadParams>("editor.ModuleUnloadParams", 1, structs)
            .field("name", &ModuleUnloadParams::name);
        reflectStruct<PlayComponentMigration>("editor.ComponentMigration", 1, structs)
            .field("type", &PlayComponentMigration::type)
            .field("components", &PlayComponentMigration::components)
            .field("addedFields", &PlayComponentMigration::addedFields)
            .field("removedFields", &PlayComponentMigration::removedFields)
            .field("resetFields", &PlayComponentMigration::resetFields);
        reflectStruct<PlayModuleInfo>("editor.ModuleInfo", 1, structs)
            .field("name", &PlayModuleInfo::name)
            .field("version", &PlayModuleInfo::version)
            .field("path", &PlayModuleInfo::path)
            .field("shared", &PlayModuleInfo::shared)
            .field("reloads", &PlayModuleInfo::reloads)
            .field("migrated", &PlayModuleInfo::migrated);
        reflectStruct<ModuleListResult>("editor.ModuleListResult", 1, structs)
            .field("modules", &ModuleListResult::modules);
        reflectStruct<ModuleCreateParams>("editor.ModuleCreateParams", 1, structs)
            .field("name", &ModuleCreateParams::name);
        reflectStruct<ModuleCreateResult>("editor.ModuleCreateResult", 1, structs)
            .field("directory", &ModuleCreateResult::directory)
            .field("files", &ModuleCreateResult::files);
        reflectStruct<ModuleBuildParams>("editor.ModuleBuildParams", 1, structs)
            .field("modules", &ModuleBuildParams::modules)
            .field("reconfigure", &ModuleBuildParams::reconfigure)
            .field("load", &ModuleBuildParams::load);
        reflectStruct<ModuleDiagnostic>("editor.ModuleDiagnostic", 1, structs)
            .field("file", &ModuleDiagnostic::file)
            .field("line", &ModuleDiagnostic::line)
            .field("column", &ModuleDiagnostic::column)
            .field("severity", &ModuleDiagnostic::severity)
            .field("code", &ModuleDiagnostic::code)
            .field("message", &ModuleDiagnostic::message);
        reflectStruct<ModuleBuildResult>("editor.ModuleBuildResult", 1, structs)
            .field("succeeded", &ModuleBuildResult::succeeded)
            .field("configured", &ModuleBuildResult::configured)
            .field("errors", &ModuleBuildResult::errors)
            .field("warnings", &ModuleBuildResult::warnings)
            .field("diagnostics", &ModuleBuildResult::diagnostics)
            .field("libraries", &ModuleBuildResult::libraries)
            .field("loaded", &ModuleBuildResult::loaded)
            .field("reloaded", &ModuleBuildResult::reloaded)
            .field("modules", &ModuleBuildResult::modules)
            .field("output", &ModuleBuildResult::output);
        reflectStruct<ExportBuildParams>("editor.ExportBuildParams", 1, structs)
            .field("output", &ExportBuildParams::output)
            .field("configuration", &ExportBuildParams::configuration)
            .field("package", &ExportBuildParams::package)
            .field("clean", &ExportBuildParams::clean)
            .field("linuxRuntime", &ExportBuildParams::linuxRuntime)
            .field("signCommand", &ExportBuildParams::signCommand)
            .field("codesignIdentity", &ExportBuildParams::codesignIdentity)
            .field("notaryProfile", &ExportBuildParams::notaryProfile);
        reflectStruct<ExportedFile>("editor.ExportedFile", 1, structs)
            .field("path", &ExportedFile::path)
            .field("bytes", &ExportedFile::bytes);
        reflectStruct<ExportBuildResult>("editor.ExportBuildResult", 1, structs)
            .field("succeeded", &ExportBuildResult::succeeded)
            .field("stage", &ExportBuildResult::stage)
            .field("error", &ExportBuildResult::error)
            .field("platform", &ExportBuildResult::platform)
            .field("configuration", &ExportBuildResult::configuration)
            .field("directory", &ExportBuildResult::directory)
            .field("package", &ExportBuildResult::package)
            .field("files", &ExportBuildResult::files)
            .field("totalBytes", &ExportBuildResult::totalBytes)
            .field("signedBinaries", &ExportBuildResult::signedBinaries)
            .field("notarized", &ExportBuildResult::notarized)
            .field("skipped", &ExportBuildResult::skipped)
            .field("errors", &ExportBuildResult::errors)
            .field("warnings", &ExportBuildResult::warnings)
            .field("diagnostics", &ExportBuildResult::diagnostics)
            .field("output", &ExportBuildResult::output);
        reflectStruct<OpenSourceParams>("editor.OpenSourceParams", 1, structs)
            .field("path", &OpenSourceParams::path)
            .field("line", &OpenSourceParams::line)
            .field("column", &OpenSourceParams::column);
        reflectStruct<OpenSourceResult>("editor.OpenSourceResult", 1, structs)
            .field("program", &OpenSourceResult::program)
            .field("arguments", &OpenSourceResult::arguments);
        reflectStruct<RevealParams>("editor.RevealParams", 1, structs).field("path", &RevealParams::path);
        reflectStruct<RevealResult>("editor.RevealResult", 1, structs)
            .field("file", &RevealResult::file)
            .field("program", &RevealResult::program)
            .field("arguments", &RevealResult::arguments);
        reflectStruct<ModuleReloadParams>("editor.ModuleReloadParams", 1, structs)
            .field("name", &ModuleReloadParams::name);
        reflectStruct<ModuleReloadResult>("editor.ModuleReloadResult", 1, structs)
            .field("reloaded", &ModuleReloadResult::reloaded)
            .field("modules", &ModuleReloadResult::modules);

        reflectStruct<InputAssetParams>("editor.InputAssetParams", 1, structs)
            .field("asset", &InputAssetParams::asset);
        reflectStruct<InputActionInfo>("editor.InputActionInfo", 1, structs)
            .field("name", &InputActionInfo::name)
            .field("type", &InputActionInfo::type)
            .field("bindings", &InputActionInfo::bindings);
        reflectStruct<InputActionsResult>("editor.InputActionsResult", 1, structs)
            .field("asset", &InputActionsResult::asset)
            .field("actions", &InputActionsResult::actions);
        reflectStruct<InputActionDefineParams>("editor.InputActionDefineParams", 1, structs)
            .field("asset", &InputActionDefineParams::asset)
            .field("name", &InputActionDefineParams::name)
            .field("type", &InputActionDefineParams::type)
            .field("bindings", &InputActionDefineParams::bindings);
        reflectStruct<InputActionParams>("editor.InputActionParams", 1, structs)
            .field("asset", &InputActionParams::asset)
            .field("name", &InputActionParams::name);
        reflectStruct<InputActionRenameParams>("editor.InputActionRenameParams", 1, structs)
            .field("asset", &InputActionRenameParams::asset)
            .field("name", &InputActionRenameParams::name)
            .field("newName", &InputActionRenameParams::newName);
        reflectStruct<InputBindParams>("editor.InputBindParams", 1, structs)
            .field("asset", &InputBindParams::asset)
            .field("action", &InputBindParams::action)
            .field("binding", &InputBindParams::binding);
        reflectStruct<InputKeyEvent>("editor.InputKeyEvent", 1, structs)
            .field("key", &InputKeyEvent::key)
            .field("down", &InputKeyEvent::down);
        reflectStruct<InputButtonEvent>("editor.InputButtonEvent", 1, structs)
            .field("button", &InputButtonEvent::button)
            .field("down", &InputButtonEvent::down);
        reflectStruct<InputInjectParams>("editor.InputInjectParams", 1, structs)
            .field("keys", &InputInjectParams::keys)
            .field("mouseButtons", &InputInjectParams::mouseButtons)
            .field("mousePosition", &InputInjectParams::mousePosition);
        reflectStruct<InputReadParams>("editor.InputReadParams", 1, structs)
            .field("actions", &InputReadParams::actions);
        reflectStruct<PlayActionState>("editor.PlayActionState", 1, structs)
            .field("name", &PlayActionState::name)
            .field("type", &PlayActionState::type)
            .field("down", &PlayActionState::down)
            .field("pressed", &PlayActionState::pressed)
            .field("released", &PlayActionState::released)
            .field("value", &PlayActionState::value);
        reflectStruct<InputReadResult>("editor.InputReadResult", 1, structs)
            .field("actions", &InputReadResult::actions);

        const FieldMeta unit{.min = 0.0, .max = 1.0};
        reflectStruct<GamepadAxisEntry>("editor.GamepadAxisEntry", 1, structs)
            .field("name", &GamepadAxisEntry::name)
            .field("value", &GamepadAxisEntry::value);
        reflectStruct<GamepadFingerEntry>("editor.GamepadFingerEntry", 1, structs)
            .field("down", &GamepadFingerEntry::down)
            .field("position", &GamepadFingerEntry::position)
            .field("pressure", &GamepadFingerEntry::pressure);
        reflectStruct<GamepadEntry>("editor.GamepadEntry", 1, structs)
            .field("id", &GamepadEntry::id)
            .field("name", &GamepadEntry::name)
            .field("type", &GamepadEntry::type)
            .field("player", &GamepadEntry::player)
            .field("features", &GamepadEntry::features)
            .field("buttons", &GamepadEntry::buttons)
            .field("axes", &GamepadEntry::axes)
            .field("fingers", &GamepadEntry::fingers)
            .field("motion", &GamepadEntry::motion)
            .field("gyroscope", &GamepadEntry::gyroscope)
            .field("accelerometer", &GamepadEntry::accelerometer);
        reflectStruct<GamepadListResult>("editor.GamepadListResult", 1, structs)
            .field("gamepads", &GamepadListResult::gamepads);
        reflectStruct<GamepadRumbleParams>("editor.GamepadRumbleParams", 1, structs)
            .field("gamepad", &GamepadRumbleParams::gamepad)
            .field("low", &GamepadRumbleParams::low, unit)
            .field("high", &GamepadRumbleParams::high, unit)
            .field("left", &GamepadRumbleParams::left, unit)
            .field("right", &GamepadRumbleParams::right, unit)
            .field("durationMs", &GamepadRumbleParams::durationMs, {.min = 0.0, .max = 10000.0});
        reflectStruct<GamepadLedParams>("editor.GamepadLedParams", 1, structs)
            .field("gamepad", &GamepadLedParams::gamepad)
            .field("color", &GamepadLedParams::color, unit);
        reflectStruct<GamepadTriggerEffectParams>("editor.GamepadTriggerEffectParams", 1, structs)
            .field("gamepad", &GamepadTriggerEffectParams::gamepad)
            .field("trigger", &GamepadTriggerEffectParams::trigger)
            .field("mode", &GamepadTriggerEffectParams::mode)
            .field("start", &GamepadTriggerEffectParams::start, unit)
            .field("end", &GamepadTriggerEffectParams::end, unit)
            .field("strength", &GamepadTriggerEffectParams::strength, unit)
            .field("amplitude", &GamepadTriggerEffectParams::amplitude, unit)
            .field("frequency", &GamepadTriggerEffectParams::frequency, {.min = 1.0, .max = 255.0});
        reflectStruct<GamepadMotionParams>("editor.GamepadMotionParams", 1, structs)
            .field("gamepad", &GamepadMotionParams::gamepad)
            .field("enabled", &GamepadMotionParams::enabled);
        reflectStruct<SavesSlotEntry>("editor.SavesSlotEntry", 1, structs)
            .field("name", &SavesSlotEntry::name)
            .field("title", &SavesSlotEntry::title)
            .field("playSeconds", &SavesSlotEntry::playSeconds)
            .field("gameVersion", &SavesSlotEntry::gameVersion)
            .field("custom", &SavesSlotEntry::custom)
            .field("savedAt", &SavesSlotEntry::savedAt)
            .field("state", &SavesSlotEntry::state)
            .field("screenshot", &SavesSlotEntry::screenshot);
        reflectStruct<SavesListResult>("editor.SavesListResult", 1, structs)
            .field("slots", &SavesListResult::slots)
            .field("busy", &SavesListResult::busy);
        reflectStruct<SavesWriteParams>("editor.SavesWriteParams", 1, structs)
            .field("slot", &SavesWriteParams::slot)
            .field("title", &SavesWriteParams::title)
            .field("playSeconds", &SavesWriteParams::playSeconds, {.min = 0.0})
            .field("gameVersion", &SavesWriteParams::gameVersion)
            .field("custom", &SavesWriteParams::custom);
        reflectStruct<SavesSlotParams>("editor.SavesSlotParams", 1, structs)
            .field("slot", &SavesSlotParams::slot);
        reflectStruct<SavesRequestResult>("editor.SavesRequestResult", 1, structs)
            .field("slot", &SavesRequestResult::slot)
            .field("event", &SavesRequestResult::event);
        reflectStruct<GameClockParams>("editor.GameClockParams", 1, structs)
            .field("paused", &GameClockParams::paused)
            .field("timeScale", &GameClockParams::timeScale, {.min = 0.0, .max = 4.0});
        reflectStruct<GameClockResult>("editor.GameClockResult", 1, structs)
            .field("paused", &GameClockResult::paused)
            .field("timeScale", &GameClockResult::timeScale)
            .field("realSeconds", &GameClockResult::realSeconds);
        reflectStruct<GameLoadSceneParams>("editor.GameLoadSceneParams", 1, structs)
            .field("scene", &GameLoadSceneParams::scene)
            .field("keepPersistent", &GameLoadSceneParams::keepPersistent)
            .field("holdCurrent", &GameLoadSceneParams::holdCurrent);
        reflectStruct<GameLoadSceneResult>("editor.GameLoadSceneResult", 1, structs)
            .field("scene", &GameLoadSceneResult::scene);
        reflectStruct<GameSettingsParams>("editor.GameSettingsParams", 1, structs)
            .field("restoreDefaults", &GameSettingsParams::restoreDefaults)
            .field("windowMode", &GameSettingsParams::windowMode)
            .field("width", &GameSettingsParams::width, {.min = 1.0, .max = 16384.0})
            .field("height", &GameSettingsParams::height, {.min = 1.0, .max = 16384.0})
            .field("vsync", &GameSettingsParams::vsync)
            .field("frameLimit", &GameSettingsParams::frameLimit, {.min = 0.0, .max = 1000.0})
            .field("renderScale", &GameSettingsParams::renderScale, {.min = 0.25, .max = 2.0})
            .field("quality", &GameSettingsParams::quality)
            .field("depthOfField", &GameSettingsParams::depthOfField)
            .field("motionBlur", &GameSettingsParams::motionBlur)
            .field("masterVolume", &GameSettingsParams::masterVolume, {.min = 0.0, .max = 2.0})
            .field("sfxVolume", &GameSettingsParams::sfxVolume, {.min = 0.0, .max = 2.0})
            .field("musicVolume", &GameSettingsParams::musicVolume, {.min = 0.0, .max = 2.0})
            .field("ambienceVolume", &GameSettingsParams::ambienceVolume, {.min = 0.0, .max = 2.0})
            .field("dialogueVolume", &GameSettingsParams::dialogueVolume, {.min = 0.0, .max = 2.0})
            .field("uiVolume", &GameSettingsParams::uiVolume, {.min = 0.0, .max = 2.0});
        reflectStruct<GameSettingsResult>("editor.GameSettingsResult", 1, structs)
            .field("windowMode", &GameSettingsResult::windowMode)
            .field("width", &GameSettingsResult::width)
            .field("height", &GameSettingsResult::height)
            .field("vsync", &GameSettingsResult::vsync)
            .field("frameLimit", &GameSettingsResult::frameLimit)
            .field("renderScale", &GameSettingsResult::renderScale)
            .field("quality", &GameSettingsResult::quality)
            .field("depthOfField", &GameSettingsResult::depthOfField)
            .field("motionBlur", &GameSettingsResult::motionBlur)
            .field("masterVolume", &GameSettingsResult::masterVolume)
            .field("sfxVolume", &GameSettingsResult::sfxVolume)
            .field("musicVolume", &GameSettingsResult::musicVolume)
            .field("ambienceVolume", &GameSettingsResult::ambienceVolume)
            .field("dialogueVolume", &GameSettingsResult::dialogueVolume)
            .field("uiVolume", &GameSettingsResult::uiVolume)
            .field("changed", &GameSettingsResult::changed);
        reflectPreferences(structs);
    });
}

void registerCoreCommands(CommandRegistry& registry)
{
    reflectCoreCommandTypes(ComponentRegistry::instance().structs());
    detail::registerEditorCommands(registry);
    detail::registerProjectCommands(registry);
    detail::registerSceneCommands(registry);
    detail::registerEntityCommands(registry);
    detail::registerComponentCommands(registry);
    detail::registerHierarchyCommands(registry);
    detail::registerTransformCommands(registry);
    detail::registerGizmoCommands(registry);
    detail::registerSelectionCommands(registry);
    detail::registerViewCommands(registry);
    detail::registerViewportCommands(registry);
    detail::registerHistoryCommands(registry);
    detail::registerTransactionCommands(registry);
    detail::registerClipboardCommands(registry);
    detail::registerAssetCommands(registry);
    detail::registerMaterialCommands(registry);
    detail::registerPrefabCommands(registry);
    detail::registerLogCommands(registry);
    detail::registerProfilerCommands(registry);
    detail::registerSettingsCommands(registry);
    detail::registerUiCommands(registry);
    detail::registerPlayCommands(registry);
    detail::registerParticleCommands(registry);
    detail::registerGameUiCommands(registry);
    detail::registerInputCommands(registry);
    detail::registerGamepadCommands(registry);
    detail::registerSavesCommands(registry);
    detail::registerModuleCommands(registry);
    detail::registerNavCommands(registry);
    detail::registerCameraCommands(registry);
    detail::registerDecalCommands(registry);
    detail::registerProbeCommands(registry);
    detail::registerGameCommands(registry);
    detail::registerAiCommands(registry);
    detail::registerAnimationCommands(registry);
    detail::registerExportCommands(registry);
    detail::registerToolCommands(registry);
}

namespace detail
{

std::string localized(text::Localization& localization, text::TextKey key)
{
    std::string out;
    text::TextOutput output(out);
    if (!localization.message(key).format({}, localization.context(), output))
    {
        return std::string(key.english());
    }
    return out;
}

Expected<JsonDocument, CommandError> parseParam(const JsonText& value, std::string_view pointer)
{
    Expected<JsonDocument, JsonError> parsed = JsonDocument::parse(value.text);
    if (!parsed)
    {
        return unexpected(CommandError::invalid(std::string(pointer), "must be valid JSON"));
    }
    return std::move(parsed).value();
}

Expected<void, CommandError> requireProject(CommandContext& context)
{
    if (context.editor().project() == nullptr)
    {
        return unexpected(CommandError::make(ErrorKind::PreconditionFailed, "no project is open"));
    }
    return {};
}

bool globMatch(std::string_view pattern, std::string_view text) noexcept
{
    usize p = 0;
    usize t = 0;
    usize star = std::string_view::npos;
    usize resume = 0;
    while (t < text.size())
    {
        if (p < pattern.size() && (pattern[p] == '?' || pattern[p] == text[t]))
        {
            ++p;
            ++t;
        }
        else if (p < pattern.size() && pattern[p] == '*')
        {
            star = p++;
            resume = t;
        }
        else if (star != std::string_view::npos)
        {
            p = star + 1;
            t = ++resume;
        }
        else
        {
            return false;
        }
    }
    while (p < pattern.size() && pattern[p] == '*')
    {
        ++p;
    }
    return p == pattern.size();
}

std::string joinPath(std::string_view directory, std::string_view name)
{
    std::string out(directory);
    if (!out.ends_with('/'))
    {
        out += '/';
    }
    out += name;
    return out;
}

Expected<std::vector<Entity>, CommandError> resolveEntityList(CommandContext& context,
                                                              const std::vector<std::string>& references)
{
    std::vector<Entity> entities;
    if (Expected<void, CommandError> resolved = context.entities(references, "/entities", entities);
        !resolved)
    {
        return unexpected(std::move(resolved).error());
    }
    if (entities.empty())
    {
        return unexpected(CommandError::invalid("/entities", "must name at least one entity"));
    }
    return entities;
}

Expected<std::string, CommandError> writeReflected(const TypeReflection& type, const void* value,
                                                   const EntityResolver* entities)
{
    JsonMutDocument doc;
    Expected<JsonMutValue, ValueError> written = writeValue(doc, type, value, {.entities = entities});
    if (!written)
    {
        return unexpected(CommandError::make(ErrorKind::Internal, "cannot write " + std::string(type.name) +
                                                                      ": " + written.error().message));
    }
    doc.setRoot(*written);
    std::string text;
    if (!doc.write(text, JsonWriteOptions{.pretty = false}))
    {
        return unexpected(CommandError::make(ErrorKind::Internal, "cannot write " + std::string(type.name)));
    }
    return text;
}

SceneInfoResult sceneInfo(EditorContext& editor)
{
    SceneInfoResult info;
    info.path = editor.document().path();
    info.name = std::string(editor.document().displayName());
    info.revision = editor.revision();
    info.dirty = editor.dirty();
    info.entities = editor.world().aliveCount();
    std::vector<Entity> roots;
    editor.entities().children(Entity{}, roots);
    info.roots = static_cast<u32>(roots.size());
    if (const Expected<std::string, CommandError> json = editor.sceneJson())
    {
        info.hash = std::format("{:016x}", xxhash64(std::as_bytes(std::span(json->data(), json->size()))));
    }
    return info;
}

} // namespace detail
} // namespace illusion::editor
