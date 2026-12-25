// Contact shadows in the renderer (docs/adr/0073-reflection-and-irradiance-probes.md): the march towards the
// light through the depth copy, for a point light without a shadow map and for the shadowed directional
// light, the switches on the lights and in PostProcessSettings, no shadowing of a surface by itself, bound
// and bindless alike; and frames drawn again at the same instant (RenderView::deltaSeconds 0) that stay the
// same. Every test checks that the validation layers report nothing.

#include <illusion/assets/Image.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/ReadbackRing.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <doctest/doctest.h>
#include <glm/gtc/packing.hpp>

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

using namespace illusion;

namespace
{

constexpr u32 kSize = 128;

SceneRendererDesc description(bool bindless)
{
    SceneRendererDesc desc;
    desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
    desc.bindless = bindless;
    desc.clearColor = Vec4(0, 0, 0, 1);
    desc.ambient = Vec3(0.02f);
    desc.shadows.enabled = false;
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
    MaterialHandle matte;
    MaterialHandle glossy;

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
        sphere = resources->createMesh(makeSphere(0.5f, 48, 24), "Sphere");
        MaterialDesc white;
        white.parameters.baseColorFactor = Vec4(0.8f, 0.8f, 0.8f, 1.0f);
        white.parameters.metallicFactor = 0.0f;
        white.parameters.roughnessFactor = 1.0f;
        matte = resources->createMaterial(white);
        MaterialDesc wet = white;
        wet.parameters.roughnessFactor = 0.1f;
        glossy = resources->createMaterial(wet);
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
};

// A 6 m floor with a 0.2 m cube standing on it at the origin and a point light up and to its +x side.
Entity addCasterScene(Fixture& fixture, World& world, bool contactShadows)
{
    fixture.addBox(world, Vec3(-3.0f, -0.2f, -3.0f), Vec3(3.0f, 0.0f, 3.0f), fixture.matte);
    fixture.addBox(world, Vec3(-0.1f, 0.0f, -0.1f), Vec3(0.1f, 0.2f, 0.1f), fixture.matte);
    Transform lamp;
    lamp.position = Vec3(1.0f, 1.0f, 0.0f);
    PointLight light;
    light.intensity = 6.0f;
    light.range = 6.0f;
    light.castShadows = false;
    light.contactShadows = contactShadows;
    const Entity entity = world.create(lamp, light);
    fixture.lookFrom(Vec3(-1.4f, 1.0f, 0.7f), Vec3(-0.1f, 0.05f, 0.0f));
    return entity;
}

usize differingPixels(const std::vector<std::byte>& a, const std::vector<std::byte>& b, int tolerance)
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
    CHECK(differingPixels(data, expected->data, 12) <= kSize * kSize / 100);
}

} // namespace

TEST_CASE("a small caster's contact shadow falls under a point light that casts no shadow map")
{
    Fixture fixture;
    const Vec3 shadowed(-0.16f, 0.0f, 0.0f);
    const Vec3 lit(0.3f, 0.0f, 0.25f);
    std::vector<std::byte> bound;
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(bindless));
        REQUIRE(renderer != nullptr);
        World world;
        const Entity lamp = addCasterScene(fixture, world, true);
        fixture.render(*renderer, world);
        const f32 withShadow = luminance(fixture.radiance(*renderer, shadowed));
        const f32 litWith = luminance(fixture.radiance(*renderer, lit));
        const std::vector<std::byte> image = fixture.image();

        world.get<PointLight>(lamp).contactShadows = false;
        fixture.render(*renderer, world);
        const f32 withoutShadow = luminance(fixture.radiance(*renderer, shadowed));
        const f32 litWithout = luminance(fixture.radiance(*renderer, lit));
        INFO("shadowed ", withShadow, " / ", withoutShadow, ", lit ", litWith, " / ", litWithout);
        CHECK(withoutShadow > 0.05f);
        CHECK(withShadow < 0.5f * withoutShadow);
        CHECK(litWith == doctest::Approx(litWithout).epsilon(0.02));
        if (!bindless)
        {
            bound = image;
        }
        else if (renderer->usesBindless())
        {
            CHECK(differingPixels(image, bound, 12) <= kSize * kSize / 100);
        }
    }
    golden("contact-shadows", bound);
}

