// The Water shading model and builtin:/shader/water (docs/adr/0078-water.md): the bed seen through the
// surface, bent, darker with depth and faded in at the shore, mirrored surroundings, the view from below,
// scattered light, fog and foam, bound and bindless alike. Every test checks that the validation layers
// report nothing.

#include <illusion/assets/Image.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/ecs/Wind.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/ReadbackRing.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneComponents.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <doctest/doctest.h>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace illusion::test_shaders
{
std::span<const std::byte> foamShader() noexcept;
} // namespace illusion::test_shaders

using namespace illusion;

namespace
{

constexpr u32 kSize = 192;

SceneRendererDesc description(bool bindless)
{
    SceneRendererDesc desc;
    desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
    desc.bindless = bindless;
    desc.clearColor = Vec4(0, 0, 0, 1);
    desc.ambient = Vec3(0.0f);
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
    MeshHandle plane;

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
        plane = resources->createMesh(makePlane(1.0f), "Plane");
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

    [[nodiscard]] MaterialHandle matte(Vec3 color, Vec3 emission = Vec3(0.0f)) const
    {
        MaterialDesc desc;
        desc.parameters.baseColorFactor = Vec4(color, 1.0f);
        desc.parameters.metallicFactor = 0.0f;
        desc.parameters.roughnessFactor = 1.0f;
        desc.parameters.emissiveFactor = emission;
        return resources->createMaterial(desc);
    }

    // Clear, still water with an even edge; @p parameters replace or add to that.
    [[nodiscard]] MaterialHandle water(std::vector<ShaderParameterValue> parameters = {}) const
    {
        MaterialDesc desc;
        desc.shader = resources->waterShader();
        desc.parameters.doubleSided = true;
        desc.shaderParameters = {
            {"clearColor", {1.0f, 1.0f, 1.0f}}, {"murk", {0.0f}},       {"shoreFade", {0.0f}},
            {"waveSteepness", {0.0f}},          {"refraction", {0.0f}}, {"caustics", {0.0f}}};
        for (ShaderParameterValue& value : parameters)
        {
            std::erase_if(desc.shaderParameters,
                          [&](const ShaderParameterValue& old) { return old.name == value.name; });
            desc.shaderParameters.push_back(std::move(value));
        }
        return resources->createMaterial(desc);
    }

    Entity addBox(World& world, Vec3 min, Vec3 max, MaterialHandle material) const
    {
        Transform transform;
        transform.position = (min + max) * 0.5f;
        transform.scale = max - min;
        return world.create(transform, RenderMesh{cube, 0, material});
    }

    // Water of @p size metres at height 0.
    Entity addWater(World& world, MaterialHandle material, f32 size = 8.0f) const
    {
        Transform transform;
        transform.scale = Vec3(size, 1.0f, size);
        return world.create(transform, RenderMesh{plane, 0, material});
    }
};

// The sun shining along @p direction.
Entity addSun(World& world, Vec3 direction = Vec3(0.0f, -1.0f, -0.001f))
{
    Transform transform;
    transform.rotation = glm::quatLookAt(glm::normalize(direction), Vec3(0, 0, 1));
    return world.create(transform, DirectionalLight{Vec3(1.0f), 3.0f, false});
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

TEST_CASE("water shows its bed darker and greener with its depth")
{
    Fixture fixture;
    const MaterialHandle bed = fixture.matte(Vec3(0.6f));
    World world;
    fixture.addBox(world, Vec3(-4.0f, -0.7f, -4.0f), Vec3(0.0f, -0.5f, 4.0f), bed);
    fixture.addBox(world, Vec3(0.0f, -2.2f, -4.0f), Vec3(4.0f, -2.0f, 4.0f), bed);
    addSun(world);
    fixture.lookFrom(Vec3(0.0f, 6.0f, 0.5f), Vec3(0.0f));
    const Vec3 clear(0.5f, 0.8f, 0.7f); // what a metre of the water leaves of white light
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(bindless));
        REQUIRE(renderer != nullptr);
        fixture.render(*renderer, world);
        CHECK(renderer->stats().waterSurfaces == 0);
        const Vec3 dry = fixture.radiance(*renderer, Vec3(-1.0f, -0.5f, 0.0f));
        REQUIRE(dry.x > 0.1f);

        const Entity water = fixture.addWater(
            world, fixture.water({{"clearColor", {clear.x, clear.y, clear.z}}, {"clearDepth", {1.0f}}}));
        fixture.render(*renderer, world);
        CHECK(renderer->stats().waterSurfaces == 1);
        for (const auto& [x, depth] : {std::pair{-1.0f, 0.5f}, std::pair{1.0f, 2.0f}})
        {
            CAPTURE(depth);
            const Vec3 wet = fixture.radiance(*renderer, Vec3(x, 0.0f, 0.0f));
            // Down with the light and up with the view, less the 2% that the surface mirrors.
            const Vec3 expected = dry * 0.98f * glm::pow(clear, Vec3(2.0f * depth));
            for (glm::length_t i = 0; i < 3; ++i)
            {
                CHECK(wet[i] == doctest::Approx(expected[i]).epsilon(0.05));
            }
        }
        world.destroy(water);
    }
}

