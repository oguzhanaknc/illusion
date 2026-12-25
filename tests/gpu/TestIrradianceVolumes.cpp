// Irradiance volumes in the renderer (docs/adr/0073-reflection-and-irradiance-probes.md): the bake of their
// probes (SH, distance maps, dead probes inside geometry), the per-pixel interpolation with its visibility
// weights, the bound and bindless paths. The rooms are lit only by an emissive panel, which lights nothing
// but the probes' captures, so every bit of diffuse light comes from the volume; every test checks that the
// validation layers report nothing.

#include "TestSupport.hpp"

#include <illusion/assets/Image.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/assets/ProbeData.hpp>
#include <illusion/assets/ShaderAsset.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/ProbeBake.hpp>
#include <illusion/render/ProbeComponents.hpp>
#include <illusion/render/ReadbackRing.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneComponents.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <doctest/doctest.h>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace illusion::test_shaders
{
// tests/data/shaders/Unlit.shader, compiled at build time (tests/CMakeLists.txt).
std::span<const std::byte> unlitShader() noexcept;
} // namespace illusion::test_shaders

using namespace illusion;

namespace
{

constexpr u32 kSize = 96;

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
    return desc;
}

f32 luminance(Vec3 color)
{
    return glm::dot(color, Vec3(0.2126f, 0.7152f, 0.0722f));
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
    MeshHandle sphere;
    MaterialHandle white;
    MaterialHandle lamp;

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
        sphere = resources->createMesh(makeSphere(0.3f, 24, 12), "Sphere");
        MaterialDesc matte;
        matte.parameters.baseColorFactor = Vec4(1.0f);
        matte.parameters.metallicFactor = 0.0f;
        matte.parameters.roughnessFactor = 1.0f;
        white = resources->createMaterial(matte);
        MaterialDesc glow;
        glow.parameters.baseColorFactor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        glow.parameters.emissiveFactor = Vec3(8.0f, 7.0f, 6.0f);
        lamp = resources->createMaterial(glow);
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
    }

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

    // The mean linear HDR radiance of the 3 x 3 pixels around @p point in the last render of @p renderer.
    [[nodiscard]] Vec3 radiance(SceneRenderer& renderer, Vec3 point)
    {
        nvrhi::ITexture* hdr = renderer.viewTargets().hdr;
        const UVec2 p = project(point);
        REQUIRE(p.x >= 1);
        REQUIRE(p.y >= 1);
        REQUIRE(p.x + 1 < kSize);
        REQUIRE(p.y + 1 < kSize);
        std::vector<std::byte> texels(9 * 8);
        const auto ticket = ring->request(hdr, p - UVec2(1), UVec2(3));
        REQUIRE(ticket.has_value());
        REQUIRE(ring->read(*ticket, texels, true) == ReadbackStatus::Ready);
        Vec3 sum(0.0f);
        for (usize i = 0; i < 9; ++i)
        {
            u64 bits = 0;
            std::memcpy(&bits, texels.data() + i * 8, 8);
            sum += Vec3(glm::unpackHalf4x16(bits));
        }
        return sum / 9.0f;
    }

    Entity addBox(World& world, Vec3 min, Vec3 max, MaterialHandle material) const
    {
        Transform transform;
        transform.position = (min + max) * 0.5f;
        transform.scale = max - min;
        return world.create(transform, RenderMesh{cube, 0, material});
    }

    // Two closed rooms, x < 0 and x > 0, 3 m high and 4 m deep, with a 0.2 m wall between them; an emissive
    // panel on the far wall of the left one.
    void addRooms(World& world) const
    {
        addBox(world, Vec3(-4.2f, -0.2f, -2.2f), Vec3(4.2f, 0.0f, 2.2f), white);
        addBox(world, Vec3(-4.2f, 3.0f, -2.2f), Vec3(4.2f, 3.2f, 2.2f), white);
        addBox(world, Vec3(-4.2f, 0.0f, -2.2f), Vec3(-4.0f, 3.0f, 2.2f), white);
        addBox(world, Vec3(4.0f, 0.0f, -2.2f), Vec3(4.2f, 3.0f, 2.2f), white);
        addBox(world, Vec3(-4.0f, 0.0f, -2.2f), Vec3(4.0f, 3.0f, -2.0f), white);
        addBox(world, Vec3(-4.0f, 0.0f, 2.0f), Vec3(4.0f, 3.0f, 2.2f), white);
        addBox(world, Vec3(-0.1f, 0.0f, -2.0f), Vec3(0.1f, 3.0f, 2.0f), white);
        addBox(world, Vec3(-4.0f, 0.5f, -1.5f), Vec3(-3.9f, 2.5f, 1.5f), lamp);
    }
};

