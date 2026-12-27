#include "core/EditorCoreTestSupport.hpp"
#include "gpu/GoldenSupport.hpp"

#include <illusion/assets/Image.hpp>
#include <illusion/assets/ProbeData.hpp>
#include <illusion/audio/AudioComponents.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/editor/play/PlaySession.hpp>
#include <illusion/editor/ui/OffscreenUi.hpp>
#include <illusion/editor/ui/UiContext.hpp>
#include <illusion/editor/viewport/ViewportService.hpp>
#include <illusion/particles/ParticleComponents.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/DecalPool.hpp>
#include <illusion/render/ReadbackRing.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/runtime/GameSession.hpp>

#include <cmath>
#include <cstring>
#include <filesystem>
#include <format>
#include <fstream>

using namespace illusion;
using namespace illusion::editor;

// GPU tests of the editor viewports: picking through viewport.project and viewport.pick, cycling, hidden
// and locked entities, the selection outline and an overlay golden image.

namespace
{

constexpr UVec2 kSize{320, 180};

struct GpuViewports
{
    std::unique_ptr<RenderDevice> device;
    test::EditorFixture fixture;
    ui::UiContext context;
    std::unique_ptr<ui::OffscreenUi> offscreen;
    std::unique_ptr<viewport::ViewportService> service;
    std::unique_ptr<ReadbackRing> readbacks;

    explicit GpuViewports(editor::EditorContextOptions options = {})
        : device(RenderDevice::create(test::headlessDeviceDesc()))
        , fixture(1, options)
    {
        REQUIRE(device != nullptr);
        reflectRenderComponents();
        offscreen = ui::OffscreenUi::create(*device, context, kSize);
        REQUIRE(offscreen != nullptr);
        service = viewport::ViewportService::create(*device, *fixture.editor, offscreen->renderer());
        REQUIRE(service != nullptr);
        CHECK(fixture.editor->viewports() == service.get());
        readbacks = ReadbackRing::create(*device, 1);
        REQUIRE(readbacks != nullptr);
    }

    ~GpuViewports()
    {
        service.reset();
        offscreen.reset();
        if (device)
        {
            device->waitIdle();
            CHECK(device->validationErrorCount() == 0);
        }
    }

    GpuViewports(const GpuViewports&) = delete;
    GpuViewports& operator=(const GpuViewports&) = delete;

    EditorContext& editor() { return *fixture.editor; }

    // One frame of the Scene panel: the viewport is drawn at kSize and rendered.
    void frame()
    {
        ViewportInput input;
        input.deltaSeconds = 1.0f / 60.0f;
        const ViewportFrame drawn = service->frame("scene", kSize, input, ViewportStyle{});
        CHECK(drawn.texture != 0);
        service->render(true);
        device->waitIdle();
        service->waitIdle();
    }

    // The hue at the centre of the 64x36 game viewport, rendering until the sample (which waits for loads)
    // is done.
    f64 sampleHue()
    {
        const JsonDocument doc = test::parseJson(R"({"viewport":"game","x":32,"y":18,"radius":1})");
        Expected<std::unique_ptr<RunningCommand>, CommandError> started =
            editor().startJson("viewport.sample", doc.root());
        REQUIRE(started.hasValue());
        std::optional<std::string> result;
        for (int i = 0; i < 1000 && !result; ++i)
        {
            service->render(false);
            device->waitIdle();
            device->collectGarbage(); // no swapchain does it: a slow import renders many frames here
            Expected<std::optional<std::string>, CommandError> updated = started.value()->update();
            REQUIRE(updated.hasValue());
            result = *updated;
        }
        REQUIRE(result.has_value());
        return test::parseJson(*result).root().find("hue").asF64().value_or(-1.0);
    }

    // Runs @p name (an async command) to completion, rendering a frame between steps.
    JsonDocument run(std::string_view name, std::string_view params)
    {
        const JsonDocument doc = test::parseJson(params);
        Expected<std::unique_ptr<RunningCommand>, CommandError> started =
            editor().startJson(name, doc.root());
        REQUIRE_MESSAGE(started.hasValue(), (started ? std::string() : started.error().message));
        for (int i = 0; i < 16; ++i)
        {
            Expected<std::optional<std::string>, CommandError> updated = started.value()->update();
            REQUIRE_MESSAGE(updated.hasValue(), (updated ? std::string() : updated.error().message));
            if (updated->has_value())
            {
                return test::parseJson(**updated);
            }
            frame();
        }
        FAIL("the command did not finish");
        return JsonDocument{};
    }

    std::string pickAt(f64 x, f64 y, bool cycle)
    {
        const JsonDocument picked = run(
            "viewport.pick", std::format(R"({{"x":{},"y":{},"cycle":{}}})", x, y, cycle ? "true" : "false"));
        return std::string(picked.root().pointer("/entity/path").asString().value_or(""));
    }

    Image capture()
    {
        nvrhi::ITexture* target = service->target("scene");
        REQUIRE(target != nullptr);
        const std::optional<u64> ticket = readbacks->request(target);
        REQUIRE(ticket.has_value());
        Image image;
        image.mips.push_back(ImageMip{kSize.x, kSize.y, 0, static_cast<usize>(kSize.x) * kSize.y * 4});
        image.data.resize(image.mips[0].size);
        REQUIRE(readbacks->read(*ticket, image.data, true) == ReadbackStatus::Ready);
        return image;
    }
};

// Two cubes on the view axis (Front in front of Back) and one to the side, seen from +z.
void buildScene(GpuViewports& gpu)
{
    EditorContext& editor = gpu.editor();
    const auto cube = [&](std::string_view name, Vec3 position) {
        test::ok(editor, "entity.create",
                 std::format(R"({{"name":"{}","components":{{"illusion.Transform":{{"position":[{},{},{}]}},)"
                             R"("illusion.MeshRenderer":{{"mesh":"builtin:/mesh/cube"}}}}}})",
                             name, position.x, position.y, position.z));
    };
    cube("Front", Vec3(0.0f, 0.0f, 0.0f));
    cube("Back", Vec3(0.0f, 0.0f, -4.0f));
    cube("Side", Vec3(3.0f, 0.0f, 0.0f));
    test::ok(editor, "viewport.camera_set",
             R"({"pivot":[0,0,0],"yaw":0,"pitch":0,"distance":8,"animate":false})");
    test::ok(editor, "viewport.set_overlays", R"({"grid":false})");
    // The first frames give the viewport its size and resolve the meshes.
    for (int i = 0; i < 3; ++i)
    {
        gpu.frame();
    }
}

} // namespace