TEST_CASE("water bends the view of its bed by the index of refraction")
{
    Fixture fixture;
    constexpr f32 kDepth = 1.0f;
    const Vec3 eye(0.0f, 1.6f, 2.0f);
    // Where the view through the surface at the origin meets the bed, bent and straight.
    const Vec3 view = glm::normalize(-eye);
    const Vec3 bent = glm::refract(view, Vec3(0.0f, 1.0f, 0.0f), 1.0f / 1.333f);
    const f32 bentZ = bent.z / -bent.y * kDepth;
    const f32 straightZ = view.z / -view.y * kDepth;
    REQUIRE(bentZ - straightZ > 0.3f);

    World world;
    fixture.addBox(world, Vec3(-4.0f, -kDepth - 0.2f, -5.0f), Vec3(4.0f, -kDepth, 4.0f),
                   fixture.matte(Vec3(0.02f)));
    fixture.addBox(world, Vec3(-4.0f, -kDepth, bentZ - 0.12f), Vec3(4.0f, -kDepth + 0.005f, bentZ + 0.12f),
                   fixture.matte(Vec3(0.9f)));
    addSun(world);
    const Entity water = fixture.addWater(world, fixture.water({{"refraction", {1.0f}}}));
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(eye, Vec3(0.0f));
    fixture.render(*renderer, world);
    const f32 refracted = luminance(fixture.radiance(*renderer, Vec3(0.0f)));
    world.get<RenderMesh>(water).material = fixture.water();
    fixture.render(*renderer, world);
    const f32 straight = luminance(fixture.radiance(*renderer, Vec3(0.0f)));
    INFO("refracted ", refracted, ", straight ", straight);
    CHECK(refracted > 0.5f);
    CHECK(straight < 0.1f);
}

TEST_CASE("bent water does not smear what stands in front of it")
{
    Fixture fixture;
    World world;
    fixture.addBox(world, Vec3(-4.0f, -2.2f, -4.0f), Vec3(4.0f, -2.0f, 4.0f), fixture.matte(Vec3(0.3f)));
    // A glowing bar above the water: the bent view of the bed behind it passes through its place on the
    // screen.
    fixture.addBox(world, Vec3(-0.6f, 0.4f, 0.4f), Vec3(0.6f, 0.6f, 0.6f),
                   fixture.matte(Vec3(0.0f), Vec3(0.0f, 5.0f, 0.0f)));
    addSun(world);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(0.0f, 1.6f, 2.5f), Vec3(0.0f, 0.0f, -0.4f));
    fixture.render(*renderer, world);
    const std::vector<std::byte> dry = fixture.image();
    fixture.addWater(world, fixture.water({{"refraction", {1.0f}}}));
    fixture.render(*renderer, world);
    const std::vector<std::byte> wet = fixture.image();
    const auto green = [](const std::vector<std::byte>& image, usize pixel) {
        return std::to_integer<int>(image[pixel * 4 + 1]) - std::to_integer<int>(image[pixel * 4]);
    };
    usize bar = 0;
    usize smeared = 0;
    for (usize i = 0; i < dry.size() / 4; ++i)
    {
        bar += green(dry, i) > 40 ? 1u : 0u;
        smeared += green(dry, i) <= 8 && green(wet, i) > 40 ? 1u : 0u;
    }
    CHECK(bar > 100u);
    CHECK(smeared == 0u);
}

