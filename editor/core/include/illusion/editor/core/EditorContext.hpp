#pragma once

/// @file
/// The headless editor core: the project, the edited World and scene, the selection, the command registry,
/// transactions, undo, the change and crash journals, and autosave.

#include <illusion/core/Assert.hpp>
#include <illusion/core/Expected.hpp>
#include <illusion/core/FrameProfiler.hpp>
#include <illusion/core/TypeName.hpp>
#include <illusion/ecs/EntityGuid.hpp>
#include <illusion/ecs/Prefab.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/editor/core/AssetCatalog.hpp>
#include <illusion/editor/core/ChangeJournal.hpp>
#include <illusion/editor/core/CommandRegistry.hpp>
#include <illusion/editor/core/CrashJournal.hpp>
#include <illusion/editor/core/EditorNavigation.hpp>
#include <illusion/editor/core/EntityIndex.hpp>
#include <illusion/editor/core/GamepadHost.hpp>
#include <illusion/editor/core/Gizmo.hpp>
#include <illusion/editor/core/ImageHost.hpp>
#include <illusion/editor/core/PhysicsQueryHost.hpp>
#include <illusion/editor/core/PlayHost.hpp>
#include <illusion/editor/core/Preferences.hpp>
#include <illusion/editor/core/ProbeHost.hpp>
#include <illusion/editor/core/Project.hpp>
#include <illusion/editor/core/ReferenceIndex.hpp>
#include <illusion/editor/core/SceneDocument.hpp>
#include <illusion/editor/core/Selection.hpp>
#include <illusion/editor/core/SettingsCatalog.hpp>
#include <illusion/editor/core/ThumbnailCache.hpp>
#include <illusion/editor/core/ThumbnailHost.hpp>
#include <illusion/editor/core/UiHost.hpp>
#include <illusion/editor/core/UndoStack.hpp>
#include <illusion/editor/core/ViewState.hpp>
#include <illusion/editor/core/ViewportHost.hpp>
#include <illusion/editor/core/WorldEditor.hpp>
#include <illusion/particles/ParticleWorld.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/platform/FileWatcher.hpp>
#include <illusion/text/Localization.hpp>

#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace illusion
{
class ShaderLoader;
class LogRingSink;
} // namespace illusion

namespace illusion::editor
{

class EditorContext;

/// Settings of an EditorContext.
struct EditorContextOptions
{
    /// Seeds entity ids and the session id; 0 picks a random seed. Tests and `--deterministic` set it.
    u64 seed = 0;
    usize undoBudget = kDefaultUndoBudget; ///< Memory budget of the undo history.
    f64 autosaveInterval = 60.0;           ///< Seconds between autosaves of a dirty scene (0: never).
    u32 autosaveCopies = 3;                ///< Autosave files kept per scene (rotating).
    bool crashJournal = true;              ///< Write `.illusion/journal/<session>.jsonl` in projects.
    usize logCapacity = 1024;              ///< Log messages kept for `log.read` (0: none are kept).
    /// How the project's `assets/` directory is watched for changes made outside the editor.
    FileWatchBackend assetWatching = FileWatchBackend::Native;
    f64 assetPollInterval =
        0.25; ///< Seconds between checks for asset changes in endFrame() (0: every frame).
    bool registerCoreCommands = true; ///< Register the core command modules (registerCoreCommands()).
    /// Directory in which `project.create` and `project.open` may create and open projects (empty: those
    /// commands are unsupported). Agents name projects relative to it, so they cannot reach other files.
    std::filesystem::path workspace{};
    /// Project templates, one directory each (empty: `editor-data/templates` next to the executable).
    std::filesystem::path templates{};
    /// The MCP bridge that `project.create` names in the new project's `.mcp.json` (empty: `illusion_mcp`,
    /// found through `PATH`). The editor passes the absolute path of the `illusion_mcp` next to it.
    std::filesystem::path mcpServer{};
    /// Per-user directory of the preferences (`preferences.json`) and saved layouts (empty: preferences are
    /// kept in memory only, as in tests and deterministic runs). The editor passes
    /// `userDataDirectory("illusion", "editor")`.
    std::filesystem::path userDirectory{};
    /// Toolchain description of the module SDK that `module.build` compiles project modules with
    /// (`<build>/sdk/<Config>/illusion-sdk.json`, ADR 0043; empty: module builds are unsupported).
    std::filesystem::path moduleSdk{};
};

/// Which World a command acts on while a play session runs (ADR 0042).
enum class WorldTarget : u8
{
    Default, ///< The play World for CommandMode::Any commands while playing; otherwise the edit World.
    Edit,    ///< The edit World, also while playing (params `"world": "edit"`).
    Play,    ///< The play World; fails when not playing (params `"world": "play"`).
};

/// How a command is run.
struct CommandOptions
{
    bool dryRun = false;                 ///< Validate and report the footprint without applying.
    std::string_view origin = "ui";      ///< Who runs it: "ui", "shortcut", "inspector", "rpc:<client>", ...
    std::string_view mergeKey{};         ///< Continuous edits with the same key become one undo step.
    std::optional<u64> expectRevision{}; ///< Fail with Conflict unless the scene is at this revision.
    std::string_view label{};            ///< Undo label (default: the command's English title).
    /// Idempotency key of an RPC client: the RPC server answers a repeated token with the first result.
    /// EditorContext only validates it.
    std::string_view clientToken{};
    /// Who owns transactions begun by this call: an RPC connection id, or 0 for the editor itself. While a
    /// transaction is open, only its caller may run undoable commands.
    u64 caller = 0;
    const CommandGate* gate = nullptr;        ///< Decides which commands may run (nullptr: all).
    WorldTarget world = WorldTarget::Default; ///< The World it acts on while playing.
};

/// Facts about the last command, returned in the `_editor` member of JSON results.
struct CommandReport
{
    u64 revision = 0;                  ///< Scene revision after the command.
    u64 transaction = 0;               ///< Id of its undo step (0 if it made none).
    bool dryRun = false;               ///< Nothing was applied.
    u32 operations = 0;                ///< Number of primitive operations (also for dry runs).
    std::vector<std::string> warnings; ///< Remarks, e.g. skipped Components or missing assets.
};

/// What a command handler gets: the editor, validated access to entities, and its options.
class CommandContext
{
public:
    /// A context for one command run by @p editor, on its play World if @p playWorld (the editor decides
    /// with the command's mode and CommandOptions::world).
    CommandContext(EditorContext& editor, const CommandOptions& options, CommandReport& report,
                   bool playWorld = false) noexcept
        : m_editor(&editor)
        , m_options(&options)
        , m_report(&report)
        , m_playWorld(playWorld)
    {
    }