TEST_CASE("viewport.project then viewport.pick returns the same entity and repeated clicks cycle")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    const JsonDocument list = test::ok(editor, "viewport.list");
    CHECK(list.root().pointer("/viewports/0/width").asU64() == u64{kSize.x});

    for (const std::string_view name : {"/Front", "/Side"})
    {
        INFO(name);
        const JsonDocument projected =
            test::ok(editor, "viewport.project", std::format(R"({{"entity":"{}"}})", name));
        REQUIRE(projected.root().find("inside").asBool() == std::optional<bool>(true));
        CHECK(gpu.pickAt(projected.root().find("x").asF64().value_or(0.0),
                         projected.root().find("y").asF64().value_or(0.0), false) == name);
    }

    const JsonDocument front = test::ok(editor, "viewport.project", R"({"entity":"/Front"})");
    const f64 x = front.root().find("x").asF64().value_or(0.0);
    const f64 y = front.root().find("y").asF64().value_or(0.0);
    CHECK(gpu.pickAt(x, y, true) == "/Front");
    // Again at the same spot: the cube behind, then round to the front.
    CHECK(gpu.pickAt(x, y, true) == "/Back");
    CHECK(gpu.pickAt(x + 1.0, y, true) == "/Front");
    // Within the 5 x 5 tolerance next to the cube's edge.
    const JsonDocument side = test::ok(editor, "viewport.project", R"({"entity":"/Side"})");
    CHECK(gpu.pickAt(x, 2.0, false).empty());

    // Locked and hidden entities are skipped.
    test::ok(editor, "view.set_entities", R"({"entities":["/Front"],"locked":true})");
    CHECK(gpu.pickAt(x, y, false) == "/Back");
    test::ok(editor, "view.set_entities", R"({"entities":["/Front"],"locked":false,"hidden":true})");
    CHECK(gpu.pickAt(x, y, false) == "/Back");
    test::ok(editor, "view.set_entities", R"({"entities":["/Back"],"hidden":true})");
    CHECK(gpu.pickAt(x, y, false).empty());

    // Picking selects when asked.
    test::ok(editor, "view.set_entities", R"({"entities":["/Front","/Back"],"hidden":false})");
    gpu.run("viewport.pick", std::format(R"({{"x":{},"y":{},"select":"replace"}})",
                                         side.root().find("x").asF64().value_or(0.0),
                                         side.root().find("y").asF64().value_or(0.0)));
    REQUIRE(editor.selection().size() == 1);
    CHECK(editor.entities().pathOf(editor.entities().find(editor.selection().primary())) == "/Side");
}

TEST_CASE("while playing, the viewports render and pick the play World, and Stop shows the edit World again")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    const JsonDocument front = test::ok(editor, "viewport.project", R"({"entity":"/Front"})");
    const f64 x = front.root().find("x").asF64().value_or(0.0);
    const f64 y = front.root().find("y").asF64().value_or(0.0);

    // The play World is a copy: without its front cube, the cube behind shows under the cursor.
    test::ok(editor, "play.start");
    test::ok(editor, "entity.destroy", R"({"entities":["/Front"]})");
    gpu.frame();
    CHECK(gpu.pickAt(x, y, false) == "/Back");
    test::ok(editor, "entity.get", R"({"entity":"/Front","world":"edit"})");
    test::ok(editor, "play.stop");
    gpu.frame();
    CHECK(gpu.pickAt(x, y, false) == "/Front");

    // The next session starts over from the edit World, with a fresh resolver.
    test::ok(editor, "play.start");
    gpu.frame();
    CHECK(gpu.pickAt(x, y, false) == "/Front");
    test::ok(editor, "play.stop");
}

TEST_CASE("the selection outline appears only around the selection and renders are repeatable")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    const Image first = gpu.capture();
    gpu.frame();
    const Image second = gpu.capture();
    CHECK(first.data == second.data);

    test::ok(editor, "selection.set", R"({"entities":["/Side"]})");
    gpu.frame();
    const Image selected = gpu.capture();
    // The pixels that changed lie around the Side cube, and some have the outline colour.
    const JsonDocument side = test::ok(editor, "viewport.project", R"({"entity":"/Side"})");
    const f64 cx = side.root().find("x").asF64().value_or(0.0);
    const f64 cy = side.root().find("y").asF64().value_or(0.0);
    const ViewportStyle style;
    usize changed = 0;
    usize outline = 0;
    usize stray = 0;
    for (u32 py = 0; py < kSize.y; ++py)
    {
        for (u32 px = 0; px < kSize.x; ++px)
        {
            const usize i = (static_cast<usize>(py) * kSize.x + px) * 4;
            if (std::memcmp(&first.data[i], &selected.data[i], 4) == 0)
            {
                continue;
            }
            ++changed;
            // A unit cube 8 units away spans about 22 pixels at 180 pixels and 60 degrees.
            if (std::abs(px - cx) > 24.0 || std::abs(py - cy) > 24.0)
            {
                ++stray;
            }
            const auto channel = [&](usize c) {
                return static_cast<f32>(selected.data[i + c]) / 255.0f;
            };
            if (std::abs(channel(0) - style.selection.x) < 0.02f &&
                std::abs(channel(1) - style.selection.y) < 0.02f &&
                std::abs(channel(2) - style.selection.z) < 0.02f)
            {
                ++outline;
            }
        }
    }
    CHECK(changed > 20);
    CHECK(outline > 20);
    CHECK(stray == 0);

    test::ok(editor, "viewport.set_overlays", R"({"selectionOutline":false})");
    gpu.frame();
    CHECK(gpu.capture().data == first.data);
}

TEST_CASE("the viewport quality preferences change what the viewports render")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    test::ok(editor, "entity.create",
             R"({"name":"Sun","components":{"illusion.Transform":{"rotation":[0.92,-0.38,0,0]},)"
             R"("illusion.DirectionalLight":{"castShadows":true}}})");
    gpu.frame();
    gpu.frame();
    const auto casters = [&] {
        return test::ok(editor, "render.stats", R"({"viewport":"scene"})")
            .root()
            .pointer("/stats/shadowCasters")
            .asU64()
            .value_or(0);
    };
    CHECK(casters() > 0u);

    test::ok(editor, "preferences.set", R"({"value":{"viewportQuality":{"shadows":false}}})");
    gpu.frame();
    CHECK(casters() == 0u); // the renderer draws no shadow maps

    test::ok(editor, "preferences.set", R"({"value":{"viewportQuality":{"shadows":true}}})");
    gpu.frame();
    CHECK(casters() > 0u);
    CHECK(test::ok(editor, "render.diagnostics").root().find("validationErrors").asU64() == 0u);
}

TEST_CASE("the viewport overlays match the golden image")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    test::ok(editor, "viewport.set_overlays", R"({"grid":true})");
    test::ok(editor, "viewport.set_mode", R"({"shading":"unlit"})");
    test::ok(editor, "viewport.camera_set",
             R"({"pivot":[1,0,-1],"yaw":30,"pitch":-25,"distance":12,"animate":false})");
    test::ok(editor, "selection.set", R"({"entities":["/Front"]})");
    gpu.frame();
    test::checkGolden("viewport-overlays", gpu.capture());

    test::ok(editor, "viewport.view", R"({"view":"top","animate":false})");
    gpu.frame();
    test::checkGolden("viewport-overlays-top", gpu.capture());
}

