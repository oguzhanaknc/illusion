// Reflection probes in the renderer (docs/adr/0073-reflection-and-irradiance-probes.md): captures by the
// second renderer, their schedule, box projection, blending by priority and blend distance, slots, the bound
// and bindless paths. Screen-space reflections are off so that every reflection comes from a probe or the
// (black) sky; every test checks that the validation layers report nothing.

#include "TestSupport.hpp"

#include <illusion/assets/Image.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/ProbeComponents.hpp>
#include <illusion/render/ReadbackRing.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <doctest/doctest.h>

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace illusion;

namespace
{

constexpr u32 kSize = 96;
// The floor is drawn by the view; the coloured walls only by the probes' captures.
constexpr u32 kFloorLayer = 1u << 2;
constexpr u32 kRedLayer = 1u << 0;
constexpr u32 kGreenLayer = 1u << 1;

SceneRendererDesc description(bool bindless)
{
    SceneRendererDesc desc;
    desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
    desc.bindless = bindless;
    desc.clearColor = Vec4(0, 0, 0, 1);
    desc.ambient = Vec3(0.0f);
    desc.shadows.resolution = 256;
    desc.post.temporalAntiAliasing.enabled = false;
    desc.post.bloom.enabled = false;
    desc.post.ambientOcclusion.enabled = false;
    desc.post.reflections.enabled = false;
    desc.reflectionProbes.resolution = 32;
    desc.reflectionProbes.slots = 4;
    return desc;
}

struct Fixture
{
    std::unique_ptr<RenderDevice> device =
        RenderDevice::create({.validation = ValidationMode::Enabled, .headless = true});
    std::unique_ptr<RenderResources> resources;
    std::unique_ptr<ReadbackRing> ring;
    nvrhi::TextureHandle target;
    RenderView view;
    MeshHandle cube;
    MeshHandle plane;
    MaterialHandle mirror;
    MaterialHandle red;
    MaterialHandle green;

    Fixture()
    {
        REQUIRE(device != nullptr);
        resources = std::make_unique<RenderResources>(*device);
        ring = ReadbackRing::create(*device);
        REQUIRE(ring != nullptr);
        nvrhi::TextureDesc desc;
        desc.width = kSize;
        desc.height = kSize;
        desc.format = nvrhi::Format::RGBA8_UNORM;
        desc.isRenderTarget = true;
        desc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
        target = device->device()->createTexture(desc);
        cube = resources->createMesh(makeCube(1.0f), "Cube");
        plane = resources->createMesh(makePlane(40.0f, 1), "Floor");
        MaterialDesc metal;
        metal.parameters.baseColorFactor = Vec4(1.0f);
        metal.parameters.metallicFactor = 1.0f;
        metal.parameters.roughnessFactor = 0.05f;
        mirror = resources->createMaterial(metal);
        MaterialDesc glow;
        glow.parameters.baseColorFactor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        glow.parameters.emissiveFactor = Vec3(4.0f, 0.0f, 0.0f);
        red = resources->createMaterial(glow);
        glow.parameters.emissiveFactor = Vec3(0.0f, 4.0f, 0.0f);
        green = resources->createMaterial(glow);
        lookFrom(Vec3(5.0f, 1.0f, 2.0f), Vec3(3.0f, 0.0f, -1.0f));
    }

