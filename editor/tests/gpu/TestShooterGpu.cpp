// GPU goldens of the shooter (samples/shooter) with its placeholders: the outpost at sunset in its haze, the
// facility at night in its mist, and the range in the middle of a burst (muzzle flash and light, tracers,
// sparks, dust and bullet holes), each after fixed steps of Play mode with the shooter module.

#include "GoldenSupport.hpp"
#include "core/EditorCoreTestSupport.hpp"

#include <illusion/ai/AiComponents.hpp>
#include <illusion/animation/AnimationComponents.hpp>
#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/audio/AudioComponents.hpp>
#include <illusion/camera/CameraComponents.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/editor/client/ImageCompare.hpp>
#include <illusion/editor/core/EditorContext.hpp>
#include <illusion/editor/play/PlaySession.hpp>
#include <illusion/editor/ui/OffscreenUi.hpp>
#include <illusion/editor/ui/UiContext.hpp>
#include <illusion/editor/viewport/ViewportService.hpp>
#include <illusion/nav/NavComponents.hpp>
#include <illusion/particles/ParticleComponents.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/runtime/Footsteps.hpp>
#include <illusion/runtime/PlayerSpawn.hpp>
#include <illusion/save/SaveComponents.hpp>
#include <illusion/ui/UiWorld.hpp>

#include <filesystem>
#include <format>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using namespace illusion;
using namespace illusion::editor;

namespace
{

constexpr UVec2 kPanelSize{320, 180};

// The shooter project without the owner's pack folder, copied and opened in an editor with GPU viewports.
struct ShooterGpu
{
    ShooterGpu()
        : device(RenderDevice::create(test::headlessDeviceDesc()))
    {
        REQUIRE(device != nullptr);
        test::reflectEditorTestComponents();
        reflectRenderComponents();
        reflectPhysicsComponents();
        reflectAudioComponents();
        reflectParticleComponents();
        registerAnimationComponents(ComponentRegistry::instance());
        registerNavComponents(ComponentRegistry::instance());
        registerAiComponents(ComponentRegistry::instance());
        registerCameraComponents(ComponentRegistry::instance());
        registerUiComponents();
        registerSaveComponents();
        registerFootstepsComponents();
        registerPlayerSpawnComponents();
        const std::filesystem::path source = utf8Path(ILLUSION_SAMPLES_DIR) / "shooter";
        const std::filesystem::path project = directory.path / "shooter";
        std::filesystem::create_directories(project / "assets");
        std::filesystem::copy_file(source / "project.illusion", project / "project.illusion");
        std::filesystem::copy(source / "settings", project / "settings",
                              std::filesystem::copy_options::recursive);
        for (const std::filesystem::directory_entry& entry :
             std::filesystem::directory_iterator(source / "assets"))
        {
            if (entry.path().filename() != "external")
            {
                std::filesystem::copy(entry.path(), project / "assets" / entry.path().filename(),
                                      std::filesystem::copy_options::recursive);
            }
        }
        EditorContextOptions options;
        options.workspace = directory.path;
        editor = std::make_unique<EditorContext>(options);
        const Expected<void, CommandError> opened = editor->openProject(project);
        REQUIRE_MESSAGE(opened.hasValue(), (opened ? std::string() : opened.error().message));
        offscreen = ui::OffscreenUi::create(*device, context, kPanelSize);
        REQUIRE(offscreen != nullptr);
        service = viewport::ViewportService::create(*device, *editor, offscreen->renderer());
        REQUIRE(service != nullptr);
    }

    ~ShooterGpu()
    {
        service.reset();
        offscreen.reset();
        editor.reset();
        if (device)
        {
            device->waitIdle();
            CHECK(device->validationErrorCount() == 0);
        }
    }

    ShooterGpu(const ShooterGpu&) = delete;
    ShooterGpu& operator=(const ShooterGpu&) = delete;