TEST_CASE(
    "the game view looks through the scene Camera at a fixed resolution and reads back colours and entities")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    test::ok(
        editor, "material.create",
        R"({"path":"assets:/materials/red.material","value":{"material":{"name":"Red","baseColorFactor":[1,0,0,1]}}})");
    test::ok(
        editor, "entity.create",
        R"({"name":"Red","components":{"illusion.Transform":{"position":[0,0,2]},)"
        R"("illusion.MeshRenderer":{"mesh":"builtin:/mesh/cube","material":"assets:/materials/red.material"}}})");
    test::ok(
        editor, "entity.create",
        R"({"name":"Camera","components":{"illusion.Transform":{"position":[0,0,10]},"illusion.Camera":{}}})");
    test::ok(editor, "viewport.set_aspect",
             R"({"viewport":"game","aspect":"fixed","width":160,"height":90})");
    test::ok(editor, "viewport.set_mode", R"({"viewport":"game","shading":"unlit"})");

    const JsonDocument list = test::ok(editor, "viewport.list");
    CHECK(list.root().pointer("/viewports/1/width").asU64() == 160u);
    CHECK(list.root().pointer("/viewports/1/sceneCamera/path").asString() ==
          std::optional<std::string_view>("/Camera"));

    // The panel is hidden: the readbacks render the viewport themselves.
    const JsonDocument shot = gpu.run("viewport.screenshot", R"({"viewport":"game"})");
    CHECK(shot.root().find("width").asU64() == 160u);
    CHECK(shot.root().find("height").asU64() == 90u);

    const JsonDocument projected =
        test::ok(editor, "viewport.project", R"({"viewport":"game","entity":"/Red"})");
    CHECK(projected.root().find("inside").asBool() == std::optional<bool>(true));
    const f64 x = projected.root().find("x").asF64().value_or(0.0);
    const f64 y = projected.root().find("y").asF64().value_or(0.0);
    CHECK(x == doctest::Approx(80.0).epsilon(0.02));
    CHECK(y == doctest::Approx(45.0).epsilon(0.02));
    const JsonDocument sample =
        gpu.run("viewport.sample", std::format(R"({{"viewport":"game","x":{},"y":{},"radius":2}})", x, y));
    const f64 hue = sample.root().find("hue").asF64().value_or(180.0);
    CHECK((hue < 25.0 || hue > 335.0));
    CHECK(sample.root().find("saturation").asF64().value_or(0.0) > 0.5);
    const JsonDocument picked =
        gpu.run("viewport.pick", std::format(R"({{"viewport":"game","x":{},"y":{}}})", x, y));
    CHECK(picked.root().pointer("/entity/path").asString() == std::optional<std::string_view>("/Red"));

    const JsonDocument boxed =
        gpu.run("viewport.pick_rect",
                R"({"viewport":"game","x":0,"y":0,"width":160,"height":90,"select":"replace"})");
    bool red = false;
    for (const JsonValue entity : boxed.root().find("entities").elements())
    {
        red = red || entity.find("path").asString() == std::optional<std::string_view>("/Red");
    }
    CHECK(red);
    CHECK(editor.selection().size() == boxed.root().find("entities").size());

    const JsonDocument stats = test::ok(editor, "render.stats", R"({"viewport":"game"})");
    CHECK(stats.root().pointer("/stats/visible").asU64().value_or(0) >= 1u);
    CHECK(stats.root().pointer("/stats/frames").asU64().value_or(0) >= 1u);
    CHECK(test::ok(editor, "render.diagnostics").root().find("validationErrors").asU64() == 0u);

    // Without a Camera there is no game view.
    test::ok(editor, "entity.destroy", R"({"entities":["/Camera"]})");
    CHECK(test::fails(editor, "viewport.screenshot", R"({"viewport":"game"})").kind ==
          ErrorKind::PreconditionFailed);
}

TEST_CASE("a paused game's view draws the same image however many frames its captures render")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    reflectPhysicsComponents();
    reflectAudioComponents();
    reflectParticleComponents();
    JobSystem jobs{JobSystemDesc{2, 1024}};
    PlaySession play(editor, PlaySessionDesc{.jobs = &jobs, .audioOutput = AudioOutput::Offline});
    test::ok(
        editor, "entity.create",
        R"({"name":"Camera","components":{"illusion.Transform":{"position":[0,0,10]},"illusion.Camera":{},)"
        R"("illusion.PostEffects":{"autoExposure":false,"grain":1.0}}})");
    test::ok(
        editor, "entity.create",
        R"({"name":"Sun","components":{"illusion.Transform":{},"illusion.DirectionalLight":{"intensity":1.0}}})");
    test::ok(editor, "viewport.set_aspect",
             R"({"viewport":"game","aspect":"fixed","width":160,"height":90})");
    test::ok(editor, "play.start", R"({"fixedStep":true})");
    test::ok(editor, "play.pause", R"({"paused":true})");
    // A running game builds its pipelines in the background: a capture renders until they are built.
    const auto screenshot = [&] {
        const JsonDocument doc = test::parseJson(R"({"viewport":"game"})");
        Expected<std::unique_ptr<RunningCommand>, CommandError> started =
            editor.startJson("viewport.screenshot", doc.root());
        REQUIRE(started.hasValue());
        std::optional<std::string> result;
        for (int i = 0; i < 1000 && !result; ++i)
        {
            gpu.service->render(false);
            gpu.device->waitIdle();
            gpu.service->waitIdle();
            Expected<std::optional<std::string>, CommandError> updated = started.value()->update();
            REQUIRE(updated.hasValue());
            result = *updated;
        }
        REQUIRE(result.has_value());
        const JsonDocument shot = test::parseJson(*result);
        return std::string(shot.root().find("_images")[0].find("data").asString().value_or(""));
    };

    // Each capture renders the paused instant again (as many times as loading takes); the film grain moves
    // only with the game's time.
    const std::string first = screenshot();
    REQUIRE_FALSE(first.empty());
    CHECK(screenshot() == first);
    CHECK(screenshot() == first);
    test::ok(editor, "play.step", R"({"steps":1})");
    CHECK(screenshot() != first);
    test::ok(editor, "play.stop");
}

TEST_CASE("the decals game code spawns are drawn in the views of the play World")
{
    GpuViewports gpu;
    EditorContext& editor = gpu.editor();
    reflectPhysicsComponents();
    reflectAudioComponents();
    reflectParticleComponents();
    std::filesystem::create_directories(gpu.fixture.directory.path / "project" / "assets" / "materials");
    std::ofstream(gpu.fixture.directory.path / "project" / "assets" / "materials" / "print.material")
        << R"({"format":"illusion.material","version":2,"shader":"builtin:/shader/decal",)"
           R"("material":{"name":"Print"},"parameters":{"baseColorFactor":[0,1,0,1]}})";
    JobSystem jobs{JobSystemDesc{2, 1024}};
    PlaySession play(editor, PlaySessionDesc{.jobs = &jobs, .audioOutput = AudioOutput::Offline});
    test::ok(editor, "entity.create",
             R"({"name":"Wall","components":{"illusion.Transform":{},)"
             R"("illusion.MeshRenderer":{"mesh":"builtin:/mesh/cube"}}})");
    test::ok(
        editor, "entity.create",
        R"({"name":"Camera","components":{"illusion.Transform":{"position":[0,0,4]},"illusion.Camera":{}}})");
    test::ok(editor, "viewport.set_aspect", R"({"viewport":"game","aspect":"fixed","width":64,"height":36})");
    test::ok(editor, "viewport.set_mode", R"({"viewport":"game","shading":"unlit"})");
    test::ok(editor, "play.start", R"({"fixedStep":true})");
    test::ok(editor, "play.pause", R"({"paused":true})");
    REQUIRE(play.game() != nullptr);

    // What a module does through DecalService: no Entity of the World refers to the material.
    DecalPool& decals = play.game()->decals();
    const Expected<DecalMaterial, DecalError> print =
        decals.material(AssetRef("assets:/materials/print.material"));
    REQUIRE(print.hasValue());
    REQUIRE(decals
                .spawn(DecalSpawn{
                    .material = *print, .position = Vec3(0.0f, 0.0f, 0.5f), .size = Vec3(2.0f, 2.0f, 0.4f)})
                .hasValue());
    test::ok(editor, "play.step", R"({"steps":1})");
    gpu.service->render(false);
    gpu.device->waitIdle();
    gpu.service->waitIdle();
    CHECK(decals.resolvedMaterial(*print) != MaterialHandle{});
    CHECK(gpu.sampleHue() == doctest::Approx(120.0).epsilon(0.1));
    test::ok(editor, "play.stop");
}

