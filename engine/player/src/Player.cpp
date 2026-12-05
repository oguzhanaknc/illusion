#include "FrameLog.hpp"
#include "PlayerSetup.hpp"
#include "PresentPass.hpp"

#include <illusion/ai/AiComponents.hpp>
#include <illusion/animation/AnimationComponents.hpp>
#include <illusion/assets/AssetReflection.hpp>
#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/assets/Image.hpp>
#include <illusion/assets/ShaderLoader.hpp>
#include <illusion/audio/AudioComponents.hpp>
#include <illusion/camera/CameraComponents.hpp>
#include <illusion/core/Assert.hpp>
#include <illusion/core/EventBus.hpp>
#include <illusion/core/FrameTimeStats.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/core/Log.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/core/Time.hpp>
#include <illusion/ecs/Prefab.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/input/CursorCapture.hpp>
#include <illusion/input/GamepadSystem.hpp>
#include <illusion/modules/ModuleHost.hpp>
#include <illusion/nav/NavComponents.hpp>
#include <illusion/particles/ParticleComponents.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/platform/Dialog.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/platform/Platform.hpp>
#include <illusion/platform/Window.hpp>
#include <illusion/player/Player.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/FrameCapture.hpp>
#include <illusion/render/ProbeRefreshService.hpp>
#include <illusion/render/RenderAssets.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneRenderer.hpp>
#include <illusion/render/Swapchain.hpp>
#include <illusion/render/UiRenderAssets.hpp>
#include <illusion/render/UiRenderer.hpp>
#include <illusion/runtime/Footsteps.hpp>
#include <illusion/runtime/GameSession.hpp>
#include <illusion/runtime/PlayerSpawn.hpp>
#include <illusion/runtime/ProjectSettings.hpp>
#include <illusion/runtime/UserSettings.hpp>
#include <illusion/runtime/UserSettingsService.hpp>
#include <illusion/save/SaveComponents.hpp>
#include <illusion/save/SaveSystem.hpp>
#include <illusion/store/StoreBackend.hpp>
#include <illusion/ui/UiWorld.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <format>
#include <fstream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#if defined(ILL_PLATFORM_WINDOWS)
#include <windows.h>
// shellapi.h needs windows.h first.
#include <shellapi.h>
#endif

namespace illusion
{
namespace
{

using detail::PlayerFailure;
using detail::PlayerOptions;
using detail::PlayerProblem;

// The 3D view is rendered into this format, as the editor's views are, then presented (PresentPass).
constexpr nvrhi::Format kViewFormat = nvrhi::Format::RGBA8_UNORM;
// The slot files of the game's saved games (ADR 0058).
constexpr std::string_view kPlayerSaveDirectory = "user:/saves";
constexpr std::string_view kPlayerBindingsFile = "user:/input/bindings.txt";

std::FILE* openForWriting(const std::filesystem::path& path)
{
#if defined(ILL_PLATFORM_WINDOWS)
    return _wfopen(path.c_str(), L"wb");
#else
    return std::fopen(path.c_str(), "wb");
#endif
}

// The arguments after the program name as UTF-8. Windows passes argv in the ANSI code page, which is not
// UTF-8 and cannot hold every path, so the UTF-16 command line is read instead.
std::vector<std::string> commandLineArguments(int argc, char** argv)
{
    std::vector<std::string> arguments;
#if defined(ILL_PLATFORM_WINDOWS)
    static_cast<void>(argc);
    static_cast<void>(argv);
    int count = 0;
    wchar_t** wide = CommandLineToArgvW(GetCommandLineW(), &count);
    for (int i = 1; wide != nullptr && i < count; ++i)
    {
        arguments.push_back(detail::pathText(std::filesystem::path(wide[i])));
    }
    LocalFree(wide);
#else
    for (int i = 1; i < argc; ++i)
    {
        arguments.emplace_back(argv[i]);
    }
#endif
    return arguments;
}

// Copies every message to `user:/player.log` while it lives.
class LogFile : NonCopyable
{
public:
    explicit LogFile(const std::filesystem::path& path)
        : m_file(openForWriting(path))
    {
        if (m_file != nullptr)
        {
            m_sink = std::make_shared<ConsoleSink>(ConsoleStreams::StderrOnly, nullptr, m_file);
            Logger::instance().addSink(m_sink);
        }
    }