    /// The editor.
    [[nodiscard]] EditorContext& editor() noexcept { return *m_editor; }

    /// The edits of the open transaction; on the play World they are applied but never undoable.
    [[nodiscard]] WorldEditor& edit() noexcept;

    /// The World the command acts on: the edit World, or the play World while playing (read it; change it
    /// only through edit()).
    [[nodiscard]] World& world() noexcept;

    /// The entities of world() by id, path and name.
    [[nodiscard]] EntityIndex& index();

    /// True if the command acts on the play World.
    [[nodiscard]] bool onPlayWorld() const noexcept { return m_playWorld; }

    /// True for a dry run. Undoable commands need not check it (their transaction is rolled back); other
    /// commands that change state must validate and return without changing anything.
    [[nodiscard]] bool dryRun() const noexcept { return m_options->dryRun; }

    /// The origin of the call, e.g. "ui".
    [[nodiscard]] std::string_view origin() const noexcept { return m_options->origin; }

    /// The options of the call.
    [[nodiscard]] const CommandOptions& options() const noexcept { return *m_options; }

    /// The report that becomes the `_editor` member of the result.
    [[nodiscard]] CommandReport& report() noexcept { return *m_report; }

    /// Resolves an entity reference at JSON Pointer @p pointer of the params.
    [[nodiscard]] Expected<Entity, CommandError> entity(std::string_view reference, std::string_view pointer);

    /// Resolves a list of entity references (`$selection` expands to every selected entity).
    [[nodiscard]] Expected<void, CommandError> entities(std::span<const std::string> references,
                                                        std::string_view pointer, std::vector<Entity>& out);

    /// Id, name and path of @p entity.
    [[nodiscard]] EntitySummary summary(Entity entity);

    /// The reflected Component named @p name (stable name), with suggestions if there is none.
    [[nodiscard]] Expected<ComponentId, CommandError> componentType(std::string_view name,
                                                                    std::string_view pointer) const;

    /// Adds a warning to the result.
    void warn(std::string message) { m_report->warnings.push_back(std::move(message)); }

private:
    EditorContext* m_editor;
    const CommandOptions* m_options;
    CommandReport* m_report;
    bool m_playWorld = false;
};

/// The open transaction of an EditorContext (see EditorContext::beginTransaction()).
struct TransactionInfo
{
    std::string label;    ///< Label of the undo step it becomes.
    std::string origin;   ///< Origin of the call that began it, e.g. "rpc:agent".
    u64 caller = 0;       ///< CommandOptions::caller that owns it.
    u32 commands = 0;     ///< Commands that changed something in it.
    usize operations = 0; ///< Primitive operations applied in it.
    /// Begun by a dry run (CommandOptions::dryRun): its changes keep the revision, are not announced or
    /// journaled, and it can only be cancelled.
    bool trial = false;
};

/// An async command started by EditorContext::startJson(). Advance it once per frame on the editor's thread
/// with update() until it returns a result or an error; destroy it earlier to cancel the command. The
/// EditorContext must outlive it.
class RunningCommand : NonCopyable
{
public:
    /// Cancels the command if it has not finished.
    ~RunningCommand();