    ~Fixture()
    {
        device->waitIdle();
        CHECK(device->validationErrorCount() == 0);
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    void lookFrom(Vec3 position, Vec3 at)
    {
        Transform camera;
        camera.position = position;
        camera.rotation = glm::quatLookAt(glm::normalize(at - position), Vec3(0, 1, 0));
        view = RenderView::fromCamera(camera, Camera{}, 1.0f);
        view.layerMask = kFloorLayer;
    }

    [[nodiscard]] bool bindless() const { return device->gpu().bindless && device->gpu().multiDrawIndirect; }

    void render(SceneRenderer& renderer, World& world)
    {
        auto commands = device->device()->createCommandList();
        commands->open();
        renderer.render(commands, target, world, view);
        commands->close();
        device->device()->executeCommandList(commands);
    }

    std::vector<std::byte> image()
    {
        std::vector<std::byte> result(static_cast<usize>(kSize) * kSize * 4);
        const auto ticket = ring->request(target, UVec2(0), UVec2(kSize));
        REQUIRE(ticket.has_value());
        REQUIRE(ring->read(*ticket, result, true) == ReadbackStatus::Ready);
        return result;
    }

    [[nodiscard]] UVec2 project(Vec3 point) const
    {
        const Vec4 clip = view.projection * view.view * Vec4(point, 1.0f);
        const Vec2 ndc = Vec2(clip) / clip.w;
        return UVec2(static_cast<u32>((ndc.x * 0.5f + 0.5f) * static_cast<f32>(kSize)),
                     static_cast<u32>((0.5f - ndc.y * 0.5f) * static_cast<f32>(kSize)));
    }

    // The colour of the floor point @p point in @p image.
    [[nodiscard]] Vec3 at(const std::vector<std::byte>& image, Vec3 point) const
    {
        const UVec2 p = project(point);
        REQUIRE(p.x < kSize);
        REQUIRE(p.y < kSize);
        const usize i = (static_cast<usize>(p.y) * kSize + p.x) * 4;
        return Vec3(std::to_integer<int>(image[i]), std::to_integer<int>(image[i + 1]),
                    std::to_integer<int>(image[i + 2]));
    }

    void addFloor(World& world) const
    {
        RenderMesh floor{plane, 0, mirror};
        floor.layers = kFloorLayer;
        world.create(Transform{}, floor);
    }

    void addWall(World& world, Vec3 position, Vec3 scale, MaterialHandle material, u32 layer) const
    {
        Transform transform;
        transform.position = position;
        transform.scale = scale;
        RenderMesh wall{cube, 0, material};
        wall.layers = layer;
        world.create(transform, wall);
    }

    // The red wall on the left half (x < 0) and the green one on the right half of the plane z = -4.
    void addWalls(World& world) const
    {
        addWall(world, Vec3(-2.5f, 2.0f, -4.2f), Vec3(5.0f, 4.0f, 0.4f), red, kRedLayer);
        addWall(world, Vec3(2.5f, 2.0f, -4.2f), Vec3(5.0f, 4.0f, 0.4f), green, kGreenLayer);
    }
};

Entity addProbe(World& world, Vec3 position, const ReflectionProbe& probe)
{
    Transform transform;
    transform.position = position;
    return world.create(transform, probe);
}

ReflectionProbe roomProbe()
{
    ReflectionProbe probe;
    probe.size = Vec3(8.0f, 6.0f, 8.0f);
    probe.blendDistance = 0.0f;
    probe.captureLayers = kRedLayer | kGreenLayer;
    return probe;
}

usize differingPixels(const std::vector<std::byte>& a, const std::vector<std::byte>& b)
{
    REQUIRE(a.size() == b.size());
    usize different = 0;
    for (usize i = 0; i < a.size(); i += 4)
    {
        bool differs = false;
        for (usize c = 0; c < 3; ++c)
        {
            differs |= std::abs(std::to_integer<int>(a[i + c]) - std::to_integer<int>(b[i + c])) > 12;
        }
        different += differs ? 1u : 0u;
    }
    return different;
}

// Compares @p data with tests/data/render/<name>.png: at most 1% of the pixels may differ by more than 12 in
// a channel. ILLUSION_UPDATE_GOLDENS=1 rewrites it.
void golden(std::string_view name, const std::vector<std::byte>& data)
{
    Image image;
    image.mips.push_back({kSize, kSize, 0, data.size()});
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
    CHECK(differingPixels(data, expected->data) <= kSize * kSize / 100);
}

} // namespace

TEST_CASE("a glossy floor reflects its probe's capture inside the box, box-projected, and the sky outside it")
{
    Fixture fixture;
    std::vector<std::byte> bound;
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(bindless));
        REQUIRE(renderer != nullptr);
        World world;
        fixture.addFloor(world);
        fixture.addWalls(world);
        fixture.render(*renderer, world);
        CHECK(renderer->stats().reflectionProbes == 0);
        CHECK(renderer->stats().reflectionProbeCaptures == 0);
        const std::vector<std::byte> withoutProbes = fixture.image();
        // Without a probe the floor reflects the black sky.
        CHECK(fixture.at(withoutProbes, Vec3(3.0f, 0.0f, -1.0f)).g < 10.0f);