    ~LogFile()
    {
        if (m_file != nullptr)
        {
            Logger::instance().removeSink(m_sink.get());
            m_sink.reset();
            std::fclose(m_file);
        }
    }

    [[nodiscard]] bool isOpen() const noexcept { return m_file != nullptr; }

private:
    std::FILE* m_file = nullptr;
    std::shared_ptr<ConsoleSink> m_sink;
};

// Logs @p failure and shows it in a message box (unless --no-dialogs); returns its exit code.
int report(const PlayerFailure& failure, std::string_view name, bool dialogs)
{
    ILL_LOG_ERROR("Player", "{}", failure.message);
    Logger::instance().flush();
    if (dialogs)
    {
        (void)showErrorDialog(name, detail::failureText(failure));
    }
    return static_cast<int>(failure.exit);
}

void reflectEngineTypes()
{
    reflectCoreComponents();
    reflectAssetStructs();
    reflectPhysicsComponents();
    reflectAudioComponents();
    reflectParticleComponents();
    registerAnimationComponents(ComponentRegistry::instance());
    registerNavComponents(ComponentRegistry::instance());
    registerAiComponents(ComponentRegistry::instance());
    registerCameraComponents(ComponentRegistry::instance());
    reflectRenderComponents();
    registerUiComponents();
    registerSaveComponents();
    registerFootstepsComponents();
    registerPlayerSpawnComponents();
    reflectRuntimeStructs();
}

// Loads the startup scene into @p world, with its EntityGuids, as Play mode copies the edit World.
Expected<void, std::string> loadStartupScene(World& world, const VirtualFileSystem& files,
                                             std::string_view path)
{
    std::string text;
    if (const FileError error = files.readText(path, text); error != FileError::None)
    {
        return unexpected(std::format("cannot read the startup scene {} ({})", path, fileErrorName(error)));
    }
    SceneLoadOptions options;
    options.prefabs = [&files](std::string_view prefab) -> std::optional<std::string> {
        std::string json;
        return files.readText(prefab, json) == FileError::None ? std::optional<std::string>(std::move(json))
                                                               : std::nullopt;
    };
    const SceneLoadResult loaded = loadScene(world, text, options);
    if (!loaded.ok())
    {
        return unexpected(std::format("cannot load the startup scene {}: {}", path, loaded.error));
    }
    ILL_LOG_INFO("Player", "loaded {} ({} entities)", path, loaded.entities.size());
    return {};
}

// The 3D view at the render scale of the back buffer's size, recreated when that size changes.
struct ViewTarget
{
    nvrhi::TextureHandle texture;
    UVec2 size{0};