TEST_CASE("water fades in from the shore")
{
    Fixture fixture;
    World world;
    const MaterialHandle bed = fixture.matte(Vec3(0.6f));
    fixture.addBox(world, Vec3(-4.0f, -0.21f, -4.0f), Vec3(0.0f, -0.01f, 4.0f), bed);
    fixture.addBox(world, Vec3(0.0f, -1.2f, -4.0f), Vec3(4.0f, -1.0f, 4.0f), bed);
    addSun(world);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(0.0f, 6.0f, 0.5f), Vec3(0.0f));
    fixture.render(*renderer, world);
    const f32 dry = luminance(fixture.radiance(*renderer, Vec3(-1.0f, 0.0f, 0.0f)));
    // Water as thick as ink, so that its edge would be a line.
    const ShaderParameterValue ink{"clearColor", {0.001f, 0.001f, 0.001f}};
    const ShaderParameterValue thick{"clearDepth", {0.01f}};
    const Entity water = fixture.addWater(world, fixture.water({ink, thick, {"shoreFade", {0.5f}}}));
    fixture.render(*renderer, world);
    CHECK(luminance(fixture.radiance(*renderer, Vec3(-1.0f, 0.0f, 0.0f))) ==
          doctest::Approx(dry).epsilon(0.02));
    CHECK(luminance(fixture.radiance(*renderer, Vec3(1.0f, 0.0f, 0.0f))) < 0.05f * dry);
    world.get<RenderMesh>(water).material = fixture.water({ink, thick});
    fixture.render(*renderer, world);
    CHECK(luminance(fixture.radiance(*renderer, Vec3(-1.0f, 0.0f, 0.0f))) < 0.05f * dry);
}

TEST_CASE("water mirrors what stands behind it in the first frame")
{
    Fixture fixture;
    World world;
    fixture.addBox(world, Vec3(-4.0f, -1.2f, -4.0f), Vec3(4.0f, -1.0f, 4.0f), fixture.matte(Vec3(0.0f)));
    fixture.addBox(world, Vec3(-1.0f, -1.0f, -2.2f), Vec3(1.0f, 1.0f, -2.0f),
                   fixture.matte(Vec3(0.0f), Vec3(10.0f, 0.0f, 0.0f)));
    // Black water: nothing is seen through it.
    fixture.addWater(world, fixture.water({{"roughness", {0.0f}},
                                           {"clearColor", {0.001f, 0.001f, 0.001f}},
                                           {"clearDepth", {0.01f}}}));
    const Vec3 eye(0.0f, 0.5f, 2.5f);
    // The mirrored view from this point of the surface meets the board half a metre above the water.
    const Vec3 surface(0.0f, 0.0f, 2.5f - 4.5f * 0.5f);
    fixture.lookFrom(eye, surface);
    SceneRendererDesc desc = description(false);
    desc.post.reflections.enabled = true;
    desc.post.reflections.maxDistance = 10.0f;
    auto mirroring = SceneRenderer::create(*fixture.device, *fixture.resources, desc);
    REQUIRE(mirroring != nullptr);
    fixture.render(*mirroring, world);
    const Vec3 mirrored = fixture.radiance(*mirroring, surface);
    auto plain = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(plain != nullptr);
    fixture.render(*plain, world);
    const Vec3 without = fixture.radiance(*plain, surface);
    // Schlick's reflectance for the 12.5 degrees between the view and the surface.
    const f32 cosine = glm::normalize(eye - surface).y;
    const f32 reflectance = 0.02f + 0.98f * std::pow(1.0f - cosine, 5.0f);
    INFO("mirrored ", mirrored.x, ", without ", without.x, ", reflectance ", reflectance);
    CHECK(mirrored.x == doctest::Approx(10.0f * reflectance).epsilon(0.25));
    CHECK(mirrored.y < 0.05f);
    CHECK(without.x < 0.05f);
}