    // Runs the async command @p name to completion, rendering between its steps.
    JsonDocument run(std::string_view name, std::string_view params)
    {
        const JsonDocument doc = test::parseJson(params);
        Expected<std::unique_ptr<RunningCommand>, CommandError> started = editor->startJson(name, doc.root());
        REQUIRE_MESSAGE(started.hasValue(), (started ? std::string() : started.error().message));
        for (int i = 0; i < 1000; ++i)
        {
            Expected<std::optional<std::string>, CommandError> updated = started.value()->update();
            REQUIRE_MESSAGE(updated.hasValue(), (updated ? std::string() : updated.error().message));
            if (updated->has_value())
            {
                return test::parseJson(**updated);
            }
            service->render(false);
            device->waitIdle();
            service->waitIdle();
        }
        FAIL("the command did not finish");
        return JsonDocument{};
    }

    test::TempDirectory directory;
    std::unique_ptr<RenderDevice> device;
    std::unique_ptr<EditorContext> editor;
    ui::UiContext context;
    std::unique_ptr<ui::OffscreenUi> offscreen;
    std::unique_ptr<viewport::ViewportService> service;
};

// Opens @p scene, plays @p steps fixed steps with the shooter module, calling @p input before each, and
// compares the Game view after the last with the golden image @p golden. The Game view draws every step, as
// in Play mode: particles and the UI's fonts advance by what their renderer sees.
void checkShooterGolden(std::string_view scene, int steps, std::string_view golden,
                        const std::function<void(EditorContext&, int)>& input = {})
{
    ShooterGpu gpu;
    JobSystem jobs{JobSystemDesc{2, 1024}};
    AssetStreamer playAssets(gpu.editor->files(), jobs, AssetStreamerDesc{.cacheMount = ""});
    PlaySession play(
        *gpu.editor,
        PlaySessionDesc{.jobs = &jobs, .streamer = &playAssets, .audioOutput = AudioOutput::Offline});
    const Expected<std::string, CommandError> loaded = play.loadModule(SHOOTER_MODULE);
    REQUIRE_MESSAGE(loaded.hasValue(), (loaded ? std::string() : loaded.error().message));
    test::ok(*gpu.editor, "scene.open", std::format(R"({{"path":"{}"}})", scene));
    test::ok(*gpu.editor, "viewport.set_aspect",
             R"({"viewport":"game","aspect":"fixed","width":480,"height":270})");
    test::ok(*gpu.editor, "play.start", R"({"fixedStep":true})");
    test::ok(*gpu.editor, "play.pause", R"({"paused":true})");
    JsonDocument shot;
    for (int step = 0; step < steps; ++step)
    {
        if (input)
        {
            input(*gpu.editor, step);
        }
        test::ok(*gpu.editor, "play.step", R"({"steps":1})");
        shot = gpu.run("viewport.screenshot", R"({"viewport":"game"})");
    }
    const std::optional<std::string_view> data = shot.root().find("_images")[0].find("data").asString();
    REQUIRE(data.has_value());
    const std::optional<std::vector<std::byte>> png = client::decodeBase64(*data);
    REQUIRE(png.has_value());
    const std::optional<Image> image = decodeImage(*png, true);
    REQUIRE(image.has_value());
    REQUIRE(image->width() == 480u);
    test::checkGolden(golden, *image);
    CHECK(test::ok(*gpu.editor, "render.diagnostics").root().find("validationErrors").asU64() == 0u);
    test::ok(*gpu.editor, "play.stop");
    gpu.service->render(false);
    gpu.device->waitIdle();
}

} // namespace

TEST_CASE("the shooter's outpost at sunset, in its haze and light shafts, matches the golden image")
{
    checkShooterGolden("assets:/scenes/outpost.scene", 90, "shooter-outpost");
}

TEST_CASE("the shooter's facility at night, in its mist and floodlights, matches the golden image")
{
    checkShooterGolden("assets:/scenes/facility.scene", 90, "shooter-facility");
}

TEST_CASE(
    "a burst on the shooter's range, with its flashes, tracers, sparks and bullet holes, matches the golden "
    "image")
{
    // The clips and decal materials load during the first steps; the trigger is held for the last eight.
    checkShooterGolden(
        "assets:/scenes/range.scene", 68, "shooter-range-burst", [](EditorContext& editor, int step) {
            if (step == 60)
            {
                test::ok(editor, "input.inject", R"({"mouseButtons":[{"button":"Left","down":true}]})");
            }
        });
}