    bool ensure(nvrhi::IDevice* device, UVec2 wanted)
    {
        if (texture && size == wanted)
        {
            return true;
        }
        nvrhi::TextureDesc desc;
        desc.width = wanted.x;
        desc.height = wanted.y;
        desc.format = kViewFormat;
        desc.isRenderTarget = true;
        desc.debugName = "Player view";
        desc.setClearValue(nvrhi::Color(0.0f));
        desc.enableAutomaticStateTracking(nvrhi::ResourceStates::ShaderResource);
        texture = device->createTexture(desc);
        size = texture ? wanted : UVec2(0);
        return texture != nullptr;
    }
};

UVec2 scaledSize(UVec2 size, f32 renderScale) noexcept
{
    const f32 scale = std::clamp(std::isfinite(renderScale) ? renderScale : 1.0f, 0.25f, 2.0f);
    return glm::max(UVec2(Vec2(size) * scale + 0.5f), UVec2(1));
}

f64 frameSecondsOf(const RenderSettings& render) noexcept
{
    return render.maxFramesPerSecond > 0 ? 1.0 / static_cast<f64>(render.maxFramesPerSecond) : 0.0;
}

// Applies the SettingsService change from @p previous to @p next: the window, vsync and the renderer's post
// effects here, the rest through @p settings (render scale, frame limit), which the frame loop reads.
void applySettingsChange(const UserSettings& previous, const UserSettings& next, Window& window,
                         Swapchain& swapchain, SceneRenderer& renderer, ProjectSettings& settings)
{
    if (next.windowMode != previous.windowMode || next.width != previous.width ||
        next.height != previous.height)
    {
        window.setMode(next.windowMode, UVec2(next.width, next.height));
    }
    if (next.vsync != previous.vsync)
    {
        swapchain.setVsync(next.vsync);
    }
    PostProcessSettings post = renderer.postProcessSettings();
    post.quality = postQualityOf(next.quality);
    post.depthOfField = next.depthOfField;
    post.motionBlur = next.motionBlur;
    renderer.setPostProcessSettings(post);
    applyUserSettings(next, settings);
}

// Reads @p texture back and writes it to @p path as PNG; fails saying why.
Expected<void, std::string> writeScreenshot(FrameCapture& capture, nvrhi::ITexture* texture, UVec2 size,
                                            const std::filesystem::path& path)
{
    Image image;
    image.format = ImageFormat::RGBA8Srgb;
    if (!capture.read(texture, image.data))
    {
        return unexpected(std::string("cannot read the frame back"));
    }
    image.mips.push_back(ImageMip{size.x, size.y, 0, image.data.size()});

    const std::vector<std::byte> png = encodePng(image);
    if (png.empty())
    {
        return unexpected(std::string("cannot encode the PNG"));
    }
    std::error_code code;
    if (path.has_parent_path())
    {
        std::filesystem::create_directories(path.parent_path(), code);
        if (code)
        {
            return unexpected(std::format("cannot create its directory ({})", code.message()));
        }
    }
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file)
    {
        return unexpected(std::string("cannot open the file for writing"));
    }
    file.write(reinterpret_cast<const char*>(png.data()), static_cast<std::streamsize>(png.size()));
    if (!file.good())
    {
        return unexpected(std::string("cannot write the file"));
    }
    return {};
}

// Everything runPlayer() owns after the command line is read, in construction order.
int runGame(const PlayerDesc& desc, const PlayerOptions& options, VirtualFileSystem& files)
{
    const bool dialogs = !options.noDialogs;
    const std::filesystem::path dataDirectory =
        detail::playerDataDirectory(desc, options, executableDirectory());
    if (Expected<void, PlayerFailure> mounted = detail::mountPlayerData(files, dataDirectory); !mounted)
    {
        return report(mounted.error(), desc.name, dialogs);
    }

    reflectEngineTypes();
    ProjectSettings settings;
    if (Expected<void, std::string> loaded = loadProjectSettings(files, settings); !loaded)
    {
        return report(
            PlayerFailure{PlayerExit::StartFailed, loaded.error(), PlayerProblem::GameFailed, loaded.error()},
            desc.name, dialogs);
    }
    // The player's own settings (SettingsService) override the project's; a bad file is logged and skipped.
    const UserSettings projectDefaults = userSettingsOf(settings);
    static_cast<void>(loadUserSettings(files, kUserSettingsFile, settings));

    // Before the window and the device: a store's overlay hooks the graphics device when it is created.
    const std::unique_ptr<StoreBackend> store = detail::createPlayerStore(desc, files);

    EventBus events;
    std::unique_ptr<Platform> platform = Platform::create();
    if (!platform)
    {
        return report(
            PlayerFailure{
                PlayerExit::StartFailed, "no window system is available", PlayerProblem::NoWindowSystem, {}},
            desc.name, dialogs);
    }
    std::unique_ptr<Window> window =
        Window::create(*platform, detail::playerWindowDesc(desc, settings.window, options), &events);
    if (!window)
    {
        return report(
            PlayerFailure{
                PlayerExit::StartFailed, "cannot open the game's window", PlayerProblem::WindowFailed, {}},
            desc.name, dialogs);
    }
    RenderDeviceDesc deviceDesc;
    deviceDesc.applicationName = std::string(desc.name);
    std::unique_ptr<RenderDevice> device = RenderDevice::create(deviceDesc);
    if (!device)
    {
        return report(PlayerFailure{PlayerExit::StartFailed,
                                    "no Vulkan 1.3 device was found: update the graphics driver",
                                    PlayerProblem::NoGraphics,
                                    {}},
                      desc.name, dialogs);
    }
    SwapchainDesc swapchainDesc;
    swapchainDesc.vsync = settings.render.vsync;
    std::unique_ptr<Swapchain> swapchain = Swapchain::create(*device, *window, swapchainDesc);
    if (!swapchain)
    {
        return report(PlayerFailure{PlayerExit::StartFailed,
                                    "cannot present to the game's window",
                                    PlayerProblem::GraphicsFailed,
                                    {}},
                      desc.name, dialogs);
    }

    JobSystem jobs;
    // The cache archive holds the cooked assets; their sources are not shipped, so they are not verified.
    AssetStreamer streamer(files, jobs, AssetStreamerDesc{.cacheMount = "cache", .verifySources = false});
    // The cooked material shaders of the game load on a thread of their own; the player has no compiler.
    ShaderLoader shaders(files,
                         ShaderLoaderDesc{.cacheMount = "cache", .compiler = {}, .verifySources = false});
    RenderResources resources(*device);
    RenderAssetCacheDesc renderAssetsDesc;
    renderAssetsDesc.shaders = &shaders;
    RenderAssetCache renderAssets(resources, streamer, renderAssetsDesc);
    const std::unique_ptr<GamepadSystem> gamepads = GamepadSystem::create(&events);
    SceneRendererDesc rendererDesc;
    rendererDesc.colorFormat = kViewFormat;
    rendererDesc.post.quality = postQualityOf(settings.render.quality);
    rendererDesc.post.depthOfField = settings.render.depthOfField;
    rendererDesc.post.motionBlur = settings.render.motionBlur;
    rendererDesc.post.temporalAntiAliasing.enabled = settings.render.temporalAntiAliasing;
    rendererDesc.post.reflections.enabled = settings.render.reflections;
    rendererDesc.post.contactShadows.enabled = settings.render.contactShadows;
    // Fixed steps draw every surface in its first frame, so that every run is the same.
    rendererDesc.backgroundPipelines = !options.fixedStep;
    rendererDesc.gpuTimers = !options.frameLog.empty();
    std::unique_ptr<SceneRenderer> renderer = SceneRenderer::create(*device, resources, rendererDesc);
    if (!renderer)
    {
        return report(PlayerFailure{PlayerExit::StartFailed,
                                    "cannot create the scene renderer",
                                    PlayerProblem::GraphicsFailed,
                                    {}},
                      desc.name, dialogs);
    }
    detail::CameraCutWatch cuts;
    UiRendererDesc uiRendererDesc;
    uiRendererDesc.outputFormat = kViewFormat;
    std::unique_ptr<UiRenderer> uiRenderer = UiRenderer::create(*device, resources, uiRendererDesc);
    if (!uiRenderer)
    {
        return report(
            PlayerFailure{
                PlayerExit::StartFailed, "cannot create the UI renderer", PlayerProblem::GraphicsFailed, {}},
            desc.name, dialogs);
    }
    UiRenderAssets uiAssets(streamer, resources, *uiRenderer);

    ModuleHost modules(jobs);
    for (const PlayerModuleEntry entry : desc.modules)
    {
        ILL_ASSERT(entry != nullptr, "PlayerDesc::modules holds a null entry");
        if (std::optional<std::string> error = modules.add(*entry()))
        {
            return report(PlayerFailure{PlayerExit::StartFailed,
                                        std::format("a module failed to load: {}", *error),
                                        PlayerProblem::ModuleFailed, *error},
                          desc.name, dialogs);
        }
    }

    const std::unique_ptr<FrameCapture> capture = FrameCapture::create(*device);
    if (!capture)
    {
        return report(PlayerFailure{PlayerExit::StartFailed,
                                    "cannot create the frame readback",
                                    PlayerProblem::GraphicsFailed,
                                    {}},
                      desc.name, dialogs);
    }
    ViewTarget view;
    bool rendered = false;

    SaveSystemDesc savesDesc;
    savesDesc.files = &files;
    savesDesc.directory = kPlayerSaveDirectory;
    // A save shows the frame presented last, read back only when a save asks for it.
    savesDesc.thumbnail = [&capture, &view, &rendered](SaveThumbnail& thumbnail) {
        thumbnail.width = kSaveThumbnailWidth;
        thumbnail.height = kSaveThumbnailHeight;
        return rendered &&
               capture->readScaled(view.texture, {kSaveThumbnailWidth, kSaveThumbnailHeight}, thumbnail.rgba);
    };
    SaveSystem saves(savesDesc);
    GameSessionDesc sessionDesc;
    sessionDesc.jobs = &jobs;
    sessionDesc.files = &files;
    sessionDesc.settings = settings;
    sessionDesc.settingsDefaults = projectDefaults;
    sessionDesc.modules = &modules;
    sessionDesc.streamer = &streamer;
    sessionDesc.renderAssets = &renderAssets;
    sessionDesc.gamepads = gamepads.get();
    sessionDesc.store = store.get();
    sessionDesc.storeCloudIsRemote = store->cloudIsRemote();
    sessionDesc.saves = &saves;
    sessionDesc.uiAssets = &uiAssets;
    sessionDesc.bindingsFile = std::string(kPlayerBindingsFile);
    sessionDesc.userFiles = &files;
    sessionDesc.fixedStep = options.fixedStep;
    const std::string_view startupScene = options.scene.empty() ? desc.startupScene : options.scene;
    sessionDesc.scene = std::string(startupScene);
    Expected<std::unique_ptr<GameSession>, std::string> created = GameSession::create(sessionDesc);
    if (!created)
    {
        return report(PlayerFailure{PlayerExit::StartFailed, created.error(), PlayerProblem::GameFailed,
                                    created.error()},
                      desc.name, dialogs);
    }
    GameSession& session = **created;
    if (Expected<void, std::string> loaded = loadStartupScene(session.world(), files, startupScene); !loaded)
    {
        return report(
            PlayerFailure{PlayerExit::StartFailed, loaded.error(), PlayerProblem::GameFailed, loaded.error()},
            desc.name, dialogs);
    }
    UserSettingsService& userSettings = session.userSettings();
    if (const std::vector<UVec2> sizes = platform->displayResolutions(); !sizes.empty())
    {
        std::vector<DisplayResolution> resolutions;
        resolutions.reserve(sizes.size());
        for (const UVec2 size : sizes)
        {
            resolutions.push_back({size.x, size.y});
        }
        userSettings.setResolutions(resolutions);
    }
    // The command line's window options are for this run: they are not settings, so a change keeps them out.
    UserSettings appliedSettings = userSettings.settings();
    u64 appliedVersion = userSettings.version();
    session.start();

    nvrhi::IDevice* gpu = device->device();
    nvrhi::CommandListHandle commands = gpu->createCommandList();
    std::unique_ptr<detail::PresentPass> present;
    FrameClock clock;
    f64 nextFrame = monotonicSeconds();
    f64 frameSeconds = frameSecondsOf(settings.render);
    u64 frames = 0;
    FrameTimeStats frameStats;
    detail::FrameLog frameLog;
    if (!options.frameLog.empty() && !frameLog.open(options.frameLog))
    {
        ILL_LOG_ERROR("Player", "cannot write the frame log {}", detail::pathText(options.frameLog));
    }
    f64 frameStart = monotonicSeconds();
    while (!window->shouldClose() && !session.exitRequested() &&
           (options.frames == 0 || frames < options.frames))
    {
        platform->pollEvents();
        events.dispatchQueued();
        // SettingsService changes of the last frame apply now and are saved for the next start.
        if (userSettings.version() != appliedVersion)
        {
            appliedVersion = userSettings.version();
            const UserSettings& changed = userSettings.settings();
            applySettingsChange(appliedSettings, changed, *window, *swapchain, *renderer, settings);
            appliedSettings = changed;
            frameSeconds = frameSecondsOf(settings.render);
            if (Expected<void, std::string> saved = saveUserSettings(files, kUserSettingsFile, changed);
                !saved)
            {
                ILL_LOG_ERROR("Player", "cannot save the settings: {}", saved.error());
            }
        }
        const bool focused = window->isFocused();
        if (gamepads)
        {
            gamepads->update(focused);
        }
        store->update();
        const f64 delta = clock.tick(monotonicSeconds()).deltaSeconds;

        // As Play mode does: background loads are published before the game advances, and fixed steps wait
        // for them so that every run is the same.
        if (options.fixedStep)
        {
            streamer.waitIdle();
        }
        else
        {
            (void)streamer.update();
        }
        session.setInputFocus(focused);
        session.keyboardMouse() = window->input();
        CursorCapture& cursor = session.cursor();
        cursor.setFocused(focused);
        if (window->input().wasPressed(MouseButton::Left))
        {
            cursor.click();
        }
        const UVec2 uiSize = scaledSize(swapchain->size(), settings.render.renderScale);
        session.setUiFrame({uiSize}, Vec2(uiSize) / glm::max(Vec2(window->size()), Vec2(1.0f)));
        session.update(delta);
        // The game's request of this update shows at once: hidden and locked in gameplay, free in menus.
        if (const CursorMode mode = cursor.captured() ? CursorMode::Captured : CursorMode::Normal;
            window->cursorMode() != mode)
        {
            window->setCursorMode(mode);
        }
        if (options.fixedStep)
        {
            renderAssets.waitIdle();
        }
        else
        {
            renderAssets.update();
        }

        if (swapchain->beginFrame())
        {
            if (!present)
            {
                present = detail::PresentPass::create(*device, swapchain->currentFramebuffer());
                if (!present)
                {
                    return report(PlayerFailure{PlayerExit::StartFailed,
                                                "cannot present to the game's window",
                                                PlayerProblem::GraphicsFailed,
                                                {}},
                                  desc.name, dialogs);
                }
            }
            commands->open();
            World& world = session.world();
            const Entity camera = findMainCamera(world);
            if (!camera.isNull() &&
                view.ensure(gpu, scaledSize(swapchain->size(), settings.render.renderScale)))
            {
                RenderView renderView =
                    RenderView::fromCamera(world.get<Transform>(camera), world.get<Camera>(camera),
                                           static_cast<f32>(view.size.x) / static_cast<f32>(view.size.y));
                renderView.deltaSeconds =
                    static_cast<f32>(options.fixedStep ? settings.physics.stepSeconds : delta);
                renderView.animation = session.animation();
                renderView.decals = &session.decals();
                session.probeRefreshes().applyTo(*renderer);
                session.probeRefreshes().clear();
                renderView.cameraCut = cuts.update(world, camera);
                renderer->render(commands, view.texture, world, renderView, &jobs);
                ILL_PROFILE_SCOPE_N("Game UI and present pass");
                (void)uiRenderer->render(commands, view.texture, session.ui().drawData());
                present->draw(commands, swapchain->currentFramebuffer(), view.texture);
                rendered = true;
            }
            else
            {
                commands->clearTextureFloat(swapchain->currentBackBuffer(), nvrhi::AllSubresources,
                                            nvrhi::Color(0.0f, 0.0f, 0.0f, 1.0f));
                rendered = false;
            }
            commands->close();
            {
                ILL_PROFILE_SCOPE_N("Submit frame");
                gpu->executeCommandList(commands);
            }
            swapchain->present();
        }
        ++frames;
        ILL_PROFILE_FRAME();
        // Up to the frame's end, before the frame rate cap sleeps.
        const f64 frameEnd = monotonicSeconds();
        frameStats.add((frameEnd - frameStart) * 1000.0);
        if (frameLog.isOpen())
        {
            const RenderStats& stats = renderer->stats();
            frameLog.add({.frame = frames - 1,
                          .cpuMs = (frameEnd - frameStart) * 1000.0,
                          .gpu = renderer->gpuTimings(),
                          .drawCalls = stats.drawCalls + stats.shadowDrawCalls + stats.pointShadowDrawCalls,
                          .triangles = stats.triangles});
        }

        if (frameSeconds > 0.0)
        {
            nextFrame = std::max(nextFrame + frameSeconds, monotonicSeconds() - frameSeconds);
            const f64 wait = nextFrame - monotonicSeconds();
            if (wait > 0.0)
            {
                std::this_thread::sleep_for(std::chrono::duration<f64>(wait));
            }
        }
        frameStart = monotonicSeconds();
    }
    session.stop();
    // A save requested in the last frame is written before the player exits.
    saves.waitIdle();
    device->waitIdle();

    int exit = static_cast<int>(PlayerExit::Ok);
    if (!options.screenshot.empty())
    {
        const Expected<void, std::string> written =
            rendered
                ? writeScreenshot(*capture, view.texture, view.size, options.screenshot)
                : Expected<void, std::string>(unexpected(std::string("no frame was rendered (no Camera)")));
        if (written)
        {
            ILL_LOG_INFO("Player", "saved the screenshot {}", detail::pathText(options.screenshot));
        }
        else
        {
            ILL_LOG_ERROR("Player", "cannot save the screenshot {}: {}", detail::pathText(options.screenshot),
                          written.error());
            exit = static_cast<int>(PlayerExit::StartFailed);
        }
    }
    if (const u32 errors = device->validationErrorCount(); errors != 0)
    {
        ILL_LOG_WARN("Player", "{} Vulkan validation error(s)", errors);
    }
    if (options.frameStats)
    {
        const f64 median = frameStats.medianMs();
        ILL_LOG_INFO(
            "Player",
            "frame times over {} frames: mean {:.2f} ms, median {:.2f} ms, 99% {:.2f} ms, worst {:.2f} ms "
            "(frame {}), {} frame(s) over twice the median",
            frameStats.count(), frameStats.meanMs(), median, frameStats.percentileMs(0.99),
            frameStats.worstMs(), frameStats.worstFrame(), frameStats.countAbove(2.0 * median));
    }
    if (frameLog.isOpen())
    {
        if (frameLog.close())
        {
            ILL_LOG_INFO("Player", "wrote the frame log {}", detail::pathText(options.frameLog));
        }
        else
        {
            ILL_LOG_ERROR("Player", "cannot write the frame log {}", detail::pathText(options.frameLog));
        }
    }
    ILL_LOG_INFO("Player", "ended after {} frames", frames);
    return exit;
}

} // namespace