TEST_CASE("water mirrors what its rays pass behind without holes")
{
    Fixture fixture;
    World world;
    fixture.addBox(world, Vec3(-4.0f, -1.2f, -4.0f), Vec3(4.0f, -1.0f, 4.0f), fixture.matte(Vec3(0.0f)));
    fixture.addBox(world, Vec3(-3.0f, 1.69f, -10.1f), Vec3(3.0f, 1.9f, -10.0f),
                   fixture.matte(Vec3(0.0f), Vec3(10.0f, 0.0f, 0.0f)));
    fixture.addWater(world, fixture.water({{"roughness", {0.0f}},
                                           {"clearColor", {0.001f, 0.001f, 0.001f}},
                                           {"clearDepth", {0.01f}}}));
    const Vec3 eye(0.0f, 0.75f, 3.5f);
    fixture.lookFrom(eye, Vec3(0.0f, 0.5f, -4.0f));
    SceneRendererDesc desc = description(false);
    desc.post.reflections.enabled = true;
    desc.post.reflections.maxDistance = 60.0f;
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, desc);
    REQUIRE(renderer != nullptr);
    fixture.render(*renderer, world);
    // The rays from here pass below the board and are behind it on the screen two metres later, where steps
    // of some pixels would hit it and those of others miss it.
    f32 least = 1.0e9f;
    f32 most = 0.0f;
    for (int i = -12; i <= 12; ++i)
    {
        const f32 red = fixture.radiance(*renderer, Vec3(0.08f * static_cast<f32>(i), 0.0f, -1.0f)).x;
        least = std::min(least, red);
        most = std::max(most, red);
    }
    INFO("least ", least, ", most ", most);
    CHECK(most > 0.3f);
    CHECK(least > 0.8f * most);
}

TEST_CASE("from below, water shows the world above only within its window")
{
    Fixture fixture;
    World world;
    // A glowing ceiling over the water and a glowing wall far away, on the straight view past the window.
    const MaterialHandle glow = fixture.matte(Vec3(0.0f), Vec3(2.0f));
    fixture.addBox(world, Vec3(-0.8f, 1.0f, -0.8f), Vec3(0.8f, 1.2f, 0.8f), glow);
    fixture.addBox(world, Vec3(-3.0f, 0.1f, -3.8f), Vec3(3.0f, 3.0f, -3.6f), glow);
    fixture.addWater(world, fixture.water({{"refraction", {1.0f}}}));
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(0.0f, -1.0f, 0.0f), Vec3(0.0f, 0.0f, -0.6f));
    fixture.render(*renderer, world);
    CHECK(luminance(fixture.radiance(*renderer, Vec3(0.0f, 0.0f, -0.12f))) > 1.5f);
    // 60 degrees from the vertical, beyond the 48.6 of the window: everything is mirrored.
    CHECK(luminance(fixture.radiance(*renderer, Vec3(0.0f, 0.0f, -1.73f))) < 0.05f);
}

TEST_CASE("murky water scatters the light of the sun and of lamps")
{
    Fixture fixture;
    World world;
    fixture.addBox(world, Vec3(-4.0f, -2.2f, -4.0f), Vec3(4.0f, -2.0f, 4.0f), fixture.matte(Vec3(0.0f)));
    const Entity water = fixture.addWater(world, fixture.water());
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(0.0f, 3.0f, 1.5f), Vec3(0.0f));
    const MaterialHandle clear = world.get<RenderMesh>(water).material;
    const MaterialHandle murky = fixture.water({{"murkColor", {0.3f, 0.6f, 0.3f}}, {"murk", {1.0f}}});
    for (const bool sun : {true, false})
    {
        CAPTURE(sun);
        Transform lamp;
        lamp.position = Vec3(0.3f, 1.0f, 0.0f);
        PointLight light;
        light.intensity = 10.0f;
        light.range = 6.0f;
        const Entity entity = sun ? addSun(world) : world.create(lamp, light);
        world.get<RenderMesh>(water).material = clear;
        fixture.render(*renderer, world);
        const Vec3 dark = fixture.radiance(*renderer, Vec3(-0.5f, 0.0f, 0.0f));
        world.get<RenderMesh>(water).material = murky;
        fixture.render(*renderer, world);
        const Vec3 lit = fixture.radiance(*renderer, Vec3(-0.5f, 0.0f, 0.0f));
        INFO("dark ", dark.y, ", lit ", lit.y);
        CHECK(lit.y > dark.y + 0.02f);
        CHECK(lit.y > 1.15f * lit.x);
        world.destroy(entity);
    }
}