    /// Advances the command by one frame. Returns its result (compact JSON with an `_editor` member) once it
    /// finished, std::nullopt while it runs, or the error that ended it. Do not call it again after a result
    /// or an error, nor from inside a command.
    [[nodiscard]] Expected<std::optional<std::string>, CommandError> update();

    /// Its progress after the last update().
    [[nodiscard]] const CommandProgress& progress() const noexcept;

    /// The command.
    [[nodiscard]] const CommandDescriptor& command() const noexcept;

    /// Frames it has been advanced.
    [[nodiscard]] u32 frames() const noexcept;

private:
    friend class EditorContext;
    struct State;

    explicit RunningCommand(std::unique_ptr<State> state) noexcept;

    std::unique_ptr<State> m_state;
};

/// What EditorContext::recover() did.
struct RecoveryResult
{
    std::string journal; ///< The journal file that was replayed.
    std::string scene;   ///< Scene it started from ("" for a new scene).
    u32 operations = 0;  ///< Operations applied.
};

/// The editor without a window: everything humans and agents change goes through its commands.
///
/// It owns a VirtualFileSystem (with the project mounts once a project is open), one World holding the
/// open scene and its settings, the EntityIndex, the Selection, the UndoStack, the journals, the clipboard,
/// the settings types, the asset reference index and a ring of recent log messages. Commands run on the
/// thread that owns the context, at the command point of the frame, never while a Query iterates. After
/// every change the world-space Transforms of children and the Inactive tags are derived again
/// (EntityIndex::updateTransforms()).
class EditorContext : NonCopyable
{
public:
    /// An editor with no project and an empty, untitled scene.
    explicit EditorContext(const EditorContextOptions& options = {});

    /// Closes the crash journal cleanly (deleting it) and the project.
    ~EditorContext();

    /// Opens the project in @p root: mounts it, starts the crash journal and opens the startup scene if
    /// it has one. Unsaved changes are discarded; journals of crashed sessions are kept for recover().
    [[nodiscard]] Expected<void, CommandError> openProject(const std::filesystem::path& root);

    /// The options the editor was created with.
    [[nodiscard]] const EditorContextOptions& options() const noexcept { return m_options; }

    /// The open project, or nullptr.
    [[nodiscard]] const Project* project() const noexcept { return m_project ? &*m_project : nullptr; }

    /// The file system with the project mounts.
    [[nodiscard]] VirtualFileSystem& files() noexcept { return m_files; }

    /// The edited World.
    [[nodiscard]] World& world() noexcept { return m_world; }

    /// The navigation of the edit World, created (and started loading the scene's navmeshes) on first use.
    [[nodiscard]] EditorNavigation& navigation();

    /// The navigation of the edit World, or null before navigation() was first called.
    [[nodiscard]] EditorNavigation* findNavigation() noexcept { return m_navigation.get(); }

    /// Entities by id, path and name.
    [[nodiscard]] EntityIndex& entities() noexcept { return m_index; }

    /// The selection.
    [[nodiscard]] Selection& selection() noexcept { return m_selection; }

    /// The Selection::version() an agent's command (an origin starting with "rpc:") left the selection at
    /// when it last changed it, 0 if no agent has. Equal to the current version while nobody else changed
    /// the selection since (the Scene view follows the agent then).
    [[nodiscard]] u64 agentSelectionVersion() const noexcept { return m_agentSelection; }

    /// The open scene.
    [[nodiscard]] const SceneDocument& document() const noexcept { return m_document; }

    /// The undo history.
    [[nodiscard]] const UndoStack& history() const noexcept { return m_history; }

    /// Changes by revision.
    [[nodiscard]] const ChangeJournal& changes() const noexcept { return m_changes; }

    /// Editor events (delivered by endFrame()).
    [[nodiscard]] EventHub& events() noexcept { return m_events; }

    /// The commands.
    [[nodiscard]] CommandRegistry& commands() noexcept { return m_commands; }

    /// The edits of the World (use it only inside commands, through CommandContext::edit()).
    [[nodiscard]] WorldEditor& editor() noexcept { return m_editor; }

    /// The editor's localization (titles of commands, messages for the UI).
    [[nodiscard]] text::Localization& localization() noexcept { return m_localization; }

    /// Makes entity ids (seeded by EditorContextOptions::seed).
    [[nodiscard]] GuidGenerator& guids() noexcept { return m_guids; }