// A volume over both rooms whose probes sit 1.2 m from the middle wall on either side; the tests look at the
// two faces of that wall, inside the volume.
Entity addRoomVolume(World& world)
{
    Transform transform;
    transform.position = Vec3(0.0f, 1.5f, 0.0f);
    IrradianceVolume volume;
    volume.size = Vec3(7.2f, 2.6f, 3.6f);
    volume.probeCounts = {4, 3, 3};
    volume.blendDistance = 0.0f;
    return world.create(transform, volume);
}

ProbeData bakeOne(Fixture& fixture, World& world)
{
    IrradianceVolumeBakeDesc desc;
    desc.renderer = description(false);
    auto baked = bakeIrradianceVolumes(*fixture.device, *fixture.resources, world, desc);
    REQUIRE(baked.hasValue());
    REQUIRE(baked->size() == 1);
    return std::move(baked->front().data);
}

void attach(World& world, Entity entity, const ProbeData& data)
{
    world.set(entity, RenderIrradianceVolume{std::make_shared<const ProbeData>(data), 0});
}

bool alive(const ProbeData& data, u32 probe)
{
    u64 bits = 0;
    std::memcpy(&bits, data.payload.data() + static_cast<usize>(probe) * 56u + 48u, 8);
    return glm::unpackHalf4x16(bits).w > 0.5f;
}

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

TEST_CASE("a wall between a lit and a dark room lets less than 2 % of the light through the volume")
{
    Fixture fixture;
    World world;
    fixture.addRooms(world);
    const Entity volume = addRoomVolume(world);
    const ProbeData data = bakeOne(fixture, world);
    REQUIRE(isValidProbeData(data));
    CHECK(data.kind == ProbeKind::Irradiance);
    CHECK(data.probeCounts == std::array<u32, 3>{4, 3, 3});
    CHECK_FALSE(world.has<RenderIrradianceVolume>(volume));
    for (u32 probe = 0; probe < 36; ++probe)
    {
        CAPTURE(probe);
        CHECK(alive(data, probe));
    }
    attach(world, volume, data);

    std::vector<std::byte> bound;
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(bindless));
        REQUIRE(renderer != nullptr);
        const Vec3 litPoint(-0.1f, 1.2f, 0.0f);
        const Vec3 darkPoint(0.1f, 1.2f, 0.0f);
        fixture.lookFrom(Vec3(-2.5f, 1.6f, 0.8f), litPoint);
        fixture.render(*renderer, world);
        CHECK(renderer->stats().irradianceVolumes == 1);
        CHECK(renderer->stats().irradianceVolumeUploads == 1);
        const f32 lit = luminance(fixture.radiance(*renderer, litPoint));
        const std::vector<std::byte> litImage = fixture.image();
        fixture.lookFrom(Vec3(2.5f, 1.6f, 0.8f), darkPoint);
        fixture.render(*renderer, world);
        CHECK(renderer->stats().irradianceVolumeUploads == 0);
        const f32 dark = luminance(fixture.radiance(*renderer, darkPoint));
        INFO("lit ", lit, " dark ", dark);
        CHECK(lit > 0.05f);
        CHECK(dark < 0.02f * lit);
        if (!bindless)
        {
            bound = litImage;
        }
        else if (renderer->usesBindless())
        {
            CHECK(differingPixels(litImage, bound) <= kSize * kSize / 100);
        }
    }

    // Without the distance maps' visibility the same volume leaks more than 2 % through the wall (only the
    // back-face weight holds it back): the test sees the visibility weights.
    ProbeData blind = data;
    const usize distances = static_cast<usize>(36) * 56u;
    for (usize i = distances; i < blind.payload.size(); i += 4)
    {
        const u32 far = glm::packHalf2x16(Vec2(100.0f, 10000.0f));
        std::memcpy(blind.payload.data() + i, &far, 4);
    }
    attach(world, volume, blind);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(-2.5f, 1.6f, 0.8f), Vec3(-0.1f, 1.2f, 0.0f));
    fixture.render(*renderer, world);
    const f32 lit = luminance(fixture.radiance(*renderer, Vec3(-0.1f, 1.2f, 0.0f)));
    fixture.lookFrom(Vec3(2.5f, 1.6f, 0.8f), Vec3(0.1f, 1.2f, 0.0f));
    fixture.render(*renderer, world);
    const f32 leaked = luminance(fixture.radiance(*renderer, Vec3(0.1f, 1.2f, 0.0f)));
    INFO("lit ", lit, " leaked ", leaked);
    CHECK(leaked > 0.02f * lit);
    golden("irradiance-volume", bound);
}