TEST_CASE("clear water leaves the fog in front of it as it is")
{
    Fixture fixture;
    World world;
    fixture.addBox(world, Vec3(-8.0f, -0.4f, -8.0f), Vec3(8.0f, -0.2f, 8.0f), fixture.matte(Vec3(0.6f)));
    addSun(world);
    VolumetricFog fog;
    fog.density = 0.08f;
    fog.heightFalloff = 0.0f;
    fog.noiseAmount = 0.0f;
    world.create(Transform{}, fog);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(0.0f, 8.0f, 2.0f), Vec3(0.0f));
    for (int frame = 0; frame < 8; ++frame)
    {
        fixture.render(*renderer, world); // the fog settles over a few frames
    }
    const f32 dry = luminance(fixture.radiance(*renderer, Vec3(0.0f)));
    fixture.addWater(world, fixture.water());
    fixture.render(*renderer, world);
    const f32 wet = luminance(fixture.radiance(*renderer, Vec3(0.0f)));
    CHECK(wet == doctest::Approx(dry).epsilon(0.05));
}

TEST_CASE("foam covers the water with a lit surface")
{
    Fixture fixture;
    const std::optional<ShaderAsset> shader = deserializeShader(test_shaders::foamShader());
    REQUIRE(shader.has_value());
    MaterialDesc desc;
    desc.shader = fixture.resources->createShader(*shader, "Foam");
    // Whatever the material asks for, water is drawn over what lies behind it.
    desc.parameters.alphaMode = AlphaMode::Opaque;
    const MaterialHandle foam = fixture.resources->createMaterial(desc);
    desc.shaderParameters = {{"cover", {0.0f}}};
    const MaterialHandle none = fixture.resources->createMaterial(desc);
    World world;
    fixture.addBox(world, Vec3(-4.0f, -1.2f, -4.0f), Vec3(4.0f, -1.0f, 4.0f),
                   fixture.matte(Vec3(0.0f, 0.6f, 0.0f)));
    addSun(world);
    const Entity water = fixture.addWater(world, foam);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(0.0f, 4.0f, 2.0f), Vec3(0.0f));
    fixture.render(*renderer, world);
    CHECK(renderer->stats().waterSurfaces == 1);
    const Vec3 covered = fixture.radiance(*renderer, Vec3(0.0f));
    world.get<RenderMesh>(water).material = none;
    fixture.render(*renderer, world);
    const Vec3 bare = fixture.radiance(*renderer, Vec3(0.0f));
    INFO("covered ", covered.x, " ", covered.y, ", bare ", bare.x, " ", bare.y);
    CHECK(covered.x == doctest::Approx(0.7f * 3.0f / 3.14159f).epsilon(0.1));
    CHECK(covered.x > 2.5f * covered.y);
    CHECK(bare.y > 0.4f);
    CHECK(bare.x < 0.1f);
}