TEST_CASE("secondary viewports render with their own camera and close cleanly")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    const JsonDocument created = test::ok(editor, "viewport.create");
    const std::string id(created.root().find("id").asString().value_or(""));
    CHECK(id == "scene-2");
    test::ok(editor, "viewport.set_aspect",
             std::format(R"({{"viewport":"{}","aspect":"fixed","width":64,"height":48}})", id));
    test::ok(editor, "viewport.camera_set",
             std::format(R"({{"viewport":"{}","yaw":90,"animate":false}})", id));
    const JsonDocument shot = gpu.run("viewport.screenshot", std::format(R"({{"viewport":"{}"}})", id));
    CHECK(shot.root().find("width").asU64() == 64u);
    CHECK(test::ok(editor, "render.stats", std::format(R"({{"viewport":"{}"}})", id))
              .root()
              .pointer("/stats/frames")
              .asU64()
              .value_or(0) >= 1u);
    const u64 version = gpu.service->viewportsVersion();
    test::ok(editor, "viewport.close", std::format(R"({{"viewport":"{}"}})", id));
    CHECK(gpu.service->viewportsVersion() != version);
    gpu.frame();
    CHECK(test::ok(editor, "viewport.list").root().find("viewports").size() == 2);
}
TEST_CASE("readbacks finish while assets stream in without anyone waiting for the streamer")
{
    GpuViewports gpu;
    EditorContext& editor = gpu.editor();
    test::ok(
        editor, "material.create",
        R"({"path":"assets:/materials/red.material","value":{"material":{"name":"Red","baseColorFactor":[1,0,0,1]}}})");
    test::ok(
        editor, "entity.create",
        R"({"name":"Red","components":{"illusion.Transform":{"position":[0,0,0]},)"
        R"("illusion.MeshRenderer":{"mesh":"builtin:/mesh/cube","material":"assets:/materials/red.material"}}})");
    test::ok(
        editor, "entity.create",
        R"({"name":"Camera","components":{"illusion.Transform":{"position":[0,0,8]},"illusion.Camera":{}}})");
    test::ok(editor, "viewport.set_aspect", R"({"viewport":"game","aspect":"fixed","width":64,"height":36})");
    test::ok(editor, "viewport.set_mode", R"({"viewport":"game","shading":"unlit"})");

    // Regression: the viewports published streamed loads only when something called waitIdle(), so the
    // .material stayed Loading and readbacks (which wait for loads) never finished in a running editor.
    const JsonDocument doc = test::parseJson(R"({"viewport":"game","x":32,"y":18,"radius":1})");
    Expected<std::unique_ptr<RunningCommand>, CommandError> started =
        editor.startJson("viewport.sample", doc.root());
    REQUIRE(started.hasValue());
    std::optional<std::string> result;
    for (int i = 0; i < 100000 && !result; ++i)
    {
        gpu.service->render(false);
        gpu.device->waitIdle();
        Expected<std::optional<std::string>, CommandError> updated = started.value()->update();
        REQUIRE(updated.hasValue());
        result = *updated;
    }
    REQUIRE(result.has_value());
    const JsonDocument sample = test::parseJson(*result);
    const f64 hue = sample.root().find("hue").asF64().value_or(180.0);
    CHECK((hue < 25.0 || hue > 335.0));
    CHECK(sample.root().find("saturation").asF64().value_or(0.0) > 0.5);
}

TEST_CASE("an edited material file reloads in the viewports through asset.changed")
{
    editor::EditorContextOptions options;
    options.assetWatching = FileWatchBackend::Polling;
    options.assetPollInterval = 0.0;
    GpuViewports gpu(options);
    EditorContext& editor = gpu.editor();
    test::ok(
        editor, "material.create",
        R"({"path":"assets:/materials/paint.material","value":{"material":{"baseColorFactor":[1,0,0,1]}}})");
    test::ok(
        editor, "entity.create",
        R"({"name":"Painted","components":{"illusion.Transform":{"position":[0,0,0]},)"
        R"("illusion.MeshRenderer":{"mesh":"builtin:/mesh/cube","material":"assets:/materials/paint.material"}}})");
    test::ok(
        editor, "entity.create",
        R"({"name":"Camera","components":{"illusion.Transform":{"position":[0,0,8]},"illusion.Camera":{}}})");
    test::ok(editor, "viewport.set_aspect", R"({"viewport":"game","aspect":"fixed","width":64,"height":36})");
    test::ok(editor, "viewport.set_mode", R"({"viewport":"game","shading":"unlit"})");
    const f64 red = gpu.sampleHue();
    CHECK((red < 25.0 || red > 335.0));

    // An artist saves the material in another program: the catalog notices it, endFrame() posts
    // asset.changed, and the viewports reload the material in place.
    REQUIRE(editor.assets().scanned());
    std::ofstream(gpu.fixture.directory.path / "project" / "assets" / "materials" / "paint.material")
        << R"({"format":"illusion.material","version":1,"material":{"name":"Green","baseColorFactor":[0,1,0,1]}})";
    editor.endFrame(0.016);
    const f64 green = gpu.sampleHue();
    CHECK(green > 95.0);
    CHECK(green < 145.0);
}

TEST_CASE("changed import settings and asset.reimport import a texture again in the viewports")
{
    editor::EditorContextOptions options;
    options.assetWatching = FileWatchBackend::Polling;
    options.assetPollInterval = 0.0;
    GpuViewports gpu(options);
    EditorContext& editor = gpu.editor();
    // Orange: green is 128 of 255, which is 0.22 when decoded as sRGB and 0.5 when read as linear data.
    REQUIRE(editor.files().writeFile("assets:/textures/tint.png",
                                     encodePng(makeSolidImage(4, 4, Vec4(1.0f, 128.0f / 255.0f, 0.0f, 1.0f),
                                                              ImageFormat::RGBA8))) == FileError::None);
    test::ok(editor, "material.create",
             R"({"path":"assets:/materials/tint.material","value":{"textures":)"
             R"({"baseColor":"assets:/textures/tint.png"}}})");
    test::ok(
        editor, "entity.create",
        R"({"name":"Tinted","components":{"illusion.Transform":{"position":[0,0,0]},)"
        R"("illusion.MeshRenderer":{"mesh":"builtin:/mesh/cube","material":"assets:/materials/tint.material"}}})");
    test::ok(
        editor, "entity.create",
        R"({"name":"Camera","components":{"illusion.Transform":{"position":[0,0,8]},"illusion.Camera":{}}})");
    test::ok(editor, "viewport.set_aspect", R"({"viewport":"game","aspect":"fixed","width":64,"height":36})");
    test::ok(editor, "viewport.set_mode", R"({"viewport":"game","shading":"unlit"})");
    const f64 srgb = gpu.sampleHue();
    CHECK(srgb > 5.0);
    CHECK(srgb < 40.0);

    // The sidecar changes the import: the catalog reports the texture as modified, the viewports reload it,
    // and the stale cache entry (its sidecar is one of its sources) imports again as linear data.
    REQUIRE(editor.assets().scanned());
    test::ok(editor, "asset.set_import_settings",
             R"({"path":"assets:/textures/tint.png","value":{"texture":{"colorSpace":"linear"}}})");
    editor.endFrame(0.016);
    const f64 linear = gpu.sampleHue();
    CHECK(linear > srgb + 8.0);

    // A forced reimport changes nothing visible and leaks nothing; undo brings the sRGB import back.
    for (int i = 0; i < 3; ++i)
    {
        test::ok(editor, "asset.reimport", R"({"path":"assets:/textures"})");
        editor.endFrame(0.016);
        CHECK(gpu.sampleHue() == doctest::Approx(linear).epsilon(0.02));
    }
    test::ok(editor, "history.undo");
    editor.endFrame(0.016);
    CHECK(gpu.sampleHue() == doctest::Approx(srgb).epsilon(0.02));
}