TEST_CASE("a moving object's light changes smoothly across the probes")
{
    Fixture fixture;
    World world;
    fixture.addRooms(world);
    const Entity volume = addRoomVolume(world);
    attach(world, volume, bakeOne(fixture, world));
    Transform ball;
    ball.position = Vec3(-3.2f, 1.0f, 0.0f);
    const Entity moving = world.create(ball, RenderMesh{fixture.sphere, 0, fixture.white});
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    std::vector<f32> values;
    for (u32 step = 0; step <= 26; ++step)
    {
        const Vec3 position(-3.2f + 0.1f * static_cast<f32>(step), 1.0f, 0.0f);
        world.get<Transform>(moving).position = position;
        // The camera follows the ball, so the same side of it is seen at every step.
        fixture.lookFrom(position + Vec3(0.0f, 0.8f, 1.2f), position);
        fixture.render(*renderer, world);
        values.push_back(luminance(fixture.radiance(*renderer, position)));
    }
    const auto [low, high] = std::minmax_element(values.begin(), values.end());
    f32 largestStep = 0.0f;
    for (usize i = 1; i < values.size(); ++i)
    {
        largestStep = std::max(largestStep, std::abs(values[i] - values[i - 1]));
    }
    INFO("from ", *low, " to ", *high, ", largest step ", largestStep);
    CHECK(*high > 0.05f);
    CHECK(*high - *low > 0.1f * *high);
    CHECK(largestStep < 0.1f * (*high - *low));
}

TEST_CASE("a probe inside geometry is baked dead and lights nothing")
{
    Fixture fixture;
    World world;
    // A white sky (the clear colour) over a thin floor, and a closed box around the volume's centre probe;
    // the lowest probes sit under the floor, so the floor is inside the volume.
    SceneRendererDesc desc = description(false);
    desc.clearColor = Vec4(1.0f, 1.0f, 1.0f, 1.0f);
    fixture.addBox(world, Vec3(-6.0f, -0.05f, -6.0f), Vec3(6.0f, 0.0f, 6.0f), fixture.white);
    fixture.addBox(world, Vec3(-0.5f, 0.6f, -0.5f), Vec3(0.5f, 1.6f, 0.5f), fixture.white);
    Transform transform;
    transform.position = Vec3(0.0f, 1.0f, 0.0f);
    IrradianceVolume volumeComponent;
    volumeComponent.size = Vec3(4.0f, 2.4f, 4.0f);
    volumeComponent.probeCounts = {3, 3, 3};
    volumeComponent.blendDistance = 0.0f;
    const Entity volume = world.create(transform, volumeComponent);
    IrradianceVolumeBakeDesc bake;
    bake.renderer = desc;
    bake.bounces = 1;
    auto baked = bakeIrradianceVolumes(*fixture.device, *fixture.resources, world, bake);
    REQUIRE(baked.hasValue());
    REQUIRE(baked->size() == 1);
    const ProbeData& data = baked->front().data;
    constexpr u32 kInside = 1 + 3 * (1 + 3 * 1);
    for (u32 probe = 0; probe < 27; ++probe)
    {
        CAPTURE(probe);
        CHECK(alive(data, probe) == (probe != kInside));
    }

    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, desc);
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(2.5f, 1.5f, 2.5f), Vec3(1.0f, 0.0f, 0.5f));
    const auto renderWith = [&](const ProbeData& volumeData) {
        attach(world, volume, volumeData);
        fixture.render(*renderer, world);
        return fixture.image();
    };
    const std::vector<std::byte> original = renderWith(data);
    // What the dead probe holds does not matter, not even red light and a distance map that sees
    // everything...
    ProbeData red = data;
    for (u32 t = 0; t < 6; ++t)
    {
        const u64 texel = glm::packHalf4x16(Vec4(t == 0 ? 50.0f : 0.0f, 0.0f, 0.0f, 0.0f));
        std::memcpy(red.payload.data() + kInside * 56u + t * 8u, &texel, 8);
    }
    const usize distances = static_cast<usize>(27) * 56u + static_cast<usize>(kInside) * 256u * 4u;
    for (usize t = 0; t < 256; ++t)
    {
        const u32 far = glm::packHalf2x16(Vec2(100.0f, 10000.0f));
        std::memcpy(red.payload.data() + distances + t * 4u, &far, 4);
    }
    CHECK(differingPixels(renderWith(red), original, 0) == 0);
    // ...until it is marked live.
    const u64 live = glm::packHalf4x16(Vec4(0.0f, 0.0f, 0.0f, 1.0f));
    std::memcpy(red.payload.data() + kInside * 56u + 48u, &live, 8);
    CHECK(differingPixels(renderWith(red), original) > kSize * kSize / 50);
}