    /// The settings of the open scene (the "settings" section of its file), sorted by type.
    [[nodiscard]] std::span<const PreservedValue> sceneSettings() const noexcept
    {
        return m_editor.settings();
    }

    /// The settings types the settings commands accept.
    [[nodiscard]] SettingsCatalog& settings() noexcept { return m_settings; }

    /// The asset references of the project's scene and material files, brought up to date first (empty
    /// without a project).
    [[nodiscard]] const ReferenceIndex& references();

    /// The catalog of the project's assets, brought up to date first (empty without a project). Changes
    /// found here or by endFrame() are posted as the `asset.changed` event by endFrame().
    [[nodiscard]] const AssetCatalog& assets();

    /// The catalog as last brought up to date (by assets() or endFrame()), without scanning. The UI reads
    /// it every frame; watch version() to know when to rebuild what it shows.
    [[nodiscard]] const AssetCatalog& assetCatalog() const noexcept { return m_assets; }

    /// The loader that builds the project's material shaders (`.shader`) on a background thread (ADR 0063).
    /// It compiles with the `slangc` of the module SDK's toolchain (EditorContextOptions::moduleSdk) and
    /// loads from the import cache without one. endFrame() asks it to build every `.shader` file that
    /// changed; viewports hand it to their RenderAssetCache, so that edits swap in without a frame waiting,
    /// and `material.compile` and `material.validate` report its builds.
    [[nodiscard]] ShaderLoader& shaders() noexcept { return *m_shaders; }

    /// Asks for @p path (an asset file) to be imported again even if neither it nor its import settings
    /// changed: the next endFrame() posts it in the `reimported` list of `asset.changed`, which viewports
    /// answer with AssetReloadMode::Reimport.
    void requestReimport(std::string path);

    /// The backend watching the project's `assets/` directory (Polling without a project).
    [[nodiscard]] FileWatchBackend assetWatchBackend() const noexcept { return m_assetWatcher.backend(); }

    /// The editor's clipboard: scene v2 JSON of copied entities ("" when empty).
    [[nodiscard]] const std::string& clipboard() const noexcept { return m_clipboard; }

    /// Replaces the clipboard.
    void setClipboard(std::string text) noexcept { m_clipboard = std::move(text); }

    /// The copied Component of `component.copy`: its stable type name ("" when empty) and its value as
    /// compact JSON (entity fields as ids).
    struct ComponentClipboard
    {
        std::string type;  ///< Stable name of the copied type ("" when nothing was copied).
        std::string value; ///< The value as compact JSON.
    };

    /// The copied Component (see `component.copy` and `component.paste`).
    [[nodiscard]] const ComponentClipboard& componentClipboard() const noexcept
    {
        return m_componentClipboard;
    }

    /// Replaces the copied Component.
    void setComponentClipboard(ComponentClipboard value) noexcept { m_componentClipboard = std::move(value); }

    /// The user's view state: hidden and locked entities (cleared when the scene is replaced).
    [[nodiscard]] ViewState& view() noexcept { return m_view; }

    /// The gizmo settings of the Scene viewports (`gizmo.*`; not saved, not undoable).
    [[nodiscard]] const GizmoSettings& gizmo() const noexcept { return m_gizmo; }

    /// Replaces the gizmo settings (the `gizmo.*` commands validate them).
    void setGizmo(const GizmoSettings& settings) noexcept { m_gizmo = settings; }

    /// The user's preferences (loaded from EditorContextOptions::userDirectory).
    [[nodiscard]] const Preferences& preferences() const noexcept { return m_preferences; }

    /// Validates @p preferences, applies the autosave settings and saves them to the user directory.
    /// preferencesVersion() increases when anything changed; the UI applies theme, language and keymap then.
    [[nodiscard]] Expected<void, CommandError> setPreferences(Preferences preferences);

    /// Increases whenever the preferences change.
    [[nodiscard]] u64 preferencesVersion() const noexcept { return m_preferencesVersion; }

    /// The user interface the `ui.*` commands drive, or nullptr (headless without a GPU).
    [[nodiscard]] UiHost* ui() const noexcept { return m_ui; }

    /// Sets the user interface (nullptr when it goes away). It must outlive its registration.
    void setUi(UiHost* ui) noexcept { m_ui = ui; }

    /// The viewports the `viewport.*` commands and the Scene panel use, or nullptr (without a GPU).
    [[nodiscard]] ViewportHost* viewports() const noexcept { return m_viewports; }

    /// Sets the viewports (nullptr when they go away). They must outlive their registration.
    void setViewports(ViewportHost* viewports) noexcept { m_viewports = viewports; }

