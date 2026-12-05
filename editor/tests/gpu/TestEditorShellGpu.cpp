#include "gpu/GoldenSupport.hpp"
#include "shell/ShellTestSupport.hpp"

#include <illusion/editor/client/RpcClient.hpp>
#include <illusion/editor/ui/OffscreenUi.hpp>
#include <illusion/ui/UiWorld.hpp>

#include <imgui.h>

using namespace illusion;
using namespace illusion::editor;

// GPU tests of the editor shell: golden images at 1280x720 and editor.screenshot of a headless editor.

namespace
{

// The shell rendered into an offscreen target.
struct GpuShell
{
    std::unique_ptr<RenderDevice> device;
    test::ShellFixture fixture;
    std::unique_ptr<ui::OffscreenUi> offscreen;

    GpuShell()
        : device(RenderDevice::create(test::headlessDeviceDesc()))
        , fixture(test::ShellSetup{.headless = false})
    {
        REQUIRE(device != nullptr);
        offscreen = ui::OffscreenUi::create(
            *device, fixture.context,
            UVec2(static_cast<u32>(test::kShellFrameSize.x), static_cast<u32>(test::kShellFrameSize.y)));
        REQUIRE(offscreen != nullptr);
    }

    ~GpuShell()
    {
        offscreen.reset();
        if (device)
        {
            device->waitIdle();
        }
    }

    GpuShell(const GpuShell&) = delete;
    GpuShell& operator=(const GpuShell&) = delete;

    // Runs @p frames frames and returns the capture of the last one.
    Image capture(int frames)
    {
        std::optional<Image> image;
        for (int i = 0; i < frames; ++i)
        {
            fixture.beginFrame();
            fixture.shell->draw(fixture.time, 1.0 / 60.0);
            ImGui::Render();
            fixture.editor->endFrame(1.0 / 60.0);
            fixture.time += 1.0 / 60.0;
            image = offscreen->render(ImGui::GetDrawData(), fixture.shell->clearColor());
            REQUIRE(image.has_value());
        }
        return std::move(*image);
    }
};

struct ShellGolden
{
    const char* name;
    const char* preferences;
};

constexpr ShellGolden kShellGoldens[] = {
    {"shell-dark-100", R"({"theme":"dark"})"},
    {"shell-light-100", R"({"theme":"light"})"},
    {"shell-dark-100-en-XA", R"({"theme":"dark","locale":"en-XA"})"},
};

} // namespace

TEST_CASE("shell captures match the golden images")
{
    for (const ShellGolden& golden : kShellGoldens)
    {
        CAPTURE(golden.name);
        GpuShell gpu;
        EditorContext& editor = *gpu.fixture.editor;
        test::ok(editor, "preferences.set", std::string(R"({"value":)") + golden.preferences + "}");
        test::ok(
            editor, "entity.create",
            R"({"name":"Board","components":{"illusion.Transform":{"position":[1,2,3]},"illusion.PointLight":{"intensity":800}}})");
        test::ok(editor, "entity.create",
                 R"({"name":"Piece","parent":"/Board","components":{"illusion.Transform":{}}})");
        test::ok(editor, "selection.set", R"({"entities":["/Board"]})");
        (void)gpu.capture(10);
        test::ok(editor, "log.clear");
        const Image actual = gpu.capture(4);
        test::checkGolden(golden.name, actual);
        CHECK(gpu.device->validationErrorCount() == 0);
    }
}

TEST_CASE("the shell in play mode tints its panels, shows Stop and can maximize the Game view (golden)")
{
    for (const bool maximize : {false, true})
    {
        CAPTURE(maximize);
        GpuShell gpu;
        EditorContext& editor = *gpu.fixture.editor;
        EditorContext* current = &editor;
        test::FakePlay play(current);
        editor.setPlay(&play);
        test::ok(editor, "preferences.set",
                 maximize ? R"({"value":{"maximizeOnPlay":true}})" : R"({"value":{"maximizeOnPlay":false}})");
        test::ok(editor, "entity.create",
                 R"({"name":"Board","components":{"illusion.Transform":{"position":[1,2,3]}}})");
        test::ok(editor, "play.start");
        (void)gpu.capture(10);
        test::ok(editor, "log.clear");
        const Image actual = gpu.capture(4);
        test::checkGolden(maximize ? "shell-dark-100-play-maximized" : "shell-dark-100-play", actual);
        CHECK(gpu.device->validationErrorCount() == 0);
        play.stop();
        editor.setPlay(nullptr);
    }
}