TEST_CASE("grass around the probes changes nothing in a bake")
{
    Fixture fixture;
    World world;
    fixture.addRooms(world);
    static_cast<void>(addRoomVolume(world));
    const Entity lawn =
        fixture.addBox(world, Vec3(-4.0f, -0.1f, -2.0f), Vec3(4.0f, 0.001f, 2.0f), fixture.white);
    const ProbeData bare = bakeOne(fixture, world);
    Grass grass;
    grass.ground = lawn;
    grass.density = 40.0f;
    grass.minScale = 1.0f;
    grass.maxScale = 1.0f;
    world.create(grass, RenderGrass{fixture.sphere, fixture.lamp});
    const ProbeData grown = bakeOne(fixture, world);
    CHECK(grown.payload == bare.payload);
}

TEST_CASE("contact shadows, which see one face of a capture at a time, are not baked")
{
    Fixture fixture;
    World world;
    static_cast<void>(addRoomVolume(world));
    fixture.addBox(world, Vec3(-6.0f, -0.2f, -6.0f), Vec3(6.0f, 0.0f, 6.0f), fixture.white);
    for (i32 x = -10; x <= 10; ++x)
    {
        for (i32 z = -10; z <= 10; ++z)
        {
            const Vec3 corner(static_cast<f32>(x) * 0.4f, 0.0f, static_cast<f32>(z) * 0.4f);
            fixture.addBox(world, corner, corner + Vec3(0.15f), fixture.white);
        }
    }
    const Entity sky = world.create(SkyAtmosphere{});
    world.get<SkyAtmosphere>(sky).contactShadows = false;
    const ProbeData without = bakeOne(fixture, world);
    world.get<SkyAtmosphere>(sky).contactShadows = true;
    const ProbeData with = bakeOne(fixture, world);
    REQUIRE(with.payload.size() == without.payload.size());
    usize differing = 0;
    for (usize i = 0; i < with.payload.size(); ++i)
    {
        differing += with.payload[i] != without.payload[i] ? 1u : 0u;
    }
    // Two bakes of the same scene may round a few of the bytes differently.
    INFO(differing, " of ", with.payload.size(), " bytes differ");
    CHECK(differing < with.payload.size() / 500);
}

TEST_CASE("the bake restores the volumes' runtime data and turning volumes off lights with the sky alone")
{
    Fixture fixture;
    World world;
    fixture.addRooms(world);
    const Entity volume = addRoomVolume(world);
    ProbeData marker;
    marker.kind = ProbeKind::Irradiance;
    const auto previous = std::make_shared<const ProbeData>(marker);
    world.emplace<RenderIrradianceVolume>(volume, RenderIrradianceVolume{previous, 42});
    IrradianceVolumeBakeDesc desc;
    desc.renderer = description(false);
    desc.bounces = 1;
    const auto baked = bakeIrradianceVolumes(*fixture.device, *fixture.resources, world, desc);
    REQUIRE(baked.hasValue());
    REQUIRE(world.has<RenderIrradianceVolume>(volume));
    CHECK(world.get<RenderIrradianceVolume>(volume).data == previous);
    CHECK(world.get<RenderIrradianceVolume>(volume).sourceKey == 42);
    CHECK(irradianceVolumeBakeErrorName(IrradianceVolumeBakeError::Readback) == "Readback");
    CHECK(irradianceVolumeBakeErrorName(IrradianceVolumeBakeError::Renderer) == "Renderer");

    attach(world, volume, baked->front().data);
    SceneRendererDesc off = description(false);
    off.irradianceVolumes.enabled = false;
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, off);
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(-2.5f, 1.6f, 0.8f), Vec3(-0.1f, 1.2f, 0.0f));
    fixture.render(*renderer, world);
    CHECK(renderer->stats().irradianceVolumes == 0);
    CHECK(luminance(fixture.radiance(*renderer, Vec3(-0.1f, 1.2f, 0.0f))) < 1e-3f);

    // An empty World bakes nothing.
    World empty;
    const auto none = bakeIrradianceVolumes(*fixture.device, *fixture.resources, empty, desc);
    REQUIRE(none.hasValue());
    CHECK(none->empty());
}