TEST_CASE("a rippled pond looks the same in the bound and the bindless path")
{
    Fixture fixture;
    std::vector<std::byte> bound;
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        SceneRendererDesc desc = description(bindless);
        desc.ambient = Vec3(0.25f, 0.3f, 0.35f);
        desc.clearColor = Vec4(0.25f, 0.3f, 0.35f, 1.0f);
        desc.post.reflections.enabled = true;
        auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, desc);
        REQUIRE(renderer != nullptr);
        World world;
        // A bank that slopes into the water, with stones as steps of its bed, and a post.
        Transform bank;
        bank.position = Vec3(0.0f, -0.55f, 0.0f);
        bank.rotation = glm::angleAxis(0.25f, Vec3(0.0f, 0.0f, 1.0f));
        bank.scale = Vec3(8.0f, 0.4f, 8.0f);
        world.create(bank, RenderMesh{fixture.cube, 0, fixture.matte(Vec3(0.45f, 0.36f, 0.25f))});
        const MaterialHandle stone = fixture.matte(Vec3(0.6f));
        for (int i = 0; i < 5; ++i)
        {
            const f32 x = -2.0f + static_cast<f32>(i) * 0.7f;
            fixture.addBox(world, Vec3(x, -1.5f, 0.2f), Vec3(x + 0.35f, -0.3f + x * 0.25f, 0.6f), stone);
        }
        fixture.addBox(world, Vec3(-0.3f, -1.5f, -0.9f), Vec3(-0.1f, 0.8f, -0.7f),
                       fixture.matte(Vec3(0.5f, 0.1f, 0.05f)));
        addSun(world, Vec3(-0.4f, -1.0f, -0.6f));
        world.create(Transform{}, Wind{}, WindState{.time = 3.0f, .previousTime = 3.0f});
        fixture.addWater(world, fixture.water({{"clearColor", {0.42f, 0.72f, 0.66f}},
                                               {"clearDepth", {1.5f}},
                                               {"murk", {0.25f}},
                                               {"shoreFade", {0.1f}},
                                               {"waveSteepness", {0.12f}},
                                               {"foam", {0.8f}},
                                               {"foamDepth", {0.2f}},
                                               {"caustics", {1.0f}},
                                               {"refraction", {1.0f}}}));
        fixture.lookFrom(Vec3(0.2f, 1.4f, 3.4f), Vec3(-0.1f, -0.1f, 0.0f));
        fixture.render(*renderer, world);
        const std::vector<std::byte> image = fixture.image();
        if (!bindless)
        {
            bound = image;
        }
        else if (renderer->usesBindless())
        {
            CHECK(differingPixels(image, bound, 12) <= kSize * kSize / 100);
        }
    }
    golden("water", bound);
}

namespace
{

// A striped bed under rippled water at @p center, seen from above under a slanting sun.
void addRippledPool(const Fixture& fixture, World& world, Vec3 center, MeshHandle surface)
{
    fixture.addBox(world, center + Vec3(-5.0f, -1.2f, -5.0f), center + Vec3(5.0f, -1.0f, 5.0f),
                   fixture.matte(Vec3(0.05f)));
    const MaterialHandle stripe = fixture.matte(Vec3(0.8f));
    for (int i = -3; i <= 3; ++i)
    {
        const f32 x = static_cast<f32>(i);
        fixture.addBox(world, center + Vec3(x, -1.0f, -5.0f), center + Vec3(x + 0.4f, -0.98f, 5.0f), stripe);
    }
    addSun(world, Vec3(-0.4f, -1.0f, -0.6f));
    Transform water;
    water.position = center;
    water.scale = Vec3(8.0f, 1.0f, 8.0f);
    world.create(water,
                 RenderMesh{surface, 0, fixture.water({{"waveSteepness", {0.3f}}, {"refraction", {1.0f}}})});
}

} // namespace

TEST_CASE("water ripples alike on meshes without tangents, with stretched and without texture coordinates")
{
    Fixture fixture;
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    const auto draw = [&](MeshHandle surface) {
        World world;
        addRippledPool(fixture, world, Vec3(0.0f), surface);
        fixture.lookFrom(Vec3(0.0f, 2.5f, 2.5f), Vec3(0.0f));
        fixture.render(*renderer, world);
        return fixture.image();
    };
    const std::vector<std::byte> expected = draw(fixture.plane);
    for (const Vec2 stretch : {Vec2(10.0f, 1.0f), Vec2(0.0f)})
    {
        CAPTURE(stretch.x);
        MeshData mesh = makePlane(1.0f);
        for (Vertex& vertex : mesh.vertices)
        {
            vertex.tangent = Vec4(0.0f);
            vertex.uv *= stretch;
        }
        CHECK(differingPixels(draw(fixture.resources->createMesh(mesh, "Untangled")), expected, 12) <=
              kSize * kSize / 100);
    }
}