TEST_CASE("closing a viewport with readbacks in flight frees their slots for the other viewports")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    const JsonDocument created = test::ok(editor, "viewport.create");
    const std::string id(created.root().find("id").asString().value_or(""));
    test::ok(editor, "viewport.set_aspect",
             std::format(R"({{"viewport":"{}","aspect":"fixed","width":32,"height":32}})", id));
    // Fill the readback ring (four slots) with copies of the secondary viewport, then close it.
    const JsonDocument params = test::parseJson(std::format(R"({{"viewport":"{}"}})", id));
    std::vector<std::unique_ptr<RunningCommand>> shots;
    for (int i = 0; i < 4; ++i)
    {
        Expected<std::unique_ptr<RunningCommand>, CommandError> started =
            editor.startJson("viewport.screenshot", params.root());
        REQUIRE(started.hasValue());
        shots.push_back(std::move(started.value()));
    }
    gpu.service->render(false);
    test::ok(editor, "viewport.close", std::format(R"({{"viewport":"{}"}})", id));
    for (const std::unique_ptr<RunningCommand>& shot : shots)
    {
        // Each one has finished: with the image copied before the close, or failed by it.
        const Expected<std::optional<std::string>, CommandError> updated = shot->update();
        CHECK((!updated.hasValue() || updated->has_value()));
    }
    const JsonDocument shot = gpu.run("viewport.screenshot", R"({"viewport":"scene"})");
    CHECK(shot.root().find("width").asU64().value_or(0) > 0u);
}

TEST_CASE("the entity under a resting cursor is highlighted and reported, the background clears it")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    const JsonDocument projected = test::ok(editor, "viewport.project", R"({"entity":"/Side"})");
    const Vec2 pixel(static_cast<f32>(projected.root().find("x").asF64().value_or(0.0)),
                     static_cast<f32>(projected.root().find("y").asF64().value_or(0.0)));
    const auto hover = [&](Vec2 cursor) {
        ViewportFrame drawn;
        for (int i = 0; i < 4; ++i)
        {
            ViewportInput input;
            input.hovered = true;
            input.cursor = cursor;
            input.deltaSeconds = 1.0f / 60.0f;
            drawn = gpu.service->frame("scene", kSize, input, ViewportStyle{});
            gpu.service->render(true);
            gpu.device->waitIdle();
            gpu.service->waitIdle();
        }
        return drawn;
    };
    const Image before = gpu.capture();
    const ViewportFrame over = hover(pixel);
    REQUIRE_FALSE(over.hovered.isNull());
    CHECK(editor.entities().pathOf(over.hovered) == "/Side");
    // The highlight draws an outline the image did not have.
    CHECK(gpu.capture().data != before.data);
    CHECK(hover(Vec2(2.0f, 2.0f)).hovered.isNull());

    // Hover off: nothing is read.
    test::ok(editor, "viewport.set_overlays", R"({"hover":false})");
    CHECK(hover(pixel).hovered.isNull());
}

TEST_CASE("nav.debug draws the navmesh and its tiles in the Scene view and matches the golden image")
{
    GpuViewports gpu;
    EditorContext& editor = gpu.editor();
    test::ok(
        editor, "entity.create",
        R"({"name":"Ground","components":{"illusion.Transform":{"position":[0,-0.25,0]},)"
        R"("illusion.RigidBody":{"motionType":"Static"},"illusion.Collider":{"halfExtents":[10,0.25,10]}}})");
    test::ok(
        editor, "entity.create",
        R"({"name":"Wall","components":{"illusion.Transform":{"position":[0,1,-3.5]},)"
        R"("illusion.RigidBody":{"motionType":"Static"},"illusion.Collider":{"halfExtents":[0.5,1,6.5]}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Yard","components":{"illusion.Transform":{"position":[0,1,0]},)"
             R"("illusion.NavMeshSurface":{"size":[20,4,20],"agentRadius":0.5,)"
             R"("build":{"cellSize":0.5,"tileSize":20}}}})");
    test::ok(editor, "viewport.set_overlays", R"({"grid":false})");
    test::ok(editor, "viewport.set_mode", R"({"shading":"unlit"})");
    test::ok(editor, "viewport.camera_set",
             R"({"pivot":[0,0,0],"yaw":20,"pitch":-55,"distance":30,"animate":false})");
    gpu.frame();
    const Image without = gpu.capture();
    test::ok(editor, "nav.debug", R"({"enabled":true,"tiles":true})");
    test::ok(editor, "nav.status", "{}");
    gpu.frame();
    const Image with = gpu.capture();
    CHECK(test::compareImages(with, without).differentFraction > 0.001);
    test::checkGolden("viewport-navigation", with);
    test::ok(editor, "nav.debug", R"({"enabled":false})");
    gpu.frame();
    CHECK(test::compareImages(gpu.capture(), without).differentFraction < 0.001);
}