    /// The renderer of `asset.thumbnail`, or nullptr (without a GPU).
    [[nodiscard]] ThumbnailHost* thumbnailHost() const noexcept { return m_thumbnailHost; }

    /// Sets the thumbnail renderer (nullptr when it goes away). It must outlive its registration.
    void setThumbnailHost(ThumbnailHost* host) noexcept { m_thumbnailHost = host; }

    /// The probe renderer of `probe.bake` and `probe.refresh`, or nullptr (without a GPU).
    [[nodiscard]] ProbeHost* probeHost() const noexcept { return m_probeHost; }

    /// Sets the probe renderer (nullptr when it goes away). It must outlive its registration.
    void setProbeHost(ProbeHost* host) noexcept { m_probeHost = host; }

    /// The images of asset thumbnails the UI shows, or nullptr (without a GPU).
    [[nodiscard]] ImageHost* imageHost() const noexcept { return m_imageHost; }

    /// Sets the image host (nullptr when it goes away). It must outlive its registration.
    void setImageHost(ImageHost* host) noexcept { m_imageHost = host; }

    /// The thumbnails of the open project's assets (closed without a project). Changes posted as
    /// `asset.changed` remove the thumbnails of the changed assets and of the assets that refer to them.
    [[nodiscard]] ThumbnailCache& thumbnails() noexcept { return m_thumbnails; }

    /// The game runtime the play and module commands use, or nullptr.
    [[nodiscard]] PlayHost* play() const noexcept { return m_play; }

    /// Sets the game runtime (nullptr when it goes away). It must outlive its registration.
    void setPlay(PlayHost* play) noexcept { m_play = play; }

    /// The gamepads the `gamepad.*` commands and the Gamepad Tester use, or nullptr.
    [[nodiscard]] GamepadHost* gamepads() const noexcept { return m_gamepads; }

    /// Sets the gamepads (nullptr when they go away). They must outlive their registration.
    void setGamepads(GamepadHost* gamepads) noexcept { m_gamepads = gamepads; }

    /// The physics queries of `transform.drop_to_ground` onto colliders, or nullptr.
    [[nodiscard]] PhysicsQueryHost* physicsQueries() const noexcept { return m_physicsQueries; }

    /// Sets the physics queries (nullptr when they go away). They must outlive their registration.
    void setPhysicsQueries(PhysicsQueryHost* queries) noexcept { m_physicsQueries = queries; }

    /// Marks a module build as running; false if one runs already (`module.build` builds one at a time).
    [[nodiscard]] bool beginModuleBuild() noexcept { return !std::exchange(m_moduleBuildRunning, true); }

    /// Marks the running module build as finished.
    void endModuleBuild() noexcept { m_moduleBuildRunning = false; }

    /// Makes @p world the play World: while it is attached, CommandMode::Any commands act on it (unless they
    /// ask for the edit World), with their own entity index and no undo. The PlayHost calls it; @p world must
    /// stay alive until detachPlayWorld(). Asserts if a play World is attached already.
    void attachPlayWorld(World& world);

    /// Forgets the play World. Does nothing when none is attached.
    void detachPlayWorld() noexcept;

    /// True while a play World is attached.
    [[nodiscard]] bool playing() const noexcept { return m_playWorld != nullptr; }

    /// Play Worlds attached so far: changes with every new play session, so views that keep state per play
    /// World (resolvers, caches) know when to start over even if a new World reuses an old address.
    [[nodiscard]] u64 playSessions() const noexcept { return m_playSessions; }

    /// The play World, or nullptr when not playing.
    [[nodiscard]] World* playWorld() noexcept;

    /// The entities of the play World, or nullptr when not playing. Rebuilt first if the World advanced
    /// since the last call (playWorldAdvanced()).
    [[nodiscard]] EntityIndex* playEntities();

    /// Tells the editor that the play World advanced (game code and physics may have created, destroyed or
    /// renamed entities), so its entity index is rebuilt before the next command uses it. The PlayHost calls
    /// it after every update.
    void playWorldAdvanced() noexcept;

    /// The WorldEditor of the play World, or nullptr when not playing. Read through it (capture()); commands
    /// change the play World through CommandContext::edit().
    [[nodiscard]] WorldEditor* playEditor() noexcept;

    /// Recent log messages of the process (nullptr if EditorContextOptions::logCapacity is 0).
    [[nodiscard]] const LogRingSink* log() const noexcept { return m_log.get(); }

    /// The CPU profiler of the editor's frames (`profiler.get`). The frame loop begins and ends its frames
    /// and opens a scope per phase; panels add nested scopes. Use on the editor's thread.
    [[nodiscard]] FrameProfiler& profiler() noexcept { return m_profiler; }
    /// @copydoc profiler()
    [[nodiscard]] const FrameProfiler& profiler() const noexcept { return m_profiler; }