// --- live volumes (docs/adr/0077-live-irradiance-volumes.md)
// ---------------------------------------------------

namespace
{

// The faces of the middle wall in the left and in the right room, seen from inside the volume.
constexpr Vec3 kLeftFace(-0.1f, 1.2f, 0.0f);
constexpr Vec3 kRightFace(0.1f, 1.2f, 0.0f);

// Luminance of @p point (a point of the middle wall) without point lights' direct light on it.
f32 wallLight(Fixture& fixture, SceneRenderer& renderer, World& world, Vec3 point)
{
    fixture.lookFrom(Vec3(point.x < 0.0f ? -2.5f : 2.5f, 1.6f, 0.8f), point);
    fixture.view.deltaSeconds = 0.0f; // looks without lighting the volumes again
    fixture.render(renderer, world);
    CHECK(renderer.stats().irradianceProbesRelit == 0);
    return luminance(fixture.radiance(renderer, point));
}

// Renders @p frames frames of a tenth of a second.
void run(Fixture& fixture, SceneRenderer& renderer, World& world, u32 frames)
{
    for (u32 i = 0; i < frames; ++i)
    {
        fixture.view.deltaSeconds = 0.1f;
        fixture.render(renderer, world);
        fixture.device->waitIdle(); // the constant buffers hold a few frames only
        fixture.device->collectGarbage();
    }
}

// A lamp under the ceiling whose light shines away from the middle wall, towards the outer wall of the room
// on the side @p x points to.
Entity addSpot(World& world, f32 x)
{
    Transform transform;
    transform.position = Vec3(x > 0.0f ? 1.0f : -1.0f, 1.5f, 0.0f);
    transform.rotation = glm::quatLookAt(Vec3(x > 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f), Vec3(0, 1, 0));
    SpotLight light;
    light.intensity = 40.0f;
    light.range = 12.0f;
    return world.create(transform, light);
}

} // namespace

TEST_CASE("a live volume whose light has not changed keeps the light of its bake")
{
    Fixture fixture;
    World world;
    fixture.addRooms(world);
    const Entity volume = addRoomVolume(world);
    world.get<IrradianceVolume>(volume).live = true;
    addSpot(world, -1.0f);
    const ProbeData data = bakeOne(fixture, world);
    REQUIRE(isValidProbeData(data));
    CHECK(data.surfaceTexels == kIrradianceSurfaceTexels);
    attach(world, volume, data);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    const f32 baked = wallLight(fixture, *renderer, world, kLeftFace);
    run(fixture, *renderer, world, 1);
    CHECK(renderer->stats().irradianceProbesRelit == 36);
    run(fixture, *renderer, world, 30);
    const f32 live = wallLight(fixture, *renderer, world, kLeftFace);
    const f32 dark = wallLight(fixture, *renderer, world, kRightFace);
    MESSAGE("baked ", baked, " live ", live, " behind the wall ", dark);
    CHECK(baked > 0.05f);
    // The bake stops at its second bounce; the live light goes on and may be a little brighter.
    CHECK(live > 0.9f * baked);
    CHECK(live < 1.15f * baked);
    CHECK(dark < 0.03f * live);
}

TEST_CASE("the indirect light of a live volume follows its lamps, that of a baked one does not")
{
    Fixture fixture;
    World world;
    fixture.addRooms(world);
    const Entity volume = addRoomVolume(world);
    world.get<IrradianceVolume>(volume).live = true;
    const Entity left = addSpot(world, -1.0f);
    const ProbeData before = bakeOne(fixture, world);
    world.destroy(left);
    addSpot(world, 1.0f);
    const ProbeData after = bakeOne(fixture, world);
    attach(world, volume, after);
    auto reference = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(reference != nullptr);
    const f32 expectedLeft = wallLight(fixture, *reference, world, kLeftFace);
    const f32 expectedRight = wallLight(fixture, *reference, world, kRightFace);

    attach(world, volume, before);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    const f32 oldRight = wallLight(fixture, *renderer, world, kRightFace);
    // The camera stays in the left room: the light behind the wall is followed out of sight.
    fixture.lookFrom(Vec3(-2.5f, 1.6f, 0.8f), kLeftFace);
    run(fixture, *renderer, world, 40);
    const f32 liveLeft = wallLight(fixture, *renderer, world, kLeftFace);
    const f32 liveRight = wallLight(fixture, *renderer, world, kRightFace);
    MESSAGE("right wall: old ", oldRight, " live ", liveRight, " baked again ", expectedRight,
            "; left wall: live ", liveLeft, " baked again ", expectedLeft);
    CHECK(liveRight > 0.9f * expectedRight);
    CHECK(liveRight < 1.15f * expectedRight);
    // The panel of the left room still glows.
    CHECK(liveLeft > 0.9f * expectedLeft);
    CHECK(liveLeft < 1.15f * expectedLeft);
    CHECK(oldRight < 0.2f * expectedRight);

    // No longer live: the atlases go back to the light of the bake.
    world.get<IrradianceVolume>(volume).live = false;
    CHECK(wallLight(fixture, *renderer, world, kRightFace) == doctest::Approx(oldRight).epsilon(0.02));
    run(fixture, *renderer, world, 1);
    CHECK(renderer->stats().irradianceProbesRelit == 0);
}