TEST_CASE(
    "the skeleton visualiser draws a selected Animator's bones, IK targets, springs and ragdoll (golden)")
{
    GpuViewports gpu;
    EditorContext& editor = gpu.editor();
    test::installAnimationAssets(editor);
    test::installShowcaseAsset(editor, "models/strider.gltf", "assets:/models/strider.gltf");
    test::ok(editor, "entity.create",
             R"({"name":"Strider","components":{"illusion.Transform":{"rotation":[0,0.3826834,0,0.9238795]},)"
             R"("illusion.MeshRenderer":{"mesh":"assets:/models/strider.gltf#mesh/0"},)"
             R"("illusion.Animator":{"skeleton":"assets:/models/strider.gltf#skin/0",)"
             R"("clip":"assets:/models/strider.gltf#animation/idle"},)"
             R"("illusion.LookAt":{"joint":"head","point":[-0.6,1.6,0.8]},)"
             R"("illusion.SpringBone":{"root":"spine","radius":0.05},)"
             R"("illusion.Ragdoll":{"profile":"assets:/animations/strider.ragdoll"}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Leg","parent":"/Strider","components":{"illusion.TwoBoneIk":{"joint":"foot_r",)"
             R"("point":[0.5,0.2,0.4],"polePoint":[0.2,0.5,1]}}})");
    test::ok(editor, "viewport.set_overlays", R"({"grid":false,"selectionOutline":false})");
    test::ok(editor, "viewport.set_mode", R"({"shading":"unlit"})");
    test::ok(editor, "viewport.camera_set",
             R"({"pivot":[0,0.9,0],"yaw":30,"pitch":-15,"distance":2.6,"animate":false})");
    for (int i = 0; i < 4; ++i)
    {
        gpu.frame();
    }
    const Image without = gpu.capture();
    test::ok(editor, "selection.set", R"({"entities":["/Strider"]})");
    test::ok(editor, "viewport.set_overlays", R"({"visualisers":{"skeleton":false}})");
    gpu.frame();
    const Image hidden = gpu.capture();
    CHECK(test::compareImages(hidden, without).differentFraction < 0.001);
    test::ok(editor, "viewport.set_overlays", R"({"visualisers":{"skeleton":true}})");
    gpu.frame();
    const Image with = gpu.capture();
    CHECK(test::compareImages(with, without).differentFraction > 0.001);
    CHECK(gpu.service->stats().visualisers >= 1);
    test::checkGolden("viewport-skeleton", with);
}

TEST_CASE("a Decal shows its box and projection arrow in the Scene view, brighter when selected (golden)")
{
    GpuViewports gpu;
    EditorContext& editor = gpu.editor();
    test::ok(
        editor, "entity.create",
        R"({"name":"Floor","components":{"illusion.Transform":{"position":[0,-0.25,0],"scale":[8,0.5,8]},)"
        R"("illusion.MeshRenderer":{"mesh":"builtin:/mesh/cube"}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Scorch","components":{"illusion.Transform":{"position":[-1.5,0,0.5],)"
             R"("rotation":[-0.7071068,0,0,0.7071068]},"illusion.Decal":{"size":[2,2,0.6]}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Sign","components":{"illusion.Transform":{"position":[2,1,-1.5],)"
             R"("rotation":[0,0.2588190,0,0.9659258]},"illusion.Decal":{"size":[1.6,1,0.5]}}})");
    test::ok(editor, "viewport.set_overlays", R"({"grid":false,"selectionOutline":false})");
    test::ok(editor, "viewport.set_mode", R"({"shading":"unlit"})");
    test::ok(editor, "viewport.camera_set",
             R"({"pivot":[0,0.3,0],"yaw":30,"pitch":-35,"distance":9,"animate":false})");
    for (int i = 0; i < 4; ++i)
    {
        gpu.frame();
    }
    const Image without = gpu.capture();
    CHECK(gpu.service->stats().visualisers == 0);

    // The selected decal alone, then every decal with the selected one in the brighter colour.
    test::ok(editor, "selection.set", R"({"entities":["/Scorch"]})");
    test::ok(editor, "viewport.set_overlays", R"({"visualisers":{"decals":false}})");
    gpu.frame();
    CHECK(test::compareImages(gpu.capture(), without).differentFraction < 0.001);
    test::ok(editor, "viewport.set_overlays", R"({"visualisers":{"decals":true}})");
    gpu.frame();
    CHECK(gpu.service->stats().visualisers == 1);
    const Image selected = gpu.capture();
    CHECK(test::compareImages(selected, without).differentFraction > 0.001);
    test::ok(editor, "viewport.set_overlays", R"({"visualiserScope":"all"})");
    gpu.frame();
    CHECK(gpu.service->stats().visualisers == 2);
    const Image all = gpu.capture();
    CHECK(test::compareImages(all, selected).differentFraction > 0.0005);
    test::checkGolden("viewport-decals", all);
    CHECK(test::ok(editor, "render.diagnostics").root().find("validationErrors").asU64() == 0u);
}

TEST_CASE("a selected Camera shows its frustum, icon and picture-in-picture view")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    test::ok(
        editor, "entity.create",
        R"({"name":"Eye","components":{"illusion.Transform":{"position":[0,0,6]},"illusion.Camera":{}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Lamp","components":{"illusion.Transform":{"position":[-2,1,0]},)"
             R"("illusion.PointLight":{"range":2}}})");
    test::ok(editor, "viewport.camera_set",
             R"({"pivot":[0,0,0],"yaw":90,"pitch":-20,"distance":16,"animate":false})");
    gpu.frame();
    CHECK(gpu.service->stats().visualisers == 0);
    CHECK(gpu.service->stats().previews == 0);
    const Image unselected = gpu.capture();

    test::ok(editor, "selection.set", R"({"entities":["/Eye"]})");
    gpu.frame();
    CHECK(gpu.service->stats().visualisers == 1);
    CHECK(gpu.service->stats().previews == 1);
    const ViewportFrame drawn = gpu.service->frame("scene", kSize, ViewportInput{}, ViewportStyle{});
    CHECK(drawn.preview != 0);
    CHECK(drawn.previewSize.x >= 128u);
    CHECK(editor.entities().pathOf(drawn.previewCamera) == "/Eye");
    bool eye = false;
    bool lamp = false;
    for (const ViewportIcon& icon : drawn.icons)
    {
        const std::string path = editor.entities().pathOf(icon.entity);
        eye = eye || (path == "/Eye" && icon.kind == ViewportIconKind::Camera && icon.selected);
        lamp = lamp || (path == "/Lamp" && icon.kind == ViewportIconKind::PointLight && !icon.selected);
    }
    CHECK((eye && lamp));
    gpu.service->render(true);
    gpu.device->waitIdle();
    CHECK(gpu.capture().data != unselected.data);

    // Every entity's visualisers, then none; icons off.
    test::ok(editor, "viewport.set_overlays",
             R"({"visualiserScope":"all","icons":false,"cameraPreview":false})");
    gpu.frame();
    CHECK(gpu.service->stats().visualisers == 2);
    CHECK(gpu.service->stats().previews == 0);
    CHECK(gpu.service->frame("scene", kSize, ViewportInput{}, ViewportStyle{}).icons.empty());
    gpu.service->render(true);
    test::ok(editor, "viewport.set_overlays", R"({"visualisers":{"lights":false,"cameras":false}})");
    gpu.frame();
    CHECK(gpu.service->stats().visualisers == 0);
}

TEST_CASE("a virtual camera shows its frustum in the Scene view and camera.preview moves the game view")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    test::ok(
        editor, "entity.create",
        R"({"name":"Eye","components":{"illusion.Transform":{"position":[0,0,10]},"illusion.Camera":{}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Rig","components":{"illusion.Transform":{"position":[6,0,10]},)"
             R"("illusion.VirtualCamera":{"priority":10}}})");
    test::ok(editor, "viewport.set_aspect",
             R"({"viewport":"game","aspect":"fixed","width":160,"height":90})");
    test::ok(editor, "viewport.set_mode", R"({"viewport":"game","shading":"unlit"})");
    test::ok(editor, "viewport.camera_set",
             R"({"pivot":[3,0,8],"yaw":40,"pitch":-35,"distance":14,"animate":false})");
    gpu.frame();
    CHECK(gpu.service->stats().visualisers == 0);

    // Selected, the virtual camera draws a frustum; without the camera visualiser it does not.
    test::ok(editor, "selection.set", R"({"entities":["/Rig"]})");
    test::ok(editor, "viewport.set_overlays",
             R"({"selectionOutline":false,"visualisers":{"cameras":false}})");
    gpu.frame();
    CHECK(gpu.service->stats().visualisers == 0);
    const Image without = gpu.capture();
    test::ok(editor, "viewport.set_overlays", R"({"visualisers":{"cameras":true}})");
    gpu.frame();
    CHECK(gpu.service->stats().visualisers == 1);
    CHECK(test::compareImages(gpu.capture(), without).differentFraction > 0.0005);

    // The game view looks through the main Camera; the preview moves it to the virtual camera, which stands
    // 6 m to the side, so the cube at the origin leaves the centre.
    const auto projectedX = [&] {
        const JsonDocument doc =
            test::ok(editor, "viewport.project", R"({"viewport":"game","entity":"/Front"})");
        return doc.root().find("x").asF64().value_or(-1.0);
    };
    CHECK(projectedX() == doctest::Approx(80.0).epsilon(0.02));
    test::ok(editor, "camera.preview", R"({"entity":"/Rig"})");
    CHECK(test::ok(editor, "viewport.list").root().pointer("/viewports/1/sceneCamera/path").asString() ==
          std::optional<std::string_view>("/Rig"));
    CHECK(projectedX() < 40.0);
    const JsonDocument shot = gpu.run("viewport.screenshot", R"({"viewport":"game"})");
    CHECK(shot.root().find("width").asU64() == 160u);

    // The previewed camera needs no main Camera.
    test::ok(editor, "entity.destroy", R"({"entities":["/Eye"]})");
    CHECK(gpu.run("viewport.screenshot", R"({"viewport":"game"})").root().find("height").asU64() == 90u);
    test::ok(editor, "camera.preview", R"({"clear":true})");
    CHECK(test::fails(editor, "viewport.screenshot", R"({"viewport":"game"})").kind ==
          ErrorKind::PreconditionFailed);
    CHECK(test::ok(editor, "render.diagnostics").root().find("validationErrors").asU64() == 0u);
}

TEST_CASE(
    "the circle of confusion shading mode colours the blur of the game view and camera.focus sharpens it")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    test::ok(editor, "entity.create",
             R"({"name":"Camera","components":{"illusion.Transform":{"position":[0,0,10]},)"
             R"("illusion.Camera":{"fovY":0.28,"fStop":1.4,"focusDistance":3}}})");
    test::ok(editor, "entity.create", R"({"name":"Lens","components":{"illusion.DepthOfField":{}}})");
    test::ok(editor, "viewport.set_aspect",
             R"({"viewport":"game","aspect":"fixed","width":160,"height":90})");
    test::ok(editor, "viewport.set_mode", R"({"viewport":"game","shading":"circleOfConfusion"})");
    const auto sample = [&] {
        return gpu.run("viewport.sample", R"({"viewport":"game","x":80,"y":45,"radius":2})");
    };

    // The cube is 9.5 m away and the focus 3 m: far blur, orange.
    JsonDocument far = sample();
    CHECK(far.root().find("hue").asF64().value_or(-1.0) == doctest::Approx(30.0).epsilon(0.5));
    CHECK(far.root().find("saturation").asF64().value_or(0.0) > 0.5);

    // Focused on the cube's front face the blur is gone: black.
    test::ok(editor, "camera.focus", R"({"entity":"/Camera","distance":9.5})");
    const JsonDocument sharp = sample();
    CHECK(sharp.root().find("value").asF64().value_or(1.0) < 0.15);
    test::ok(editor, "history.undo");
    far = sample();
    CHECK(far.root().find("saturation").asF64().value_or(0.0) > 0.5);
    CHECK(test::ok(editor, "render.diagnostics").root().find("validationErrors").asU64() == 0u);
}