    /// Sequence of the last log message hidden by clearLog() (`log.read` returns newer ones).
    [[nodiscard]] u64 logCleared() const noexcept { return m_logCleared; }

    /// Hides the log messages written so far from `log.read`.
    void clearLog();

    /// The session id: 16 hex digits, also the crash journal's file name.
    [[nodiscard]] const std::string& session() const noexcept { return m_session; }

    /// The scene revision: increases with every change of the scene (commits, undos and redos).
    [[nodiscard]] u64 revision() const noexcept { return m_changes.revision(); }

    /// True if the scene has changes that are not saved.
    [[nodiscard]] bool dirty() const noexcept
    {
        return !m_transactionOperations.empty() || m_document.dirty(m_history.stateId());
    }

    /// Replaces the scene with an empty, untitled one.
    void newScene();

    /// Replaces the scene with the scene file at @p path; @p warnings receives missing assets and skipped
    /// data (may be null).
    [[nodiscard]] Expected<void, CommandError> openScene(std::string_view path,
                                                         std::vector<std::string>* warnings = nullptr);

    /// Saves the scene to @p path, or to its own path when @p path is empty. Returns the number of entities.
    [[nodiscard]] Expected<u32, CommandError> saveScene(std::string_view path = {});

    /// The scene as scene v2 JSON (in hierarchy order). PrefabSaveMode::Expanded gives an exact snapshot that
    /// does not read prefab files (for Play mode).
    [[nodiscard]] Expected<std::string, CommandError>
    sceneJson(PrefabSaveMode prefabs = PrefabSaveMode::Records) const;

    /// Reads prefab files through the project's files, for loading and saving scenes with prefab instances
    /// (SceneLoadOptions::prefabs, SceneSaveOptions::prefabs). Valid while this context lives.
    [[nodiscard]] PrefabSource prefabSource() const;

    /// Like prefabSource(), and remembers each text read as the one the open scene's instances were made
    /// from: when the file changes, `prefab.refresh` compares the instances with it to keep their overrides.
    /// Use it to create instances in the edited World.
    [[nodiscard]] PrefabSource trackedPrefabSource();

    /// The prefab texts remembered by trackedPrefabSource() and trackPrefab(), by path.
    [[nodiscard]] const std::map<std::string, std::string, std::less<>>& trackedPrefabs() const noexcept
    {
        return m_trackedPrefabs;
    }

    /// Remembers @p text as the prefab file @p path's, after the editor wrote it and updated the instances.
    void trackPrefab(std::string_view path, std::string text);

    /// The scene files that `prefab.close` returns to, outermost first (empty outside prefab edit mode; ""
    /// for a scene that had no file).
    [[nodiscard]] std::span<const std::string> prefabEditStack() const noexcept { return m_prefabEditStack; }

    /// Replaces the prefab edit stack (see prefabEditStack()).
    void setPrefabEditStack(std::vector<std::string> stack) { m_prefabEditStack = std::move(stack); }

    /// Runs command @p name with typed params; the Result type must be the command's.
    template <class R, class P>
    [[nodiscard]] Expected<R, CommandError> execute(std::string_view name, const P& params,
                                                    const CommandOptions& options = {},
                                                    CommandReport* report = nullptr)
    {
        const CommandDescriptor* descriptor = m_commands.find(name);
        if (descriptor == nullptr)
        {
            return unexpected(unknownCommand(name));
        }
        ILL_ASSERT(descriptor->paramsType == typeHash<P>() && descriptor->resultType == typeHash<R>(),
                   "execute<{}, {}>() does not match the types of command {}", typeName<R>(), typeName<P>(),
                   name);
        R result{};
        CommandReport local;
        if (Expected<void, CommandError> ran =
                run(*descriptor, &params, &result, options, report ? *report : local);
            !ran)
        {
            return unexpected(std::move(ran).error());
        }
        return result;
    }

    /// Runs command @p name with JSON params (an object, or absent for none). Returns the result as compact
    /// JSON with an `_editor` member ({revision, transaction, dryRun, operations, warnings}).
    [[nodiscard]] Expected<std::string, CommandError> executeJson(std::string_view name, JsonValue params,
                                                                  const CommandOptions& options = {});

    /// Reads JSON params for @p descriptor into @p params (a default-constructed params struct). The reserved
    /// members `dryRun`, `mergeKey`, `expectRevision` and `clientToken` go to @p options.
    [[nodiscard]] Expected<void, CommandError> readParams(const CommandDescriptor& descriptor, JsonValue json,
                                                          void* params, CommandOptions& options) const;

