# illusion::editor_core — the headless editor core: projects, the edited scene, typed commands, transactions,
# undo, the change and crash journals (ADR 0036). No GPU, Dear ImGui or sockets.

illusion_add_editor_library(illusion_editor_core STATIC
    src/Arrange.cpp
    src/AssetCatalog.cpp
    src/ChangeJournal.cpp
    src/CommandError.cpp
    src/CommandRegistry.cpp
    src/CrashJournal.cpp
    src/EditorContext.cpp
    src/EditorNavigation.cpp
    src/EntityIndex.cpp
    src/Export.cpp
    src/ExportTools.cpp
    src/ExternalTools.cpp
    src/Gizmo.cpp
    src/JsonSchema.cpp
    src/ModuleBuild.cpp
    src/Operation.cpp
    src/Preferences.cpp
    src/Project.cpp
    src/ReferenceIndex.cpp
    src/Selection.cpp
    src/SettingsCatalog.cpp
    src/Snap.cpp
    src/ThumbnailCache.cpp
    src/ToolProcess.cpp
    src/UiActions.cpp
    src/UiPlacementEdit.cpp
    src/UndoStack.cpp
    src/ViewCube.cpp
    src/ViewState.cpp
    src/ViewportHost.cpp
    src/WorldEditor.cpp
    src/commands/AiCommands.cpp
    src/commands/AnimationCommands.cpp
    src/commands/AssetCommands.cpp
    src/commands/CameraCommands.cpp
    src/commands/ClipboardCommands.cpp
    src/commands/ComponentCommands.cpp
    src/commands/CoreCommands.cpp
    src/commands/DecalCommands.cpp
    src/commands/GameCommands.cpp
    src/commands/EditorCommands.cpp
    src/commands/EntityCommands.cpp
    src/commands/ExportCommands.cpp
    src/commands/GameUiCommands.cpp
    src/commands/GamepadCommands.cpp
    src/commands/GizmoCommands.cpp
    src/commands/HierarchyCommands.cpp
    src/commands/HistoryCommands.cpp
    src/commands/InputCommands.cpp
    src/commands/LogCommands.cpp
    src/commands/MaterialCommands.cpp
    src/commands/ModuleCommands.cpp
    src/commands/NavCommands.cpp
    src/commands/ParticleCommands.cpp
    src/commands/PlayCommands.cpp
    src/commands/PrefabCommands.cpp
    src/commands/ProbeCommands.cpp
    src/commands/ProfilerCommands.cpp
    src/commands/ProjectCommands.cpp
    src/commands/SavesCommands.cpp
    src/commands/SceneCommands.cpp
    src/commands/SelectionCommands.cpp
    src/commands/SettingsCommands.cpp
    src/commands/TransactionCommands.cpp
    src/commands/ToolCommands.cpp
    src/commands/TransformCommands.cpp
    src/commands/UiCommands.cpp
    src/commands/ViewCommands.cpp
    src/commands/ViewportCommands.cpp)
add_library(illusion::editor_core ALIAS illusion_editor_core)

target_include_directories(illusion_editor_core PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)
target_link_libraries(illusion_editor_core PUBLIC
    illusion::core illusion::platform illusion::text illusion::particles illusion::nav illusion::ai illusion::animation illusion::camera illusion::render_api illusion::runtime_api illusion::ui illusion::save_api
    illusion::editor_strings
    PRIVATE illusion::assets illusion::input illusion::physics)

illusion_configure_target(illusion_editor_core)
