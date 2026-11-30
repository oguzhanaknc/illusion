// Motion blur in the renderer (docs/adr/0067-cinematic-post-effects.md): moving, spinning and skinned objects
// blur along their motion before a still camera, a turning camera blurs everything or only what moves with
// cameraBlur, still scenes and scenes without a MotionBlur are unchanged, a cut frame and the first frame do
// not blur, TAA's history is untouched, frames repeat byte for byte and the quality levels blur alike. The
// scene is emissive cubes and a lit skinned strip before a checkerboard wall. Every test checks that the
// validation layers report nothing.

#include "TestSupport.hpp"
#include "assets/AssetTestProject.hpp"

#include <illusion/animation/AnimationComponents.hpp>
#include <illusion/animation/AnimationWorld.hpp>
#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/assets/Image.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/CinematicEffects.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/ReadbackRing.hpp>
#include <illusion/render/RenderAssets.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <doctest/doctest.h>

#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <numbers>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace illusion;

namespace
{

constexpr u32 kSize = 192;
constexpr f32 kFullShutter = 2.0f * std::numbers::pi_v<f32>;

SceneRendererDesc description(bool temporal = false)
{
    SceneRendererDesc desc;
    desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
    desc.clearColor = Vec4(0, 0, 0, 1);
    desc.ambient = Vec3(0.2f);
    desc.shadows.resolution = 256;
    desc.post.temporalAntiAliasing.enabled = temporal;
    desc.post.bloom.enabled = false;
    desc.post.ambientOcclusion.enabled = false;
    return desc;
}

// A device, the asset pipeline for the skinned strip, a renderer and a square target; the camera at the
// origin looking along -z, turned by `yaw`. Only one device exists at a time.
struct Fixture
{
    std::unique_ptr<RenderDevice> device =
        RenderDevice::create({.validation = ValidationMode::Enabled, .headless = true});
    struct Reflected
    {
        Reflected()
        {
            reflectCoreComponents();
            reflectRenderComponents();
            registerAnimationComponents(ComponentRegistry::instance());
        }
    } reflected;
    test::AssetProject project;
    JobSystem jobs{JobSystemDesc{2, 256}};
    AssetStreamer streamer{project.files, jobs};
    std::unique_ptr<RenderResources> resources;
    std::unique_ptr<RenderAssetCache> cache;
    std::unique_ptr<RenderAssetResolver> resolver;
    std::unique_ptr<ReadbackRing> ring;
    std::unique_ptr<SceneRenderer> renderer;
    nvrhi::TextureHandle target;
    MeshHandle cube;
    World world;
    AnimationWorld animation{world, streamer};
    Camera camera;
    f32 yaw = 0.0f;

    explicit Fixture(const SceneRendererDesc& desc = description())
    {
        REQUIRE(device != nullptr);
        resources = std::make_unique<RenderResources>(*device);
        cache = std::make_unique<RenderAssetCache>(*resources, streamer);
        resolver = std::make_unique<RenderAssetResolver>(*cache);
        ring = ReadbackRing::create(*device);
        REQUIRE(ring != nullptr);
        renderer = SceneRenderer::create(*device, *resources, desc);
        REQUIRE(renderer != nullptr);
        nvrhi::TextureDesc targetDesc;
        targetDesc.width = kSize;
        targetDesc.height = kSize;
        targetDesc.format = nvrhi::Format::RGBA8_UNORM;
        targetDesc.isRenderTarget = true;
        targetDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
        target = device->device()->createTexture(targetDesc);
        cube = resources->createMesh(makeCube(1.0f), "Cube");
        camera.shutterAngle = kFullShutter;
    }