TEST_CASE("the sun and the moon of a SkyAtmosphere cast contact shadows while the atmosphere casts shadows")
{
    Fixture fixture;
    const Vec3 shadowed(-0.16f, 0.0f, 0.0f);
    const Vec3 lit(0.3f, 0.0f, 0.25f);
    World world;
    world.destroy(addCasterScene(fixture, world, false)); // the caster without its lamp
    SkyAtmosphere sky;
    sky.sunTilt = 0.0f;
    sky.skyIntensity = 0.02f; // little light but the sun's or the moon's
    sky.moonIntensity = 2.0f;
    const Entity skyEntity = world.create(sky);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    const auto measure = [&](Vec3 point, bool castShadows, bool contactShadows) {
        world.get<SkyAtmosphere>(skyEntity).castShadows = castShadows;
        world.get<SkyAtmosphere>(skyEntity).contactShadows = contactShadows;
        fixture.render(*renderer, world);
        return luminance(fixture.radiance(*renderer, point));
    };
    // At 9 the sun, at 21 the full moon stands 45 degrees high on the caster's +x side.
    for (const f32 hours : {9.0f, 21.0f})
    {
        CAPTURE(hours);
        world.get<SkyAtmosphere>(skyEntity).timeOfDay = hours;
        const f32 open = measure(shadowed, true, false);
        CHECK(open > 0.05f);
        CHECK(measure(shadowed, true, true) < 0.5f * open);
        CHECK(measure(shadowed, false, true) == doctest::Approx(open).epsilon(0.02));
        CHECK(measure(lit, true, true) == doctest::Approx(measure(lit, true, false)).epsilon(0.02));
        // The surface is about 1.7 m from the camera: beyond maxDistance it has no contact shadow.
        PostProcessSettings post = renderer->postProcessSettings();
        post.contactShadows.maxDistance = 1.0f;
        renderer->setPostProcessSettings(post);
        CHECK(measure(shadowed, true, true) == doctest::Approx(open).epsilon(0.02));
        post.contactShadows.maxDistance = ContactShadowSettings{}.maxDistance;
        renderer->setPostProcessSettings(post);
    }
}

TEST_CASE("the sun's contact shadows have no limit at an infinite distance or in an orthographic view")
{
    Fixture fixture;
    const Vec3 shadowed(-0.16f, 0.0f, 0.0f);
    World world;
    world.destroy(addCasterScene(fixture, world, false)); // the caster without its lamp
    SkyAtmosphere sky;
    sky.sunTilt = 0.0f;
    sky.timeOfDay = 9.0f; // the sun 45 degrees high on the caster's +x side
    sky.skyIntensity = 0.02f;
    const Entity skyEntity = world.create(sky);
    const SceneRendererDesc desc = description(false);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, desc);
    REQUIRE(renderer != nullptr);
    const auto measure = [&](bool contactShadows) {
        world.get<SkyAtmosphere>(skyEntity).contactShadows = contactShadows;
        fixture.render(*renderer, world);
        return luminance(fixture.radiance(*renderer, shadowed));
    };
    SUBCASE("infinite distance")
    {
        PostProcessSettings post = desc.post;
        post.contactShadows.maxDistance = std::numeric_limits<f32>::infinity();
        renderer->setPostProcessSettings(post);
    }
    SUBCASE("orthographic view from beyond the distance")
    {
        Transform camera;
        camera.position = Vec3(0.0f, 40.0f, 30.0f);
        camera.rotation = glm::quatLookAt(glm::normalize(-camera.position), Vec3(0, 1, 0));
        Camera lens;
        lens.projection = CameraProjection::Orthographic;
        lens.orthoHeight = 1.5f;
        lens.farPlane = 100.0f;
        fixture.view = RenderView::fromCamera(camera, lens, 1.0f);
    }
    const f32 open = measure(false);
    CHECK(open > 0.05f);
    CHECK(measure(true) < 0.5f * open);
}