TEST_CASE("the Animator's Inspector section in Play mode matches its golden image")
{
    GpuShell gpu;
    EditorContext& editor = *gpu.fixture.editor;
    EditorContext* current = &editor;
    test::FakePlay play(current);
    editor.setPlay(&play);
    test::ok(editor, "preferences.set", R"({"value":{"maximizeOnPlay":false}})");
    test::installAnimationAssets(editor);
    test::ok(
        editor, "entity.create",
        R"({"name":"Column","components":{"illusion.Transform":{},"illusion.Animator":{)"
        R"("skeleton":"assets:/models/column.gltf#skin/0","clip":"assets:/models/column.gltf#animation/sway",)"
        R"("graph":"assets:/animations/column.animgraph","speed":0.8,"loop":false}}})");
    test::ok(editor, "selection.set", R"({"entities":["/Column"]})");
    test::ok(editor, "play.start");
    test::ok(editor, "play.step");
    (void)gpu.capture(4);
    // The trigger starts the fade to "swing"; the Inspector reads the events of every step.
    test::ok(editor, "animation.set_parameter", R"({"entity":"/Column","name":"lean","value":0.25})");
    test::ok(editor, "animation.trigger", R"({"entity":"/Column","name":"bow"})");
    for (int i = 0; i < 100; ++i)
    {
        test::ok(editor, "play.step");
        (void)gpu.capture(1);
    }
    test::ok(editor, "log.clear");
    const Image actual = gpu.capture(4);
    test::checkGolden("shell-dark-100-animator", actual);
    CHECK(gpu.device->validationErrorCount() == 0);
    play.stop();
    editor.setPlay(nullptr);
}

TEST_CASE("the canvas editing overlays of the Game view and the Inspector's placement drawer (golden)")
{
    GpuShell gpu;
    test::FakeViewports viewports;
    viewports.frames = true;
    EditorContext& editor = *gpu.fixture.editor;
    editor.setViewports(&viewports);
    test::ok(editor, "gameui.create", R"({"kind":"canvas","name":"HUD"})");
    test::ok(editor, "gameui.create", R"({"kind":"panel","name":"Box","parent":"/HUD"})");
    test::ok(editor, "ui.show_panel", R"({"panel":"panel.game"})");
    UiWorldDesc desc;
    desc.preview = true;
    UiWorld preview(editor.world(), desc);
    // The layout the Game view would draw: a preview of the edit World at the size of its image.
    const auto capture = [&](int frames) {
        std::optional<Image> image;
        for (int i = 0; i < frames; ++i)
        {
            if (viewports.gamePanel.x != 0)
            {
                preview.update(UiFrame{.targetPixels = viewports.gamePanel, .safeInsetPixels = {}});
                UiLayout layout;
                preview.layout(layout);
                viewports.gameLayout = std::move(layout);
            }
            image = gpu.capture(1);
        }
        return std::move(*image);
    };
    (void)capture(4);
    REQUIRE(viewports.gamePanel.x != 0);
    const std::string target = ",\"width\":" + std::to_string(viewports.gamePanel.x) +
                               ",\"height\":" + std::to_string(viewports.gamePanel.y) + "}";
    test::ok(editor, "gameui.place", R"({"entity":"/HUD/Box","min":[300,250],"max":[800,600])" + target);
    test::ok(editor, "gameui.set_anchors",
             R"({"entity":"/HUD/Box","anchorMin":[0.1,0.15],"anchorMax":[0.5,0.15])" + target);
    test::ok(editor, "selection.set", R"({"entities":["/HUD/Box"]})");
    (void)capture(10);
    test::ok(editor, "log.clear");
    const Image actual = capture(4);
    test::checkGolden("shell-dark-100-canvas-edit", actual);
    CHECK(gpu.device->validationErrorCount() == 0);
    editor.setViewports(nullptr);
}