    ~Fixture()
    {
        device->waitIdle();
        CHECK(device->validationErrorCount() == 0);
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    MaterialHandle emissive(Vec3 color)
    {
        MaterialDesc desc;
        desc.parameters.baseColorFactor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        desc.parameters.metallicFactor = 0.0f;
        desc.parameters.emissiveFactor = color;
        return resources->createMaterial(desc);
    }

    Entity add(Vec3 position, Vec3 scale, MaterialHandle material)
    {
        Transform transform;
        transform.position = position;
        transform.scale = scale;
        return world.create(transform, RenderMesh{cube, 0, material});
    }

    void render(bool cut = false)
    {
        streamer.update();
        cache->update();
        resolver->update(world, &jobs);
        animation.update(0.0f, &jobs, false);
        Transform placed;
        placed.rotation = glm::angleAxis(yaw, Vec3(0.0f, 1.0f, 0.0f));
        RenderView view = RenderView::fromCamera(placed, camera, 1.0f);
        view.cameraCut = cut;
        view.animation = &animation;
        auto commands = device->device()->createCommandList();
        commands->open();
        renderer->render(commands, target, world, view, &jobs);
        commands->close();
        device->device()->executeCommandList(commands);
        // Frames finish one at a time, so the volatile constant buffers never run out of versions.
        device->device()->waitForIdle();
        device->device()->runGarbageCollection();
    }

    std::vector<std::byte> image()
    {
        std::vector<std::byte> result(static_cast<usize>(kSize) * kSize * 4);
        const auto ticket = ring->request(target, UVec2(0), UVec2(kSize));
        REQUIRE(ticket.has_value());
        REQUIRE(ring->read(*ticket, result, true) == ReadbackStatus::Ready);
        return result;
    }

    std::vector<std::byte> frame(bool cut = false)
    {
        render(cut);
        return image();
    }
};

// The objects of a scene and how they move from one frame to the next.
struct Movers
{
    Entity moving;
    Entity spinning;
    Entity strip;