TEST_CASE("contact shadows are turned off by the post-processing settings and beyond their distance")
{
    Fixture fixture;
    const Vec3 shadowed(-0.16f, 0.0f, 0.0f);
    World world;
    addCasterScene(fixture, world, true);
    SceneRendererDesc on = description(false);
    SceneRendererDesc off = on;
    off.post.contactShadows.enabled = false;
    SceneRendererDesc near = on;
    near.post.contactShadows.maxDistance = 1.0f; // the lamp is about 2.5 m from the camera
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, on);
    REQUIRE(renderer != nullptr);
    fixture.render(*renderer, world);
    const f32 shadow = luminance(fixture.radiance(*renderer, shadowed));
    for (const SceneRendererDesc& desc : {off, near})
    {
        renderer->setPostProcessSettings(desc.post);
        fixture.render(*renderer, world);
        const f32 light = luminance(fixture.radiance(*renderer, shadowed));
        INFO("shadow ", shadow, " light ", light);
        CHECK(shadow < 0.5f * light);
    }
}

TEST_CASE("the shadowed directional light's contact shadows do not shadow flat or curved surfaces themselves")
{
    Fixture fixture;
    World world;
    // A floor and a ball floating higher than a contact shadow reaches, under a low sun and seen at a grazing
    // angle: nothing on screen may change when contact shadows are turned on.
    fixture.addBox(world, Vec3(-6.0f, -0.2f, -6.0f), Vec3(6.0f, 0.0f, 6.0f), fixture.matte);
    Transform ball;
    ball.position = Vec3(0.0f, 1.0f, 0.0f);
    world.create(ball, RenderMesh{fixture.sphere, 0, fixture.matte});
    Transform sun;
    sun.rotation = glm::quatLookAt(glm::normalize(Vec3(-1.0f, -0.35f, -0.4f)), Vec3(0, 1, 0));
    DirectionalLight light;
    light.castShadows = true;
    light.contactShadows = true;
    const Entity sunEntity = world.create(sun, light);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    for (const Vec3 eye : {Vec3(-2.5f, 0.35f, 2.5f), Vec3(2.0f, 1.6f, 2.0f)})
    {
        CAPTURE(eye);
        fixture.lookFrom(eye, Vec3(0.0f, 0.6f, 0.0f));
        world.get<DirectionalLight>(sunEntity).contactShadows = true;
        fixture.render(*renderer, world);
        const std::vector<std::byte> on = fixture.image();
        world.get<DirectionalLight>(sunEntity).contactShadows = false;
        fixture.render(*renderer, world);
        const std::vector<std::byte> off = fixture.image();
        CHECK(differingPixels(on, off, 2) <= 4u);
    }
}

TEST_CASE("frames drawn again at the same instant keep their film grain and reflections")
{
    Fixture fixture;
    World world;
    fixture.addBox(world, Vec3(-3.0f, -0.2f, -3.0f), Vec3(3.0f, 0.0f, 3.0f), fixture.glossy);
    fixture.addBox(world, Vec3(-0.5f, 0.0f, -1.5f), Vec3(0.5f, 1.0f, -0.5f), fixture.matte);
    Transform sun;
    sun.rotation = glm::quatLookAt(glm::normalize(Vec3(0.3f, -1.0f, -0.4f)), Vec3(0, 1, 0));
    world.create(sun, DirectionalLight{Vec3(1.0f), 1.0f});
    PostEffects effects;
    effects.autoExposure = false;
    effects.grain = 1.0f;
    world.create(Transform{}, effects);
    SceneRendererDesc desc = description(false);
    desc.post.reflections.enabled = true;
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, desc);
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(0.0f, 1.0f, 3.0f), Vec3(0.0f, 0.2f, -1.0f));
    for (int frame = 0; frame < 3; ++frame)
    {
        fixture.render(*renderer, world);
    }

    // A paused game whose capture waits for a load draws its last instant again, for as many frames as the
    // load takes: the image may not depend on their number. Reflections read the previous frame, so the
    // comparison starts at the first frame drawn again.
    fixture.view.deltaSeconds = 0.0f;
    fixture.render(*renderer, world);
    const std::vector<std::byte> first = fixture.image();
    for (int frame = 0; frame < 4; ++frame)
    {
        fixture.render(*renderer, world);
    }
    CHECK(differingPixels(fixture.image(), first, 0) == 0u);

    // Time moving on moves the grain.
    fixture.view.deltaSeconds = 1.0f / 60.0f;
    fixture.render(*renderer, world);
    CHECK(differingPixels(fixture.image(), first, 0) > kSize * kSize / 10);
}