    /// Starts the async command @p name with JSON params (see executeJson()). It runs when the returned
    /// object is advanced (RunningCommand::update()). A dry run validates, starts no work and finishes at the
    /// first update with the default result.
    [[nodiscard]] Expected<std::unique_ptr<RunningCommand>, CommandError>
    startJson(std::string_view name, JsonValue params, const CommandOptions& options = {});

    /// Runs command @p name with JSON params from inside another command, e.g. a step of `editor.batch`.
    /// Like executeJson() otherwise; outside a command it is the same.
    [[nodiscard]] Expected<std::string, CommandError> executeStep(std::string_view name, JsonValue params,
                                                                  const CommandOptions& options);

    /// Begins a transaction owned by @p options.caller: the undoable commands of that caller then become one
    /// undo step labelled @p label, made by commitTransaction(), or are reverted by cancelTransaction(). With
    /// @p options.dryRun it is a trial (TransactionInfo::trial).
    /// While it is open, undoable commands of other callers fail with Busy and commands flagged
    /// CommandFlags::outsideTransactions fail for everyone. Fails if a transaction is open.
    [[nodiscard]] Expected<void, CommandError> beginTransaction(std::string_view label,
                                                                const CommandOptions& options);

    /// Ends the transaction of @p options.caller as one undo step. Returns the step's id (0 if nothing
    /// changed).
    [[nodiscard]] Expected<u64, CommandError> commitTransaction(const CommandOptions& options);

    /// Reverts what the transaction of @p options.caller changed (and the selection) and ends it.
    [[nodiscard]] Expected<void, CommandError> cancelTransaction(const CommandOptions& options);

    /// Cancels the open transaction if @p caller owns it (its connection closed). True if there was one.
    bool abandonTransaction(u64 caller);

    /// The open transaction, or nullptr.
    [[nodiscard]] const TransactionInfo* transaction() const noexcept
    {
        return m_transaction ? &*m_transaction : nullptr;
    }

    /// Reverts the operations of the open transaction after the first @p operations of it (a savepoint taken
    /// from TransactionInfo::operations), e.g. when an atomic `editor.batch` inside it fails.
    [[nodiscard]] Expected<void, CommandError> rollbackTransactionTo(usize operations);

    /// Undoes up to @p steps steps; returns how many were undone.
    [[nodiscard]] Expected<u32, CommandError> undo(u32 steps = 1);

    /// Undoes up to @p steps of the latest steps made by @p origin, even when steps of other origins came
    /// after them, and returns how many were undone. Fails with Conflict, changing nothing, when one of them
    /// overlaps a later step of another origin (findOverlap()).
    [[nodiscard]] Expected<u32, CommandError> undoOwn(u32 steps, std::string_view origin);

    /// The number of steps undoOwn() would undo, or its Conflict error, without changing anything.
    [[nodiscard]] Expected<u32, CommandError> checkUndoOwn(u32 steps, std::string_view origin) const;

    /// Redoes up to @p steps steps; returns how many were redone.
    [[nodiscard]] Expected<u32, CommandError> redo(u32 steps = 1);

    /// Undoes or redoes until UndoStack::position() is @p position.
    [[nodiscard]] Expected<void, CommandError> jump(usize position);

    /// Forgets the undo history; returns the number of removed steps.
    usize clearHistory();

    /// End of a frame: advances the particle preview of the edit World (not while playing), posts
    /// `commands.changed` if commands were registered since the last frame, checks
    /// for asset changes made outside the editor once the catalog was used (see assets()) and posts
    /// `asset.changed`, delivers events, flushes the crash journal and autosaves when it is time.
    void endFrame(f64 deltaSeconds);

    /// Writes an autosave copy of the scene now if a project is open, autosave is on
    /// (EditorContextOptions::autosaveInterval above 0) and the scene has unsaved changes; Play does this
    /// first, so a crash in game code loses nothing. Returns true if it wrote one.
    bool autosaveNow();

    /// Journals of other sessions in `.illusion/journal/` (crashed sessions), newest first.
    [[nodiscard]] std::vector<std::filesystem::path> leftoverJournals() const;

    /// Replays the journal @p journal (default: the newest leftover journal) as one undoable step on top of
    /// the scene it started from, then deletes it.
    [[nodiscard]] Expected<RecoveryResult, CommandError> recover(const std::filesystem::path& journal = {});

private:
    friend class CommandContext;
    friend class RunningCommand;