    // Puts every object at its place in frame @p step (0 or 1).
    void place(World& world, u32 step) const
    {
        const f32 t = static_cast<f32>(step);
        world.get<Transform>(moving).position = Vec3(-1.6f + 0.6f * t, 0.9f, -5.0f);
        world.get<Transform>(spinning).rotation = glm::angleAxis(0.5f * t, Vec3(0.0f, 0.0f, 1.0f));
        world.get<Animator>(strip).time = 0.4f + 0.6f * t;
    }
};

// A checkerboard wall 12 m away, a cube moving right, a cube spinning about the view axis and the skinned
// strip of rigged.gltf bending, all placed at frame 0.
Movers addScene(Fixture& fixture)
{
    const MaterialHandle light = fixture.emissive(Vec3(0.6f, 0.6f, 0.7f));
    const MaterialHandle dark = fixture.emissive(Vec3(0.05f, 0.1f, 0.2f));
    for (i32 row = 0; row < 12; ++row)
    {
        for (i32 column = 0; column < 16; ++column)
        {
            const Vec3 centre(-8.0f + static_cast<f32>(column) + 0.5f, -6.0f + static_cast<f32>(row) + 0.5f,
                              -12.5f);
            fixture.add(centre, Vec3(1.0f), (row + column) % 2 == 0 ? light : dark);
        }
    }
    Movers movers;
    movers.moving = fixture.add(Vec3(0.0f), Vec3(0.6f), fixture.emissive(Vec3(1.0f, 0.2f, 0.1f)));
    const Entity spinning = fixture.add(Vec3(1.3f, 0.9f, -5.0f), Vec3(1.2f, 0.25f, 0.25f),
                                        fixture.emissive(Vec3(0.1f, 1.0f, 0.2f)));
    movers.spinning = spinning;
    Transform sun;
    sun.rotation = glm::quatLookAt(glm::normalize(Vec3(-0.3f, -0.4f, -1.0f)), Vec3(0, 1, 0));
    fixture.world.create(sun, DirectionalLight{});
    MeshRenderer mesh;
    mesh.mesh = AssetRef("game:/rigged.gltf#mesh/0");
    Animator animator;
    animator.skeleton = AssetRef("game:/rigged.gltf#skin/0");
    animator.clip = AssetRef("game:/rigged.gltf#animation/linear");
    Transform placed;
    placed.position = Vec3(-0.6f, -2.2f, -8.0f);
    movers.strip = fixture.world.create(placed, mesh, animator);
    movers.place(fixture.world, 0);
    fixture.resolver->waitIdle(fixture.world, &fixture.jobs);
    fixture.animation.waitIdle();
    return movers;
}

MotionBlur strongBlur(f32 cameraBlur = 1.0f)
{
    MotionBlur blur;
    blur.maxBlur = 0.1f;
    blur.cameraBlur = cameraBlur;
    return blur;
}

Vec3 pixel(const std::vector<std::byte>& image, u32 x, u32 y)
{
    const usize at = (static_cast<usize>(y) * kSize + x) * 4;
    return Vec3(std::to_integer<int>(image[at]), std::to_integer<int>(image[at + 1]),
                std::to_integer<int>(image[at + 2]));
}

// Pixels whose RGB differs by more than @p tolerance in a channel.
usize differingPixels(const std::vector<std::byte>& a, const std::vector<std::byte>& b, int tolerance = 12)
{
    REQUIRE(a.size() == b.size());
    usize different = 0;
    for (usize i = 0; i < a.size(); i += 4)
    {
        bool differs = false;
        for (usize c = 0; c < 3; ++c)
        {
            differs |= std::abs(std::to_integer<int>(a[i + c]) - std::to_integer<int>(b[i + c])) > tolerance;
        }
        different += differs ? 1u : 0u;
    }
    return different;
}

f32 meanBrightness(const std::vector<std::byte>& image)
{
    f64 sum = 0.0;
    for (usize i = 0; i < image.size(); i += 4)
    {
        sum += std::to_integer<int>(image[i]) + std::to_integer<int>(image[i + 1]) +
               std::to_integer<int>(image[i + 2]);
    }
    return static_cast<f32>(sum / static_cast<f64>(image.size() / 4 * 3));
}

// Compares @p data (@p width x @p height) with tests/data/render/<name>.png: at most 1% of the pixels may
// differ by more than 12 in a channel, for edge pixels across Vulkan drivers. ILLUSION_UPDATE_GOLDENS=1
// rewrites it.
void golden(std::string_view name, const std::vector<std::byte>& data, u32 width, u32 height)
{
    Image image;
    image.mips.push_back({width, height, 0, data.size()});
    image.data = data;
    const auto encoded = encodePng(image);
    const auto write = [&](const std::filesystem::path& path) {
        std::filesystem::create_directories(path.parent_path());
        std::ofstream stream(path, std::ios::binary);
        stream.write(reinterpret_cast<const char*>(encoded.data()),
                     static_cast<std::streamsize>(encoded.size()));
        REQUIRE(stream.good());
    };
    const auto filename = std::string(name) + ".png";
    write(std::filesystem::path("render-captures") / filename);
    const auto reference = utf8Path(ILLUSION_TEST_DATA_DIR) / "render" / filename;
    const char* update = std::getenv("ILLUSION_UPDATE_GOLDENS");
    if (update != nullptr && std::string_view(update) == "1")
    {
        write(reference);
    }
    std::ifstream stream(reference, std::ios::binary);
    REQUIRE_MESSAGE(stream.good(), reference.string());
    std::ostringstream buffer;
    buffer << stream.rdbuf();
    const std::string bytes = buffer.str();
    const auto expected = decodeImage(std::as_bytes(std::span(bytes.data(), bytes.size())), false);
    REQUIRE(expected.has_value());
    CHECK(differingPixels(data, expected->data) <= static_cast<usize>(width) * height / 100);
}

// Frame 0, then frame 1 with everything moved and the camera turned by @p turn; returns frame 1 and, in
// @p sharp, frame 1 drawn again without @p blur (or without one when null).
std::vector<std::byte> movedFrame(const MotionBlur* blur, f32 turn, std::vector<std::byte>* sharp = nullptr)
{
    Fixture fixture;
    const Movers movers = addScene(fixture);
    Entity entity;
    if (blur != nullptr)
    {
        entity = fixture.world.create(*blur);
    }
    fixture.render();
    movers.place(fixture.world, 1);
    fixture.yaw = turn;
    std::vector<std::byte> result = fixture.frame();
    if (sharp != nullptr)
    {
        if (!entity.isNull())
        {
            fixture.world.emplace<Inactive>(entity);
        }
        *sharp = fixture.frame();
    }
    return result;
}

} // namespace

TEST_CASE("moving, spinning and skinned objects blur along their motion, and a turning camera blurs as "
          "cameraBlur says")
{
    std::vector<std::byte> strip(static_cast<usize>(kSize) * 3 * kSize * 4);
    const auto put = [&](const std::vector<std::byte>& image, u32 slot) {
        for (u32 y = 0; y < kSize; ++y)
        {
            const usize from = static_cast<usize>(y) * kSize * 4;
            const usize to = (static_cast<usize>(y) * kSize * 3 + static_cast<usize>(slot) * kSize) * 4;
            std::copy(image.begin() + static_cast<std::ptrdiff_t>(from),
                      image.begin() + static_cast<std::ptrdiff_t>(from + kSize * 4),
                      strip.begin() + static_cast<std::ptrdiff_t>(to));
        }
    };
    const MotionBlur objectsOnly = strongBlur(0.0f);
    const MotionBlur everything = strongBlur(1.0f);

    std::vector<std::byte> sharp;
    const std::vector<std::byte> still = movedFrame(&everything, 0.0f, &sharp);
    put(still, 0);
    CHECK(differingPixels(sharp, still) > 300);
    // The far wall does not move: its top left corner is the same.
    for (u32 y = 0; y < 24; ++y)
    {
        for (u32 x = 0; x < 24; ++x)
        {
            CHECK(pixel(still, x, y) == pixel(sharp, x, y));
        }
    }
    // The red cube smears back along its path (it moved right), past its sharp left edge.
    const auto redLeftOf = [](const std::vector<std::byte>& image) {
        u32 first = kSize;
        for (u32 x = 0; x < kSize; ++x)
        {
            const Vec3 colour = pixel(image, x, 66);
            if (colour.x > colour.z + 50.0f)
            {
                first = std::min(first, x);
            }
        }
        return first;
    };
    const u32 edge = redLeftOf(sharp);
    REQUIRE(edge > 8);
    REQUIRE(edge < kSize);
    CHECK(pixel(still, edge - 3, 66).x > pixel(sharp, edge - 3, 66).x + 10.0f);

    std::vector<std::byte> turnedSharp;
    const std::vector<std::byte> turnedObjects = movedFrame(&objectsOnly, 0.1f, &turnedSharp);
    const std::vector<std::byte> turnedAll = movedFrame(&everything, 0.1f);
    put(turnedObjects, 1);
    put(turnedAll, 2);
    // With cameraBlur 0 the still wall stays sharp while the camera turns; with 1 it smears.
    const usize objectChanges = differingPixels(turnedSharp, turnedObjects);
    const usize allChanges = differingPixels(turnedSharp, turnedAll);
    CHECK(objectChanges > 200);
    CHECK(allChanges > objectChanges * 2);
    CHECK(differingPixels(turnedSharp, turnedObjects, 2) < differingPixels(turnedSharp, turnedAll, 2));
    golden("motion-blur-objects", strip, kSize * 3, kSize);
}

TEST_CASE("a still scene, a scene without an active MotionBlur and motion blur switched off do not change")
{
    Fixture fixture;
    const Movers movers = addScene(fixture);
    fixture.render();
    const std::vector<std::byte> still = fixture.frame();
    const Entity entity = fixture.world.create(strongBlur());
    CHECK(fixture.frame() == still);
    CHECK(fixture.renderer->stats().cinematicPasses ==
          5); // velocity, two tile reductions, neighbours, gather
    fixture.world.emplace<Inactive>(entity);

    // Moving objects without the singleton, then with it switched off, look the same.
    movers.place(fixture.world, 1);
    const std::vector<std::byte> moved = fixture.frame();
    CHECK(fixture.renderer->stats().cinematicPasses == 0);
    movers.place(fixture.world, 0);
    fixture.render();
    PostProcessSettings off = fixture.renderer->postProcessSettings();
    off.motionBlur = false;
    fixture.renderer->setPostProcessSettings(off);
    fixture.world.remove<Inactive>(entity);
    movers.place(fixture.world, 1);
    CHECK(fixture.frame() == moved);
    CHECK(fixture.renderer->stats().cinematicPasses == 0);

    // A closed shutter or no intensity blurs nothing either.
    off.motionBlur = true;
    fixture.renderer->setPostProcessSettings(off);
    movers.place(fixture.world, 0);
    fixture.render();
    fixture.camera.shutterAngle = 0.0f;
    movers.place(fixture.world, 1);
    CHECK(fixture.frame() == moved);
    CHECK(fixture.renderer->stats().cinematicPasses == 0);
}

TEST_CASE("the first frame and a cut frame do not blur")
{
    Fixture fixture;
    const Movers movers = addScene(fixture);
    fixture.world.create(strongBlur());
    fixture.yaw = 0.3f;
    const std::vector<std::byte> first = fixture.frame();
    CHECK(fixture.renderer->stats().cinematicPasses == 0);
    movers.place(fixture.world, 1);
    fixture.yaw = 0.0f;
    const std::vector<std::byte> cut = fixture.frame(true);
    CHECK(fixture.renderer->stats().cinematicPasses == 0);
    const std::vector<std::byte> after = fixture.frame();
    CHECK(fixture.renderer->stats().cinematicPasses == 5);
    // Nothing moved since the cut: the next frame is as sharp.
    CHECK(after == cut);
    CHECK(first != cut);
}

TEST_CASE("motion blur leaves TAA's history alone: the next frame without it is the same")
{
    const auto run = [](bool blurred) {
        Fixture fixture(description(true));
        const Movers movers = addScene(fixture);
        const Entity entity = fixture.world.create(strongBlur());
        if (!blurred)
        {
            fixture.world.emplace<Inactive>(entity);
        }
        for (u32 i = 0; i < 4; ++i)
        {
            movers.place(fixture.world, i % 2);
            fixture.render();
        }
        if (blurred)
        {
            CHECK(fixture.renderer->stats().cinematicPasses == 5);
            fixture.world.emplace<Inactive>(entity);
        }
        movers.place(fixture.world, 0);
        return fixture.frame();
    };
    CHECK(run(true) == run(false));
}

TEST_CASE("with TAA a still scene is unchanged by motion blur despite the jitter")
{
    const auto run = [](bool blurred) {
        Fixture fixture(description(true));
        addScene(fixture);
        if (blurred)
        {
            fixture.world.create(strongBlur());
        }
        for (u32 i = 0; i < 5; ++i)
        {
            fixture.render();
        }
        return fixture.frame();
    };
    CHECK(run(true) == run(false));
}

TEST_CASE("repeated motion blur frames are byte-identical")
{
    Fixture fixture;
    const Movers movers = addScene(fixture);
    fixture.world.create(strongBlur(0.5f));
    fixture.render();
    std::vector<std::vector<std::byte>> images;
    for (u32 i = 0; i < 3; ++i)
    {
        movers.place(fixture.world, 1);
        fixture.yaw = 0.05f;
        images.push_back(fixture.frame());
        movers.place(fixture.world, 0);
        fixture.yaw = 0.0f;
        fixture.render();
    }
    CHECK(images[0] == images[1]);
    CHECK(images[1] == images[2]);
}

TEST_CASE("every quality level blurs alike")
{
    Fixture fixture;
    const Movers movers = addScene(fixture);
    fixture.world.create(strongBlur());
    fixture.render();
    movers.place(fixture.world, 1);
    const std::vector<std::byte> high = fixture.frame();
    const f32 highMean = meanBrightness(high);
    for (const RenderQuality quality : {RenderQuality::Low, RenderQuality::Medium, RenderQuality::Ultra})
    {
        CAPTURE(static_cast<int>(quality));
        PostProcessSettings settings = fixture.renderer->postProcessSettings();
        settings.quality = postQualityOf(quality);
        fixture.renderer->setPostProcessSettings(settings);
        movers.place(fixture.world, 0);
        fixture.render();
        movers.place(fixture.world, 1);
        const std::vector<std::byte> image = fixture.frame();
        CHECK(fixture.renderer->stats().cinematicPasses == 5);
        CHECK(meanBrightness(image) == doctest::Approx(highMean).epsilon(0.03));
        CHECK(differingPixels(image, high) < kSize * kSize / 20);
    }
}