TEST_CASE("a turning wind does not push the ripples of a distant lake about")
{
    Fixture fixture;
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    const Vec3 lake(500.0f, 0.0f, 300.0f);
    World world;
    addRippledPool(fixture, world, lake, fixture.plane);
    const Entity wind =
        world.create(Transform{}, Wind{.direction = Vec3(1.0f, 0.0f, 0.0f)}, WindState{100.0f, 100.0f});
    fixture.lookFrom(lake + Vec3(0.0f, 2.5f, 2.5f), lake);
    fixture.render(*renderer, world);
    const std::vector<std::byte> before = fixture.image();
    world.get<Wind>(wind).direction = Vec3(std::cos(0.01f), 0.0f, std::sin(0.01f));
    fixture.render(*renderer, world);
    CHECK(differingPixels(fixture.image(), before, 24) <= kSize * kSize / 50);
    // The ripples themselves run on with the clock.
    world.get<WindState>(wind).time += 0.2f;
    fixture.render(*renderer, world);
    CHECK(differingPixels(fixture.image(), before, 24) > kSize * kSize / 20);
}

TEST_CASE("ripples gather the sunlight on the bed into lines without making it brighter as a whole")
{
    Fixture fixture;
    World world;
    fixture.addBox(world, Vec3(-4.0f, -1.2f, -4.0f), Vec3(4.0f, -1.0f, 4.0f), fixture.matte(Vec3(0.5f)));
    const Entity sun = addSun(world, Vec3(-1.0f, -1.0f, 0.0f)); // its mirror image is out of the view
    const Entity water = fixture.addWater(world, fixture.water());
    const MaterialHandle even = fixture.water({{"waveSteepness", {0.05f}}});
    const MaterialHandle gathered =
        fixture.water({{"caustics", {1.0f}}, {"causticsSize", {0.5f}}, {"waveSteepness", {0.05f}}});
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(0.0f, 4.0f, 0.01f), Vec3(0.0f));
    struct Light
    {
        f32 mean = 0.0f;
        f32 darkest = 1000.0f;
        f32 brightest = 0.0f;
    };
    const auto measure = [&](MaterialHandle material) {
        world.get<RenderMesh>(water).material = material;
        fixture.render(*renderer, world);
        Light light;
        constexpr int kSide = 16;
        for (int i = 0; i < kSide * kSide; ++i)
        {
            const Vec3 point(static_cast<f32>(i % kSide) * 0.2f - 1.5f, 0.0f,
                             static_cast<f32>(i / kSide) * 0.2f - 1.5f);
            const f32 value = luminance(fixture.radiance(*renderer, point));
            light.mean += value / static_cast<f32>(kSide * kSide);
            light.darkest = std::min(light.darkest, value);
            light.brightest = std::max(light.brightest, value);
        }
        return light;
    };
    const Light flat = measure(even);
    const Light lines = measure(gathered);
    INFO("mean ", flat.mean, " / ", lines.mean, ", from ", lines.darkest, " to ", lines.brightest);
    CHECK(lines.mean == doctest::Approx(flat.mean).epsilon(0.15));
    CHECK(lines.darkest < 0.7f * flat.mean);
    CHECK(lines.brightest > 1.8f * flat.mean);

    // Flat water gathers nothing.
    const MaterialHandle still = fixture.water({{"caustics", {1.0f}}});
    CHECK(measure(still).brightest < 1.1f * flat.mean);

    // A lamp is too near and the sky too wide to be gathered.
    world.destroy(sun);
    Transform lamp;
    lamp.position = Vec3(0.0f, 3.0f, 0.0f);
    PointLight light;
    light.intensity = 30.0f;
    light.range = 10.0f;
    world.create(lamp, light);
    const Light lampFlat = measure(even);
    const Light lampLines = measure(gathered);
    CHECK(lampLines.mean == doctest::Approx(lampFlat.mean).epsilon(0.001));
    CHECK(lampLines.brightest == doctest::Approx(lampFlat.brightest).epsilon(0.001));
}