TEST_CASE("live probes beyond the budget take turns and end with the same light")
{
    Fixture fixture;
    World world;
    fixture.addRooms(world);
    const Entity volume = addRoomVolume(world);
    world.get<IrradianceVolume>(volume).live = true;
    attach(world, volume, bakeOne(fixture, world));
    addSpot(world, 1.0f);
    std::array<f32, 2> light{};
    for (usize i = 0; i < light.size(); ++i)
    {
        SceneRendererDesc desc = description(false);
        desc.irradianceVolumes.liveProbesPerFrame = i == 0 ? 512 : 10;
        auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, desc);
        REQUIRE(renderer != nullptr);
        fixture.lookFrom(Vec3(2.5f, 1.6f, 0.8f), kRightFace);
        u32 relit = 0;
        for (u32 frame = 0; frame < 80; ++frame)
        {
            run(fixture, *renderer, world, 1);
            CHECK(renderer->stats().irradianceProbesRelit <= desc.irradianceVolumes.liveProbesPerFrame);
            relit += frame < 4 ? renderer->stats().irradianceProbesRelit : 0;
        }
        CHECK(relit == (i == 0 ? 4u * 36u : 36u));
        light[i] = wallLight(fixture, *renderer, world, kRightFace);
    }
    CHECK(light[0] > 0.05f);
    CHECK(light[1] == doctest::Approx(light[0]).epsilon(0.03));
}

TEST_CASE("a live volume in a closed room gets no light of the sun outside")
{
    Fixture fixture;
    World world;
    fixture.addRooms(world);
    const Entity volume = addRoomVolume(world);
    world.get<IrradianceVolume>(volume).live = true;
    attach(world, volume, bakeOne(fixture, world));
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    run(fixture, *renderer, world, 20);
    const f32 before = wallLight(fixture, *renderer, world, kLeftFace);
    Transform sun;
    sun.rotation = glm::quatLookAt(glm::normalize(Vec3(-0.4f, -1.0f, -0.2f)), Vec3(0, 1, 0));
    DirectionalLight light;
    light.intensity = 20.0f;
    light.castShadows = true;
    world.create(sun, light);
    run(fixture, *renderer, world, 20);
    CHECK(wallLight(fixture, *renderer, world, kLeftFace) == doctest::Approx(before).epsilon(0.05));
}

TEST_CASE("the light of a live volume settles between white walls, whatever its intensity")
{
    Fixture fixture;
    World world;
    fixture.addRooms(world);
    // The box reaches into the walls, so every surface takes light from the volume and gives it back.
    Transform transform;
    transform.position = Vec3(0.0f, 1.5f, 0.0f);
    IrradianceVolume component;
    component.size = Vec3(8.3f, 3.3f, 4.3f);
    component.probeCounts = {6, 3, 4};
    component.blendDistance = 0.0f;
    component.intensity = 4.0f;
    component.live = true;
    const Entity volume = world.create(transform, component);
    attach(world, volume, bakeOne(fixture, world));
    SceneRendererDesc desc = description(false);
    desc.irradianceVolumes.liveSmoothing = 0.0f;
    desc.irradianceVolumes.liveProbesPerFrame = std::numeric_limits<u32>::max(); // no limit
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, desc);
    REQUIRE(renderer != nullptr);
    run(fixture, *renderer, world, 60);
    const f32 early = wallLight(fixture, *renderer, world, kLeftFace);
    run(fixture, *renderer, world, 60);
    const f32 late = wallLight(fixture, *renderer, world, kLeftFace);
    INFO("after 60 frames ", early, ", after 120 ", late);
    CHECK(early > 0.05f);
    CHECK(late < 1.05f * early);
}