    [[nodiscard]] Expected<void, CommandError> run(const CommandDescriptor& descriptor, const void* params,
                                                   void* result, const CommandOptions& options,
                                                   CommandReport& report);
    [[nodiscard]] Expected<void, CommandError> admit(const CommandDescriptor& descriptor,
                                                     const CommandOptions& options) const;
    [[nodiscard]] bool routesToPlay(const CommandDescriptor& descriptor,
                                    const CommandOptions& options) const noexcept;
    [[nodiscard]] Expected<std::string, CommandError>
    executeJsonAs(const CommandDescriptor& descriptor, JsonValue params, const CommandOptions& options);
    [[nodiscard]] Expected<void, CommandError> ownTransaction(const CommandOptions& options) const;
    [[nodiscard]] Expected<void, CommandError> applyOperations(std::span<const Operation> operations,
                                                               bool forward, std::string_view label);
    [[nodiscard]] Expected<std::vector<usize>, CommandError> planUndoOwn(u32 steps,
                                                                         std::string_view origin) const;
    u64 pushStep(UndoStep step);
    void addToTransaction(std::vector<Operation> operations, std::string_view label);
    void transactionChanged(bool trial);
    [[nodiscard]] CommandError unknownCommand(std::string_view name) const;
    [[nodiscard]] Expected<bool, CommandError> loadSceneText(std::string_view json,
                                                             std::vector<std::string>* warnings);
    void commitStep(std::vector<Operation> operations, std::string_view label, const CommandOptions& options,
                    std::vector<EntityGuid> selectionBefore, CommandReport& report);
    [[nodiscard]] Expected<void, CommandError> applyStep(const UndoStep& step, bool forward);
    void sceneReplaced(std::string_view path);
    // Brings the asset catalog up to date with the watcher's changes (and, with @p full, a listing of the
    // mount) and adds what changed to m_assetNews. A quiet poll constructs no containers.
    void pollAssets(bool full);
    // Posts `asset.changed` with @p changes unless they are empty.
    void postAssetChanges(const AssetCatalogChanges& changes);
    void afterChange(bool historyChanged = true);
    void restoreSelection(std::span<const EntityGuid> guids);
    void selectionChanged(u64 before, std::string_view origin);
    bool autosave();

    EditorContextOptions m_options;
    VirtualFileSystem m_files;
    std::unique_ptr<ShaderLoader> m_shaders; // after m_files: its thread reads the files until it ends
    std::optional<Project> m_project;
    World m_world;
    ParticleWorld m_previewParticles{m_world};      // advances the edit World's emitters for the Scene view
    std::unique_ptr<EditorNavigation> m_navigation; // the edit World's navmeshes, created by navigation()
    GuidGenerator m_guids;
    std::string m_session;
    EntityIndex m_index;
    ChangeJournal m_changes;
    WorldEditor m_editor;
    Selection m_selection;
    SceneDocument m_document;
    UndoStack m_history;
    EventHub m_events;
    CommandRegistry m_commands;
    text::Localization m_localization;
    CrashJournal m_journal;
    SettingsCatalog m_settings;
    ReferenceIndex m_references;
    AssetCatalog m_assets;
    FileWatcher m_assetWatcher;
    std::vector<FileEvent> m_assetChanges;
    AssetCatalogChanges m_assetNews;           // Changes not yet posted as `asset.changed`.
    std::vector<std::string> m_assetReimports; // requestReimport() paths not yet posted.
    f64 m_assetPollTimer = 0.0;
    std::string m_clipboard;
    ComponentClipboard m_componentClipboard;
    ViewState m_view;
    GizmoSettings m_gizmo;
    Preferences m_preferences;
    u64 m_preferencesVersion = 1;
    u64 m_agentSelection = 0;
    UiHost* m_ui = nullptr;
    ViewportHost* m_viewports = nullptr;
    ThumbnailHost* m_thumbnailHost = nullptr;
    ProbeHost* m_probeHost = nullptr;
    ImageHost* m_imageHost = nullptr;
    ThumbnailCache m_thumbnails;
    PlayHost* m_play = nullptr;
    GamepadHost* m_gamepads = nullptr;
    PhysicsQueryHost* m_physicsQueries = nullptr;
    bool m_moduleBuildRunning = false;
    struct PlayWorld;
    std::unique_ptr<PlayWorld> m_playWorld;
    u64 m_playSessions = 0;
    std::shared_ptr<LogRingSink> m_log;
    FrameProfiler m_profiler;
    u64 m_logCleared = 0;
    f64 m_autosaveTimer = 0.0;
    u32 m_autosaveCounter = 0;
    u64 m_commandsRevision = 0;
    std::optional<TransactionInfo> m_transaction;
    std::map<std::string, std::string, std::less<>> m_trackedPrefabs; // see trackedPrefabSource()
    std::vector<std::string> m_prefabEditStack;                       // see prefabEditStack()
    std::vector<std::string> m_pendingPrefabRefresh; // changed tracked prefabs, refreshed by endFrame()
    std::vector<Operation> m_transactionOperations;
    std::vector<EntityGuid> m_transactionSelection;
    bool m_running = false;
    bool m_nested = false;
};

} // namespace illusion::editor