int runPlayer(const PlayerDesc& desc, int argc, char** argv)
{
    ILL_ASSERT(!desc.name.empty() && !desc.organization.empty() && !desc.startupScene.empty(),
               "PlayerDesc needs a name, an organization and a startup scene");
    const std::vector<std::string> utf8Arguments = commandLineArguments(argc, argv);
    const std::vector<std::string_view> arguments(utf8Arguments.begin(), utf8Arguments.end());
    Expected<PlayerOptions, PlayerFailure> options = detail::parsePlayerArguments(arguments);
    if (!options)
    {
        return report(options.error(), desc.name, !detail::wantsNoDialogs(arguments));
    }
    const bool dialogs = !options->noDialogs;

    VirtualFileSystem files;
    if (Expected<void, PlayerFailure> user = detail::mountUserData(
            files, options->userDirectory ? *options->userDirectory
                                          : userDataDirectory(desc.organization, desc.name));
        !user)
    {
        return report(user.error(), desc.name, dialogs);
    }
    std::filesystem::path logPath;
    (void)files.resolve("user:/player.log", logPath);
    const LogFile log(logPath);
    if (!log.isOpen())
    {
        ILL_LOG_WARN("Player", "cannot write the log file {}", detail::pathText(logPath));
    }
    ILL_LOG_INFO("Player", "{} {} (illusion player)", desc.name, desc.version);
    return runGame(desc, *options, files);
}

} // namespace illusion