        const Entity probe = addProbe(world, Vec3(0.0f, 1.0f, 0.0f), roomProbe());
        fixture.render(*renderer, world);
        CHECK(renderer->stats().reflectionProbeCaptures == 1);
        CHECK(renderer->stats().reflectionProbes == 1);
        CHECK(renderer->stats().reflectionProbesPending == 0);
        const std::vector<std::byte> image = fixture.image();
        // The ray reflected at (3, 0, -1) meets the box's back face at x = 1, in front of the green wall;
        // seen from the box centre without the projection it would point at the red one.
        const Vec3 projected = fixture.at(image, Vec3(3.0f, 0.0f, -1.0f));
        INFO("projected ", projected.r, " ", projected.g, " ", projected.b);
        CHECK(projected.g > 80.0f);
        CHECK(projected.r < 60.0f);
        // Outside the box (x > 4) the floor keeps the sky's reflection.
        const Vec3 outside = fixture.at(image, Vec3(4.5f, 0.0f, -2.0f));
        CHECK(outside.r < 10.0f);
        CHECK(outside.g < 10.0f);
        if (!bindless)
        {
            golden("reflection-probes", image);
            bound = image;
        }
        else if (renderer->usesBindless())
        {
            CHECK(differingPixels(image, bound) <= kSize * kSize / 100);
        }

        world.get<ReflectionProbe>(probe).boxProjection = false;
        fixture.render(*renderer, world);
        CHECK(renderer->stats().reflectionProbeCaptures == 0);
        const Vec3 infinite = fixture.at(fixture.image(), Vec3(3.0f, 0.0f, -1.0f));
        INFO("infinite ", infinite.r, " ", infinite.g, " ", infinite.b);
        CHECK(infinite.r > 80.0f);
        CHECK(infinite.g < 60.0f);
    }
}

TEST_CASE("overlapping probes blend by priority and over their blend distance")
{
    Fixture fixture;
    fixture.lookFrom(Vec3(0.0f, 6.0f, 6.0f), Vec3(0.0f, 0.0f, 0.0f));
    auto renderer =
        SceneRenderer::create(*fixture.device, *fixture.resources, description(fixture.bindless()));
    REQUIRE(renderer != nullptr);
    World world;
    fixture.addFloor(world);
    // A red and a green wall behind the scene, each seen by one probe only.
    fixture.addWall(world, Vec3(0.0f, 4.0f, -9.0f), Vec3(30.0f, 30.0f, 0.4f), fixture.red, kRedLayer);
    fixture.addWall(world, Vec3(0.0f, 4.0f, -9.0f), Vec3(30.0f, 30.0f, 0.4f), fixture.green, kGreenLayer);
    ReflectionProbe left;
    left.size = Vec3(6.0f, 8.0f, 8.0f);
    left.blendDistance = 0.0f;
    left.boxProjection = false;
    left.priority = 1;
    left.captureLayers = kRedLayer;
    ReflectionProbe right = left;
    right.priority = 0;
    right.captureLayers = kGreenLayer;
    const Entity redProbe = addProbe(world, Vec3(-1.0f, 0.0f, 0.0f), left);   // x from -4 to 2
    const Entity greenProbe = addProbe(world, Vec3(1.0f, 0.0f, 0.0f), right); // x from -2 to 4
    // One capture per frame: the second probe waits for the next one.
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbeCaptures == 1);
    CHECK(renderer->stats().reflectionProbesPending == 1);
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbeCaptures == 1);
    CHECK(renderer->stats().reflectionProbesPending == 0);
    CHECK(renderer->stats().reflectionProbes == 2);

    std::vector<std::byte> image = fixture.image();
    const Vec3 overlap = fixture.at(image, Vec3(0.0f, 0.0f, 1.0f));
    const Vec3 leftOnly = fixture.at(image, Vec3(-3.0f, 0.0f, 1.0f));
    const Vec3 rightOnly = fixture.at(image, Vec3(3.0f, 0.0f, 1.0f));
    INFO("overlap ", overlap.r, " ", overlap.g, " left ", leftOnly.r, " ", leftOnly.g, " right ", rightOnly.r,
         " ", rightOnly.g);
    CHECK(overlap.r > 60.0f);
    CHECK(overlap.g < 10.0f);
    CHECK(leftOnly.r > 60.0f);
    CHECK(rightOnly.g > 60.0f);
    CHECK(rightOnly.r < 10.0f);

    // A higher priority takes the overlap over; the change needs no capture.
    world.get<ReflectionProbe>(greenProbe).priority = 2;
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbeCaptures == 0);
    image = fixture.image();
    CHECK(fixture.at(image, Vec3(0.0f, 0.0f, 1.0f)).g > 60.0f);
    CHECK(fixture.at(image, Vec3(0.0f, 0.0f, 1.0f)).r < 10.0f);

    // Within its blend distance of its face at x = -2 the green probe leaves part of the weight to the red
    // one.
    world.get<ReflectionProbe>(greenProbe).blendDistance = 2.0f;
    fixture.render(*renderer, world);
    image = fixture.image();
    const Vec3 blended = fixture.at(image, Vec3(-1.5f, 0.0f, 1.0f));
    INFO("blended ", blended.r, " ", blended.g);
    CHECK(blended.r > 20.0f);
    CHECK(blended.g > 20.0f);

    // An inactive probe is not sampled.
    world.emplace<Inactive>(redProbe);
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbes == 1);
    CHECK(fixture.at(fixture.image(), Vec3(-3.0f, 0.0f, 1.0f)).r < 10.0f);
}