TEST_CASE("no caustics run through a shadow on the bed")
{
    Fixture fixture;
    World world;
    const MaterialHandle grey = fixture.matte(Vec3(0.5f));
    fixture.addBox(world, Vec3(-4.0f, -1.2f, -4.0f), Vec3(4.0f, -1.0f, 4.0f), grey);
    // A wall that ends under the surface: the water over its shadow is in the sun.
    fixture.addBox(world, Vec3(0.5f, -1.0f, -4.0f), Vec3(0.6f, -0.05f, 4.0f), grey);
    Transform sun;
    sun.rotation = glm::quatLookAt(glm::normalize(Vec3(-1.0f, -1.0f, 0.0f)), Vec3(0, 0, 1));
    world.create(sun, DirectionalLight{});
    const Entity water = fixture.addWater(world, fixture.water());
    SceneRendererDesc desc = description(false);
    desc.ambient = Vec3(0.3f);
    desc.shadows.enabled = true;
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, desc);
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(0.0f, 4.0f, 0.01f), Vec3(0.0f));
    const auto across = [&](f32 caustics, f32 x) {
        world.get<RenderMesh>(water).material =
            fixture.water({{"caustics", {caustics}}, {"causticsSize", {0.5f}}, {"waveSteepness", {0.05f}}});
        fixture.render(*renderer, world);
        std::array<f32, 16> light{};
        for (usize i = 0; i < light.size(); ++i)
        {
            const f32 z = static_cast<f32>(i) * 0.2f - 1.5f;
            light.at(i) = luminance(fixture.radiance(*renderer, Vec3(x, -1.0f, z)));
        }
        return light;
    };
    const auto largestChange = [&](f32 x) {
        const std::array<f32, 16> even = across(0.0f, x);
        const std::array<f32, 16> gathered = across(1.0f, x);
        f32 change = 0.0f;
        for (usize i = 0; i < even.size(); ++i)
        {
            change = std::max(change, std::abs(gathered.at(i) - even.at(i)) / even.at(i));
        }
        return change;
    };
    CHECK(largestChange(0.0f) < 0.03f);
    CHECK(largestChange(-1.2f) > 0.3f);
}

TEST_CASE("foam gathers where the water is shallow and where the foam map says")
{
    Fixture fixture;
    World world;
    const MaterialHandle bed = fixture.matte(Vec3(0.02f));
    fixture.addBox(world, Vec3(-4.0f, -0.25f, -4.0f), Vec3(0.0f, -0.05f, 4.0f), bed);
    fixture.addBox(world, Vec3(0.0f, -1.2f, -4.0f), Vec3(4.0f, -1.0f, 4.0f), bed);
    addSun(world, Vec3(-1.0f, -1.0f, 0.0f)); // its mirror image is out of the view
    const Entity water = fixture.addWater(world, fixture.water());
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.lookFrom(Vec3(0.0f, 5.0f, 0.01f), Vec3(0.0f));
    // The share of bright pixels on the shallow and on the deep side.
    const auto foam = [&](MaterialHandle material) {
        world.get<RenderMesh>(water).material = material;
        fixture.render(*renderer, world);
        const std::vector<std::byte> image = fixture.image();
        std::array<f32, 2> share{};
        for (usize i = 0; i < image.size() / 4; ++i)
        {
            const usize side = i % kSize < kSize / 2 ? 0 : 1;
            share.at(side) += std::to_integer<int>(image[i * 4]) > 100 ? 2.0f / (kSize * kSize) : 0.0f;
        }
        return share;
    };
    const std::array<f32, 2> none = foam(fixture.water());
    CHECK(none[0] == 0.0f);
    CHECK(none[1] == 0.0f);
    const std::array<f32, 2> shore = foam(fixture.water({{"foam", {1.0f}}, {"foamDepth", {0.15f}}}));
    INFO("shallow ", shore[0], ", deep ", shore[1]);
    CHECK(shore[0] > 0.15f);
    CHECK(shore[0] < 0.95f); // lace, not a sheet
    CHECK(shore[1] == 0.0f);

    Image white;
    white.data.assign(4, std::byte{255});
    white.mips.push_back({1, 1, 0, 4});
    MaterialDesc desc;
    desc.shader = fixture.resources->waterShader();
    desc.shaderTextures.push_back({"foamMap", fixture.resources->createTexture(white, "Foam map")});
    const std::array<f32, 2> open = foam(fixture.resources->createMaterial(desc));
    CHECK(open[1] > 0.5f);
}