TEST_CASE("the Export window matches its golden image")
{
    GpuShell gpu;
    EditorContext& editor = *gpu.fixture.editor;
    test::ok(
        editor, "project.settings_set",
        R"({"type":"illusion.ExportSettings","value":{"productName":"Space Blocks",)"
        R"("organization":"Example Games","identifier":"com.example.blocks","exclude":["raw/**","*.psd"]}})");
    test::ok(editor, "ui.show_panel", R"({"panel":"window.export"})");
    (void)gpu.capture(10);
    test::ok(editor, "log.clear");
    const Image actual = gpu.capture(4);
    test::checkGolden("shell-dark-100-export", actual);
    CHECK(gpu.device->validationErrorCount() == 0);
}

TEST_CASE("the Lighting window matches its golden image")
{
    GpuShell gpu;
    EditorContext& editor = *gpu.fixture.editor;
    EditorContext* raw = &editor;
    test::FakeProbes probes{raw};
    editor.setProbeHost(&probes);
    test::ok(editor, "entity.create",
             R"({"name":"Hall","components":{"illusion.Transform":{"position":[1,2,3]},)"
             R"("illusion.ReflectionProbe":{"size":[8,4,6]}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Cellar","components":{"illusion.Transform":{"position":[0,-3,0]},)"
             R"("illusion.ReflectionProbe":{"size":[6,3,6]}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Hall Light","components":{"illusion.Transform":{"position":[0,2,0]},)"
             R"("illusion.IrradianceVolume":{"size":[8,4,6],"probeCounts":[2,2,2]}}})");
    test::ok(editor, "probe.bake", R"({"entity":"/Hall"})");
    test::ok(editor, "ui.show_panel", R"({"panel":"window.lighting"})");
    (void)gpu.capture(10);
    test::ok(editor, "log.clear");
    const Image actual = gpu.capture(4);
    test::checkGolden("shell-dark-100-lighting", actual);
    CHECK(gpu.device->validationErrorCount() == 0);
    editor.setProbeHost(nullptr);
}

TEST_CASE("the shell renders its windows and the palette without validation errors")
{
    GpuShell gpu;
    EditorContext& editor = *gpu.fixture.editor;
    for (const std::string_view panel :
         {"window.preferences", "window.welcome", "window.about", "window.licenses", "window.notifications",
          "panel.console", "panel.history", "panel.ai_activity"})
    {
        test::ok(editor, "ui.show_panel", std::string(R"({"panel":")") + std::string(panel) + "\"}");
    }
    test::ok(editor, "ui.palette", R"({"query":"save"})");
    test::ok(editor, "ui.notify", R"({"message":"Board built","level":"success"})");
    const Image image = gpu.capture(8);
    test::writeBinaryFile(test::captureDirectory() / "shell-windows.png", encodePng(image));
    CHECK(gpu.device->validationErrorCount() == 0);
}

TEST_CASE("editor.screenshot of a headless editor returns a PNG of the requested size")
{
    test::TempDirectory workspace;
    client::LaunchOptions launch;
    launch.editor = utf8Path(ILLUSION_EDITOR_EXECUTABLE);
    const std::u8string root = workspace.path.u8string();
    launch.arguments = {"--workspace", std::string(reinterpret_cast<const char*>(root.data()), root.size()),
                        "--deterministic"};
    Expected<client::RpcClient, std::string> rpc = client::RpcClient::launch(launch);
    REQUIRE_MESSAGE(rpc.hasValue(), (rpc ? std::string() : rpc.error()));
    Expected<std::string, client::RpcError> shot =
        rpc->call("editor.screenshot", R"({"width":640,"height":360})");
    REQUIRE_MESSAGE(shot.hasValue(), (shot ? std::string() : shot.error().message));
    const JsonDocument result = test::parseJson(*shot);
    CHECK(result.root().find("width").asU64() == 640u);
    CHECK(result.root().find("height").asU64() == 360u);
    const std::optional<std::string_view> data = result.root().find("_images")[0].find("data").asString();
    REQUIRE(data.has_value());
    // "iVBORw0KGgo" is the base64 of the PNG signature.
    CHECK(data->starts_with("iVBORw0KGgo"));
    CHECK(rpc->close() == std::optional<i32>(0));
}

TEST_CASE("the transform gizmos over a Scene view match the golden images")
{
    struct GizmoGolden
    {
        const char* name;
        const char* tool;
    };
    constexpr GizmoGolden kGizmoGoldens[] = {{"shell-gizmo-universal", "universal"},
                                             {"shell-gizmo-rotate", "rotate"}};
    for (const GizmoGolden& golden : kGizmoGoldens)
    {
        CAPTURE(golden.name);
        GpuShell gpu;
        test::FakeViewports viewports;
        viewports.frames = true;
        viewports.camera.pivot = Vec3(0.0f);
        viewports.camera.distance = 8.0f;
        viewports.camera.yaw = 35.0f;
        viewports.camera.pitch = -25.0f;
        EditorContext& editor = *gpu.fixture.editor;
        editor.setViewports(&viewports);
        test::ok(
            editor, "entity.create",
            R"({"name":"Board","components":{"illusion.Transform":{"rotation":[0,0.258819,0,0.9659258]}}})");
        test::ok(editor, "selection.set", R"({"entities":["/Board"]})");
        test::ok(editor, "gizmo.set_space", R"({"space":"local"})");
        test::ok(editor, "gizmo.set_tool", std::string(R"({"tool":")") + golden.tool + "\"}");
        (void)gpu.capture(10);
        test::ok(editor, "log.clear");
        const Image actual = gpu.capture(4);
        test::checkGolden(golden.name, actual);
        CHECK(gpu.device->validationErrorCount() == 0);
        editor.setViewports(nullptr);
    }
}