TEST_CASE("an unlit panel goes on lighting a live volume")
{
    Fixture fixture;
    const std::optional<ShaderAsset> asset = deserializeShader(test_shaders::unlitShader());
    REQUIRE(asset.has_value());
    MaterialDesc panel;
    panel.shader = fixture.resources->createShader(*asset, "Unlit");
    World world;
    fixture.addRooms(world);
    // In the right room, whose walls nothing else lights.
    fixture.addBox(world, Vec3(3.8f, 0.2f, -1.9f), Vec3(3.95f, 2.8f, 1.9f),
                   fixture.resources->createMaterial(panel));
    const Entity volume = addRoomVolume(world);
    world.get<IrradianceVolume>(volume).live = true;
    attach(world, volume, bakeOne(fixture, world));
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    const f32 baked = wallLight(fixture, *renderer, world, kRightFace);
    run(fixture, *renderer, world, 20);
    CHECK(baked > 0.02f);
    CHECK(wallLight(fixture, *renderer, world, kRightFace) == doctest::Approx(baked).epsilon(0.1));
}

TEST_CASE("without a sky the openings of a live volume keep the light of the background")
{
    Fixture fixture;
    World world;
    fixture.addBox(world, Vec3(-0.1f, 0.0f, -2.0f), Vec3(0.1f, 3.0f, 2.0f), fixture.white);
    const Entity volume = addRoomVolume(world);
    world.get<IrradianceVolume>(volume).live = true;
    SceneRendererDesc desc = description(false);
    desc.clearColor = Vec4(0.5f, 0.6f, 0.7f, 1.0f);
    IrradianceVolumeBakeDesc bake;
    bake.renderer = desc;
    auto baked = bakeIrradianceVolumes(*fixture.device, *fixture.resources, world, bake);
    REQUIRE(baked.hasValue());
    REQUIRE(baked->size() == 1);
    attach(world, volume, baked->front().data);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, desc);
    REQUIRE(renderer != nullptr);
    const f32 before = wallLight(fixture, *renderer, world, kLeftFace);
    run(fixture, *renderer, world, 20);
    CHECK(before > 0.2f);
    CHECK(wallLight(fixture, *renderer, world, kLeftFace) == doctest::Approx(before).epsilon(0.1));
}

TEST_CASE("a live volume keeps its light while other volumes come and go")
{
    Fixture fixture;
    World world;
    fixture.addRooms(world);
    const Entity volume = addRoomVolume(world);
    world.get<IrradianceVolume>(volume).live = true;
    const ProbeData data = bakeOne(fixture, world);
    attach(world, volume, data);
    addSpot(world, 1.0f);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    run(fixture, *renderer, world, 20);
    const f32 lit = wallLight(fixture, *renderer, world, kRightFace);
    CHECK(lit > 0.05f);

    // A volume before it moves its probes in the atlas (from the first row across two), and one after the
    // other the atlases are packed for both, then for it alone.
    IrradianceVolume other = world.get<IrradianceVolume>(volume);
    other.priority = 1;
    Transform away;
    away.position = Vec3(0.0f, 100.0f, 0.0f);
    const Entity second = world.create(away, other);
    attach(world, second, data);
    CHECK(wallLight(fixture, *renderer, world, kRightFace) == doctest::Approx(lit).epsilon(0.01));
    CHECK(renderer->stats().irradianceVolumeUploads == 1);
    world.destroy(second);
    CHECK(wallLight(fixture, *renderer, world, kRightFace) == doctest::Approx(lit).epsilon(0.01));
    CHECK(renderer->stats().irradianceVolumeUploads == 1);
}

// --- volumes with two states (docs/adr/0078-irradiance-volumes-with-two-states.md)
// -------------------------------