TEST_CASE("baked probes are captured again only when they move or are refreshed, realtime ones every turn")
{
    Fixture fixture;
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    World world;
    fixture.addFloor(world);
    fixture.addWalls(world);
    const Entity probe = addProbe(world, Vec3(0.0f, 1.0f, 0.0f), roomProbe());
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbeCaptures == 1);
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbeCaptures == 0);

    // Its box and weights do not change what it captures; its position does.
    world.get<ReflectionProbe>(probe).size = Vec3(9.0f, 6.0f, 9.0f);
    world.get<ReflectionProbe>(probe).intensity = 0.5f;
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbeCaptures == 0);
    world.get<Transform>(probe).position.x = 0.5f;
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbeCaptures == 1);

    renderer->refreshReflectionProbe(probe);
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbeCaptures == 1);
    renderer->refreshReflectionProbe(Entity{});
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbeCaptures == 0);
    renderer->refreshReflectionProbes();
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbeCaptures == 1);

    world.get<ReflectionProbe>(probe).mode = ReflectionProbeMode::Realtime;
    for (int frame = 0; frame < 3; ++frame)
    {
        fixture.render(*renderer, world);
        CHECK(renderer->stats().reflectionProbeCaptures == 1);
        CHECK(renderer->stats().reflectionProbesPending == 0);
    }
}

TEST_CASE("probes beyond the slots wait until a slot is free, and a renderer without probes shades as before")
{
    Fixture fixture;
    SceneRendererDesc desc = description(false);
    desc.reflectionProbes.slots = 1;
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, desc);
    REQUIRE(renderer != nullptr);
    World world;
    fixture.addFloor(world);
    fixture.addWalls(world);
    const Entity first = addProbe(world, Vec3(0.0f, 1.0f, 0.0f), roomProbe());
    const Entity second = addProbe(world, Vec3(0.0f, 1.0f, 1.0f), roomProbe());
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbeCaptures == 1);
    CHECK(renderer->stats().reflectionProbesDropped == 1);
    CHECK(renderer->stats().reflectionProbes == 1);

    world.destroy(first);
    fixture.render(*renderer, world);
    CHECK(renderer->stats().reflectionProbesDropped == 0);
    CHECK(renderer->stats().reflectionProbeCaptures == 1);
    CHECK(renderer->stats().reflectionProbes == 1);
    CHECK(fixture.at(fixture.image(), Vec3(3.0f, 0.0f, -1.0f)).g > 60.0f);
    world.destroy(second);

    // With probes turned off the image is the one without probes.
    SceneRendererDesc off = description(false);
    off.reflectionProbes.enabled = false;
    auto plain = SceneRenderer::create(*fixture.device, *fixture.resources, off);
    REQUIRE(plain != nullptr);
    addProbe(world, Vec3(0.0f, 1.0f, 0.0f), roomProbe());
    fixture.render(*plain, world);
    CHECK(plain->stats().reflectionProbeCaptures == 0);
    CHECK(plain->stats().reflectionProbes == 0);
    CHECK(fixture.at(fixture.image(), Vec3(3.0f, 0.0f, -1.0f)).g < 10.0f);
}