TEST_CASE("the Scene view draws the focus plane of a selected camera")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    test::ok(
        editor, "entity.create",
        R"({"name":"Eye","components":{"illusion.Transform":{"position":[0,0,6]},"illusion.Camera":{"focusDistance":4}}})");
    test::ok(editor, "viewport.camera_set",
             R"({"pivot":[0,0,0],"yaw":90,"pitch":-20,"distance":16,"animate":false})");
    test::ok(editor, "viewport.set_overlays", R"({"selectionOutline":false,"icons":false})");
    test::ok(editor, "selection.set", R"({"entities":["/Eye"]})");
    gpu.frame();
    const Image near = gpu.capture();
    test::ok(editor, "camera.focus", R"({"entity":"/Eye","distance":12})");
    gpu.frame();
    CHECK(test::compareImages(gpu.capture(), near).differentFraction > 0.0005);
    CHECK(test::ok(editor, "render.diagnostics").root().find("validationErrors").asU64() == 0u);
}

TEST_CASE("mesh bounds follow the scene and drop to ground lands an entity on the floor below it")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    test::ok(
        editor, "entity.create",
        R"({"name":"Floor","components":{"illusion.Transform":{"position":[0,-3,0],"scale":[20,0.5,20]},)"
        R"("illusion.MeshRenderer":{"mesh":"builtin:/mesh/cube"}}})");
    test::ok(
        editor, "entity.create",
        R"({"name":"Crate","components":{"illusion.Transform":{"position":[6,5,1],)"
        R"("rotation":[0,0.3826834,0,0.9238795]},"illusion.MeshRenderer":{"mesh":"builtin:/mesh/cube"}}})");
    for (int i = 0; i < 3; ++i)
    {
        gpu.frame();
    }
    const auto boundsOf = [&](std::string_view path) {
        std::vector<ViewportBounds> meshes;
        gpu.service->meshBounds(meshes);
        CHECK(meshes.size() == 5);
        for (const ViewportBounds& mesh : meshes)
        {
            if (editor.entities().pathOf(mesh.entity) == path)
            {
                return mesh.bounds;
            }
        }
        FAIL("no bounds for " << path);
        return Aabb{};
    };
    const Aabb front = boundsOf("/Front");
    CHECK(front.isValid());
    CHECK(glm::length(front.center()) < 1e-4f);

    test::ok(editor, "transform.drop_to_ground", R"({"entities":["/Crate"]})");
    const Aabb floor = boundsOf("/Floor");
    const Aabb crate = boundsOf("/Crate");
    CHECK(crate.min.y == doctest::Approx(floor.max.y).epsilon(1e-4));
    CHECK(crate.center().x == doctest::Approx(6.0f));

    // Hidden entities have no bounds: with the floor hidden the crate falls to the ground plane.
    test::ok(editor, "view.set_entities", R"({"entities":["/Floor"],"hidden":true})");
    test::ok(editor, "transform.drop_to_ground", R"({"entities":["/Crate"]})");
    std::vector<ViewportBounds> meshes;
    gpu.service->meshBounds(meshes);
    CHECK(meshes.size() == 4);
    for (const ViewportBounds& mesh : meshes)
    {
        if (editor.entities().pathOf(mesh.entity) == "/Crate")
        {
            CHECK(std::abs(mesh.bounds.min.y) < 1e-4f);
        }
    }
    gpu.frame();
}

TEST_CASE("surface snap lands on a tilted plane with its normal, and vertex snap on a cube corner")
{
    GpuViewports gpu;
    buildScene(gpu);
    EditorContext& editor = gpu.editor();
    // A ramp through the origin turned 30 degrees about z, under the Front cube; seen from above the front.
    test::ok(
        editor, "entity.create",
        R"({"name":"Ramp","components":{"illusion.Transform":{"scale":[10,1,10],)"
        R"("rotation":[0,0,0.2588190,0.9659258]},"illusion.MeshRenderer":{"mesh":"builtin:/mesh/plane"},)"
        // Dense grass: things are placed on the ground, not on its tufts.
        R"("illusion.Grass":{"mesh":"builtin:/mesh/cube","density":60,"minScale":0.2,"maxScale":0.2,)"
        R"("slopeLimit":1.2}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Crate","components":{"illusion.Transform":{"position":[0,4,0]}}})");
    test::ok(editor, "viewport.camera_set",
             R"({"pivot":[0,0,0],"yaw":0,"pitch":-40,"distance":8,"animate":false})");
    for (int i = 0; i < 3; ++i)
    {
        gpu.frame();
    }
    const Vec3 normal(-0.5f, 0.8660254f, 0.0f);
    const auto vec3Of = [](const JsonValue& value) {
        return Vec3(static_cast<f32>(value[0].asF64().value_or(0.0)),
                    static_cast<f32>(value[1].asF64().value_or(0.0)),
                    static_cast<f32>(value[2].asF64().value_or(0.0)));
    };

    // Under the centre of the image lies the Front cube; left out, the ramp is below it.
    const JsonDocument covered = gpu.run("viewport.snap", R"({"x":160,"y":90,"to":"surface"})");
    CHECK(covered.root().pointer("/entity/path").asString().value_or("") == "/Front");
    const JsonDocument snapped =
        gpu.run("viewport.snap", R"({"x":160,"y":90,"to":"surface","exclude":["/Front"]})");
    const JsonValue root = snapped.root();
    REQUIRE(root.find("hit").asBool().value_or(false));
    CHECK(root.find("kind").asString().value_or("") == "surface");
    CHECK(root.pointer("/entity/path").asString().value_or("") == "/Ramp");
    const Vec3 position = vec3Of(root.find("position"));
    CHECK(std::abs(glm::dot(position, normal)) < 2e-3f);
    CHECK(glm::length(position) < 0.1f);
    CHECK(glm::dot(vec3Of(root.find("normal")), normal) > 0.999f);

    // Placing an entity with the snapped position and rotation lands it on the plane, standing on its normal.
    const JsonValue rotation = root.find("rotation");
    test::ok(editor, "transform.set",
             std::format(R"({{"entities":["/Crate"],"position":[{},{},{}],"rotation":[{},{},{},{}]}})",
                         position.x, position.y, position.z, rotation[0].asF64().value_or(0.0),
                         rotation[1].asF64().value_or(0.0), rotation[2].asF64().value_or(0.0),
                         rotation[3].asF64().value_or(1.0)));
    const JsonDocument placed = test::ok(editor, "transform.get", R"({"entity":"/Crate"})");
    const JsonValue turned = placed.root().find("rotation");
    const Quat crate(
        static_cast<f32>(turned[3].asF64().value_or(1.0)), static_cast<f32>(turned[0].asF64().value_or(0.0)),
        static_cast<f32>(turned[1].asF64().value_or(0.0)), static_cast<f32>(turned[2].asF64().value_or(0.0)));
    CHECK(glm::dot(crate * Vec3(0.0f, 1.0f, 0.0f), normal) > 0.999f);
    CHECK(std::abs(glm::dot(vec3Of(placed.root().find("position")), normal)) < 2e-3f);

    // The top front right corner of the Side cube, a few pixels off.
    const std::vector<ViewportInfo> views = gpu.service->viewports();
    const ViewportInfo& scene = views.front();
    REQUIRE(scene.id == "scene");
    const Vec3 corner(3.5f, 0.5f, 0.5f);
    const ViewportPoint point = projectToViewport(scene.projection * scene.view, scene.size, corner);
    REQUIRE(point.inside);
    const JsonDocument vertex =
        gpu.run("viewport.snap", std::format(R"({{"x":{},"y":{},"to":"vertex"}})", point.pixel.x - 3.0f,
                                             point.pixel.y + 2.0f));
    REQUIRE(vertex.root().find("hit").asBool().value_or(false));
    CHECK(vertex.root().pointer("/entity/path").asString().value_or("") == "/Side");
    CHECK(glm::length(vec3Of(vertex.root().find("position")) - corner) < 1e-4f);
    // Far from every vertex there is none, and "any" then finds the surface.
    const JsonDocument none = gpu.run("viewport.snap", R"({"x":160,"y":170,"to":"vertex","tolerance":2})");
    CHECK(!none.root().find("hit").asBool().value_or(true));
    const JsonDocument any =
        gpu.run("viewport.snap", R"({"x":160,"y":170,"exclude":["/Front"],"tolerance":2})");
    CHECK(any.root().find("kind").asString().value_or("") == "surface");
    CHECK(any.root().pointer("/entity/path").asString().value_or("") == "/Ramp");
    gpu.frame();
}