TEST_CASE("inside an alternate light region a live volume lights the second state of the place")
{
    Fixture fixture;
    MaterialDesc paint;
    paint.parameters.metallicFactor = 0.0f;
    paint.parameters.roughnessFactor = 1.0f;
    paint.parameters.baseColorFactor = Vec4(0.8f, 0.05f, 0.05f, 1.0f);
    const MaterialHandle red = fixture.resources->createMaterial(paint);
    paint.parameters.baseColorFactor = Vec4(0.05f, 0.8f, 0.05f, 1.0f);
    const MaterialHandle green = fixture.resources->createMaterial(paint);

    // The wall that the lamp of the right room lights is red today and green in the other state.
    World world;
    fixture.addRooms(world);
    addSpot(world, 1.0f);
    const Entity volume = addRoomVolume(world);
    world.get<IrradianceVolume>(volume).live = true;
    const Entity wall = fixture.addBox(world, Vec3(3.8f, 0.0f, -2.0f), Vec3(3.95f, 3.0f, 2.0f), red);
    const ProbeData today = bakeOne(fixture, world);
    world.get<RenderMesh>(wall).material = green;
    const ProbeData then = bakeOne(fixture, world);
    world.get<RenderMesh>(wall).material = red;

    const auto colorOf = [&](SceneRenderer& renderer) {
        static_cast<void>(wallLight(fixture, renderer, world, kRightFace));
        return fixture.radiance(renderer, kRightFace);
    };
    attach(world, volume, then);
    auto reference = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(reference != nullptr);
    const Vec3 expected = colorOf(*reference);
    CHECK(expected.g > 3.0f * expected.r);

    world.set(volume, RenderIrradianceVolume{.data = std::make_shared<const ProbeData>(today),
                                             .alternate = std::make_shared<const ProbeData>(then)});
    Transform lantern;
    lantern.position = Vec3(3.0f, 1.5f, 0.0f);
    const Entity region = world.create(lantern, AlternateLightRegion{.radius = 0.0f});
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    run(fixture, *renderer, world, 20);
    const Vec3 before = colorOf(*renderer);
    CHECK(before.r > 3.0f * before.g);

    world.get<AlternateLightRegion>(region).radius = 5.0f;
    run(fixture, *renderer, world, 20);
    const Vec3 inside = colorOf(*renderer);
    INFO("inside ", inside.r, " ", inside.g, ", baked ", expected.r, " ", expected.g);
    CHECK(inside.g == doctest::Approx(expected.g).epsilon(0.15));
    CHECK(inside.r < 0.3f * inside.g);

    // A region that ends before the wall leaves it as it is today.
    world.get<AlternateLightRegion>(region).radius = 0.5f;
    run(fixture, *renderer, world, 20);
    const Vec3 after = colorOf(*renderer);
    CHECK(after.r == doctest::Approx(before.r).epsilon(0.05));
    CHECK(after.g == doctest::Approx(before.g).epsilon(0.05));
}

TEST_CASE("a wall that stands in the second state alone holds the light back inside its region")
{
    Fixture fixture;
    World world;
    fixture.addRooms(world);
    const Entity volume = addRoomVolume(world);
    world.get<IrradianceVolume>(volume).live = true;
    // The wall between the rooms: gone today, standing in the other state.
    Entity middle;
    world.query<const Transform, const RenderMesh>().each(
        [&](Entity entity, const Transform& t, const RenderMesh&) {
            if (t.position.x == 0.0f && t.scale.x < 0.3f)
            {
                middle = entity;
            }
        });
    REQUIRE(world.isAlive(middle));
    const ProbeData walled = bakeOne(fixture, world);
    world.get<Transform>(middle).position.y = -50.0f;
    const ProbeData open = bakeOne(fixture, world);
    world.set(volume, RenderIrradianceVolume{.data = std::make_shared<const ProbeData>(open),
                                             .alternate = std::make_shared<const ProbeData>(walled)});
    // Shown at the wall's place, so that the volume's light can be looked at.
    world.get<Transform>(middle).position.y = 1.5f;
    Transform lantern;
    lantern.position = Vec3(0.0f, 1.5f, 0.0f);
    const Entity region = world.create(lantern, AlternateLightRegion{.radius = 0.0f});
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    world.get<IrradianceVolume>(volume).live = false;
    const f32 baked = wallLight(fixture, *renderer, world, kRightFace);
    world.get<IrradianceVolume>(volume).live = true;
    run(fixture, *renderer, world, 20);
    const f32 through = wallLight(fixture, *renderer, world, kRightFace);
    world.get<AlternateLightRegion>(region).radius = 8.0f;
    run(fixture, *renderer, world, 20);
    const f32 lit = wallLight(fixture, *renderer, world, kLeftFace);
    const f32 held = wallLight(fixture, *renderer, world, kRightFace);
    INFO("today ", through, " (baked ", baked, "), other state ", held, ", lit side ", lit);
    CHECK(baked > 0.01f);
    CHECK(through == doctest::Approx(baked).epsilon(0.1));
    CHECK(held < 0.05f * through);
    CHECK(lit > 0.05f);

    // Without its second state the volume goes back to the first, probes inside the wall included.
    world.set(volume, RenderIrradianceVolume{.data = world.get<RenderIrradianceVolume>(volume).data});
    run(fixture, *renderer, world, 20);
    CHECK(wallLight(fixture, *renderer, world, kRightFace) == doctest::Approx(through).epsilon(0.02));
}