TEST_CASE("selected probes and volumes show their boxes in the Scene view (golden)")
{
    GpuViewports gpu;
    EditorContext& editor = gpu.editor();
    test::ok(
        editor, "entity.create",
        R"({"name":"Floor","components":{"illusion.Transform":{"position":[0,-0.25,0],"scale":[8,0.5,8]},)"
        R"("illusion.MeshRenderer":{"mesh":"builtin:/mesh/cube"}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Hall","components":{"illusion.Transform":{"position":[-1.5,1.5,0]},)"
             R"("illusion.ReflectionProbe":{"size":[4,3,5],"blendDistance":0.5}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Hall Light","components":{"illusion.Transform":{"position":[1.5,1.5,0]},)"
             R"("illusion.IrradianceVolume":{"size":[4,3,5],"probeCounts":[3,2,3]}}})");
    test::ok(editor, "viewport.set_overlays", R"({"grid":false,"selectionOutline":false})");
    test::ok(editor, "viewport.set_mode", R"({"shading":"unlit"})");
    test::ok(editor, "viewport.camera_set",
             R"({"pivot":[0,1,0],"yaw":30,"pitch":-30,"distance":11,"animate":false})");
    for (int i = 0; i < 4; ++i)
    {
        gpu.frame();
    }
    const Image without = gpu.capture();
    CHECK(gpu.service->stats().visualisers == 0);

    test::ok(editor, "selection.set", R"({"entities":["/Hall Light"]})");
    test::ok(editor, "viewport.set_overlays", R"({"visualisers":{"probes":false}})");
    gpu.frame();
    CHECK(test::compareImages(gpu.capture(), without).differentFraction < 0.001);
    test::ok(editor, "viewport.set_overlays", R"({"visualisers":{"probes":true}})");
    gpu.frame();
    CHECK(gpu.service->stats().visualisers == 1);
    const Image selected = gpu.capture();
    CHECK(test::compareImages(selected, without).differentFraction > 0.001);
    test::ok(editor, "viewport.set_overlays", R"({"visualiserScope":"all"})");
    gpu.frame();
    CHECK(gpu.service->stats().visualisers == 2);
    const Image all = gpu.capture();
    CHECK(test::compareImages(all, selected).differentFraction > 0.0005);
    test::checkGolden("viewport-probes", all);
    CHECK(test::ok(editor, "render.diagnostics").root().find("validationErrors").asU64() == 0u);
}

TEST_CASE(
    "probe.bake captures the edit scene in the viewport, writes decodable files and the debug views draw")
{
    GpuViewports gpu;
    EditorContext& editor = gpu.editor();
    test::ok(
        editor, "entity.create",
        R"({"name":"Floor","components":{"illusion.Transform":{"position":[0,-0.25,0],"scale":[8,0.5,8]},)"
        R"("illusion.MeshRenderer":{"mesh":"builtin:/mesh/cube"}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Hall","components":{"illusion.Transform":{"position":[0,1.5,0]},)"
             R"("illusion.ReflectionProbe":{"size":[6,3,6]}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Hall Light","components":{"illusion.Transform":{"position":[0,1.5,0]},)"
             R"("illusion.IrradianceVolume":{"size":[6,3,6],"probeCounts":[2,2,2]}}})");
    test::ok(editor, "viewport.set_overlays", R"({"grid":false,"selectionOutline":false})");
    test::ok(editor, "viewport.camera_set",
             R"({"pivot":[0,1,0],"yaw":30,"pitch":-25,"distance":9,"animate":false})");
    gpu.frame();

    const JsonDocument baked = gpu.run("probe.bake", R"({"bounces":1})");
    CHECK(baked.root().find("reflectionProbes").asU64() == 1u);
    CHECK(baked.root().find("irradianceVolumes").asU64() == 1u);
    CHECK(baked.root().find("skipped").asU64() == 0u);
    const JsonDocument listed = test::ok(editor, "probe.list");
    CHECK(listed.root().find("needBake").asU64() == 0u);
    const std::string_view reflectionPath = listed.root().pointer("/probes/0/data").asString().value_or("");
    REQUIRE(reflectionPath.starts_with("assets:/probes/"));

    std::vector<std::byte> bytes;
    REQUIRE(editor.files().readFile(std::string(reflectionPath), bytes) == FileError::None);
    const Expected<ProbeData, ProbeDataError> decoded = decodeProbeData(bytes);
    REQUIRE(decoded.hasValue());
    CHECK(decoded->kind == ProbeKind::Reflection);
    CHECK(decoded->size == Vec3(6.0f, 3.0f, 6.0f));

    // The debug views differ from the lit view and from each other.
    test::ok(editor, "viewport.set_mode", R"({"shading":"lit"})");
    gpu.frame();
    const Image lit = gpu.capture();
    test::ok(editor, "viewport.set_mode", R"({"shading":"reflectionProbes"})");
    gpu.frame();
    const Image coverage = gpu.capture();
    test::ok(editor, "viewport.set_mode", R"({"shading":"irradianceProbes"})");
    gpu.frame();
    const Image irradiance = gpu.capture();
    CHECK(test::compareImages(coverage, lit).differentFraction > 0.05);
    CHECK(test::compareImages(irradiance, lit).differentFraction > 0.05);
    CHECK(test::compareImages(coverage, irradiance).differentFraction > 0.05);

    // A viewport asked to capture again keeps rendering without validation errors.
    CHECK(test::ok(editor, "probe.refresh").root().find("probes").asU64() == 1u);
    gpu.frame();
    gpu.frame();
    CHECK(test::ok(editor, "render.diagnostics").root().find("validationErrors").asU64() == 0u);
}
