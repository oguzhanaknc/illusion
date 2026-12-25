// Decals in the renderer (docs/adr/0066-decals.md): the receiver mask, the decal buffer and its blend into
// every forward variant, the emission pass, sorting, layers, fades, the visible limit, the counters and the
// decals of a DecalPool. The decal shaders of tests/data/shaders are compiled at build time
// (illusion_add_material_shaders in tests/CMakeLists.txt); every test checks that the validation layers
// report nothing.

#include "TestSupport.hpp"

#include <illusion/assets/Image.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/assets/ShaderAsset.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/DecalComponents.hpp>
#include <illusion/render/DecalPool.hpp>
#include <illusion/render/ReadbackRing.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <memory>
#include <optional>
#include <span>
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

namespace illusion::test_shaders
{
std::span<const std::byte> decalManyTexturesShader() noexcept;
std::span<const std::byte> decalPaintShader() noexcept;
std::span<const std::byte> decalBumpsShader() noexcept;
std::span<const std::byte> decalMetalShader() noexcept;
std::span<const std::byte> decalGlowShader() noexcept;
std::span<const std::byte> unlitShader() noexcept;
std::span<const std::byte> skinShader() noexcept;
std::span<const std::byte> coatShader() noexcept;
} // namespace illusion::test_shaders

using namespace illusion;

namespace
{

constexpr u32 kSize = 96;

ShaderHandle createShader(RenderResources& resources, std::span<const std::byte> bytes, const char* name)
{
    std::optional<ShaderAsset> shader = deserializeShader(bytes);
    REQUIRE(shader.has_value());
    const ShaderHandle handle = resources.createShader(*shader, name);
    REQUIRE(resources.isValid(handle));
    return handle;
}

SceneRendererDesc description(bool bindless, bool decals = true)
{
    SceneRendererDesc desc;
    desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
    desc.entityIds = true;
    desc.bindless = bindless;
    desc.decals = decals;
    desc.clearColor = Vec4(0, 0, 0, 1);
    desc.ambient = Vec3(0.15f);
    desc.shadows.resolution = 256;
    desc.post.temporalAntiAliasing.enabled = false;
    desc.post.bloom.enabled = false;
    desc.post.ambientOcclusion.enabled = false;
    return desc;
}

// A device, resources, the decal shaders and a target of @p width x @p height seen from (0, 5, 5) looking at
// the origin.
struct Fixture
{
    std::unique_ptr<RenderDevice> device =
        RenderDevice::create({.validation = ValidationMode::Enabled, .headless = true});
    std::unique_ptr<RenderResources> resources;
    std::unique_ptr<ReadbackRing> ring;
    nvrhi::TextureHandle target;
    RenderView view;
    UVec2 size;
    ShaderHandle paint;
    ShaderHandle bumps;
    ShaderHandle metal;
    ShaderHandle glow;

    explicit Fixture(UVec2 targetSize = UVec2(kSize))
        : size(targetSize)
    {
        REQUIRE(device != nullptr);
        resources = std::make_unique<RenderResources>(*device);
        ring = ReadbackRing::create(*device);
        REQUIRE(ring != nullptr);
        nvrhi::TextureDesc desc;
        desc.width = size.x;
        desc.height = size.y;
        desc.format = nvrhi::Format::RGBA8_UNORM;
        desc.isRenderTarget = true;
        desc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
        target = device->device()->createTexture(desc);
        lookFrom(Vec3(0.0f, 5.0f, 5.0f));
        paint = createShader(*resources, test_shaders::decalPaintShader(), "Decal paint");
        bumps = createShader(*resources, test_shaders::decalBumpsShader(), "Decal bumps");
        metal = createShader(*resources, test_shaders::decalMetalShader(), "Decal metal");
        glow = createShader(*resources, test_shaders::decalGlowShader(), "Decal glow");
    }

    ~Fixture()
    {
        device->waitIdle();
        CHECK(device->validationErrorCount() == 0);
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    void lookFrom(Vec3 position, Vec3 at = Vec3(0.0f))
    {
        Transform camera;
        camera.position = position;
        const Vec3 forward = glm::normalize(at - position);
        camera.rotation =
            glm::quatLookAt(forward, std::abs(forward.y) > 0.99f ? Vec3(0, 0, -1) : Vec3(0, 1, 0));
        view = RenderView::fromCamera(camera, Camera{}, static_cast<f32>(size.x) / static_cast<f32>(size.y));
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
        std::vector<std::byte> result(static_cast<usize>(size.x) * size.y * 4);
        const auto ticket = ring->request(target, UVec2(0), size);
        REQUIRE(ticket.has_value());
        REQUIRE(ring->read(*ticket, result, true) == ReadbackStatus::Ready);
        return result;
    }

    // The pixel @p point falls on.
    [[nodiscard]] UVec2 project(Vec3 point) const
    {
        const Vec4 clip = view.projection * view.view * Vec4(point, 1.0f);
        const Vec2 ndc = Vec2(clip) / clip.w;
        return UVec2(static_cast<u32>((ndc.x * 0.5f + 0.5f) * static_cast<f32>(size.x)),
                     static_cast<u32>((0.5f - ndc.y * 0.5f) * static_cast<f32>(size.y)));
    }

    MaterialHandle material(ShaderHandle shader, std::vector<ShaderParameterValue> parameters = {})
    {
        MaterialDesc desc;
        desc.shader = shader;
        desc.shaderParameters = std::move(parameters);
        return resources->createMaterial(desc);
    }
};

Vec3 pixel(const std::vector<std::byte>& image, u32 width, u32 x, u32 y)
{
    const usize at = (static_cast<usize>(y) * width + x) * 4;
    return Vec3(std::to_integer<int>(image[at]), std::to_integer<int>(image[at + 1]),
                std::to_integer<int>(image[at + 2]));
}

// Pixels whose RGB differs by more than 12 in a channel.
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

// Compares @p data (kSize x kSize) with tests/data/render/<name>.png: at most 1% of the pixels may differ (by
// more than 12 in a channel), for edge pixels across Vulkan drivers. ILLUSION_UPDATE_GOLDENS=1 rewrites it.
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

// A light from the right, low enough that normals show, with shadows.
void addLight(World& world)
{
    Transform sun;
    sun.rotation = glm::quatLookAt(glm::normalize(Vec3(-1.0f, -0.7f, -0.3f)), Vec3(0, 1, 0));
    DirectionalLight light{Vec3(1.0f), 3.0f};
    light.castShadows = true;
    world.create(sun, light);
}

Transform at(Vec3 position, Vec3 normal = Vec3(0.0f, 1.0f, 0.0f), f32 twist = 0.0f)
{
    Transform transform;
    transform.position = position;
    transform.rotation = decalRotation(normal, twist);
    return transform;
}

Entity addDecal(World& world, const Transform& transform, Vec3 size, MaterialHandle material,
                i32 sortOrder = 0)
{
    Decal decal;
    decal.size = size;
    decal.sortOrder = sortOrder;
    return world.create(transform, decal, RenderDecal{material, 0});
}

Entity addMesh(World& world, Vec3 position, MeshHandle mesh, MaterialHandle material = {},
               u32 decalLayers = kDefaultDecalLayers)
{
    Transform transform;
    transform.position = position;
    RenderMesh renderer{mesh, 0, material};
    renderer.decalLayers = decalLayers;
    return world.create(transform, renderer);
}

} // namespace

TEST_CASE(
    "one decal per channel lands on a lit plane and a cube corner alike in the bound and bindless paths")
{
    Fixture fixture;
    RenderResources& resources = *fixture.resources;
    const MeshHandle plane = resources.createMesh(makePlane(6.0f), "Ground");
    const MeshHandle cube = resources.createMesh(makeCube(1.0f), "Cube");
    const MaterialHandle paint = fixture.material(fixture.paint);
    const MaterialHandle bumps = fixture.material(fixture.bumps);
    const MaterialHandle metal = fixture.material(fixture.metal, {{"roughness", {0.05f, 0, 0, 0}}});
    const MaterialHandle glow = fixture.material(fixture.glow);

    std::vector<std::byte> bound;
    std::vector<std::byte> empty;
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        auto renderer = SceneRenderer::create(*fixture.device, resources, description(bindless));
        REQUIRE(renderer != nullptr);
        World world;
        addMesh(world, Vec3(0.0f), plane);
        addMesh(world, Vec3(1.0f, 0.5f, -0.5f), cube);
        addLight(world);
        fixture.render(*renderer, world);
        CHECK(renderer->stats().decals == 0);
        CHECK(renderer->stats().decalDrawCalls == 0);
        empty = fixture.image();

        addDecal(world, at(Vec3(-1.5f, 0.0f, 1.0f)), Vec3(1.6f, 1.6f, 0.6f), paint);
        // Turned so that its ridges cross the light.
        addDecal(world, at(Vec3(1.2f, 0.0f, 1.4f), Vec3(0.0f, 1.0f, 0.0f), 1.5707964f),
                 Vec3(1.6f, 1.6f, 0.6f), bumps);
        addDecal(world, at(Vec3(-1.2f, 0.0f, -1.4f)), Vec3(1.4f, 1.4f, 0.6f), metal);
        addDecal(world, at(Vec3(1.5f, 1.0f, 0.0f), Vec3(1.0f, 1.0f, 1.0f)), Vec3(1.4f), glow);
        fixture.render(*renderer, world);
        CHECK(renderer->stats().decals == 4);
        CHECK(renderer->stats().decalDrawCalls == 4); // three into the decal buffer, one emission
        CHECK(renderer->stats().decalsDropped == 0);
        fixture.render(*renderer, world);
        CHECK(renderer->stats().pipelinesBuilt == 0);
        const std::vector<std::byte> image = fixture.image();
        CHECK(differingPixels(image, empty) > kSize * kSize / 50);
        if (!bindless)
        {
            golden("decal-channels", image);
            bound = image;
        }
        else if (renderer->usesBindless())
        {
            CHECK(differingPixels(image, bound) <= kSize * kSize / 100);
        }
        else
        {
            MESSAGE("this device draws without bindless resources; only the bound path was checked");
        }
    }
}

TEST_CASE(
    "decals follow sort orders over material order, receiver layers, the material opt-out and the fades")
{
    Fixture fixture;
    RenderResources& resources = *fixture.resources;
    const MeshHandle plane = resources.createMesh(makePlane(6.0f), "Ground");
    const MeshHandle cube = resources.createMesh(makeCube(1.0f), "Cube");
    // Red is made first, so in material order it would lie under blue.
    const MaterialHandle red = fixture.material(fixture.paint);
    const MaterialHandle blue = fixture.material(fixture.paint, {{"paint", {0.1f, 0.2f, 0.9f, 0}}});
    const MaterialHandle green = fixture.material(fixture.paint, {{"paint", {0.1f, 0.8f, 0.2f, 0}}});
    MaterialDesc glassDesc;
    glassDesc.parameters.baseColorFactor = Vec4(0.9f, 0.9f, 0.6f, 1.0f);
    glassDesc.receiveDecals = false;
    const MaterialHandle glass = resources.createMaterial(glassDesc);

    auto renderer = SceneRenderer::create(*fixture.device, resources, description(false));
    REQUIRE(renderer != nullptr);
    World world;
    addMesh(world, Vec3(0.0f), plane);
    addMesh(world, Vec3(-1.2f, 0.5f, 0.0f), cube, {}, 2u); // decal layer 1 only
    addMesh(world, Vec3(1.2f, 0.5f, 0.0f), cube, glass);
    addLight(world);
    // Over the layer-1 cube and the opted-out cube: both stay clean, the ground around them does not.
    Decal layered;
    layered.size = Vec3(2.2f, 2.2f, 3.0f);
    layered.receiverLayers = 1u;
    world.create(at(Vec3(-1.2f, 0.0f, 0.0f)), layered, RenderDecal{red, 0});
    addDecal(world, at(Vec3(1.2f, 0.0f, 0.0f)), Vec3(2.2f, 2.2f, 3.0f), blue);
    // Red over blue where they overlap: its sort order wins over the material order.
    addDecal(world, at(Vec3(-0.25f, 0.0f, 1.9f)), Vec3(1.2f, 1.2f, 0.6f), red, 1);
    addDecal(world, at(Vec3(0.25f, 0.0f, 1.9f)), Vec3(1.2f, 1.2f, 0.6f), blue, 0);
    // Tilted by 45 degrees between a fade from 0.3 to 1 radian, and half-faded towards a box face.
    Decal tilted;
    tilted.size = Vec3(1.2f, 1.2f, 1.2f);
    tilted.angleFadeStart = 0.3f;
    tilted.angleFadeEnd = 1.0f;
    world.create(at(Vec3(-1.6f, 0.0f, -1.8f), Vec3(0.0f, 1.0f, 1.0f)), tilted, RenderDecal{green, 0});
    Decal shallow;
    shallow.size = Vec3(1.2f, 1.2f, 1.0f);
    shallow.depthFade = 1.0f;
    world.create(at(Vec3(1.6f, -0.2f, -1.8f)), shallow, RenderDecal{green, 0});

    fixture.render(*renderer, world);
    CHECK(renderer->stats().decals == 6);
    // Runs: blue and red at order 0 (material order), green at 0, red at 1.
    CHECK(renderer->stats().decalDrawCalls == 4);
    const std::vector<std::byte> image = fixture.image();
    golden("decal-layers", image);

    const UVec2 middle = fixture.project(Vec3(0.0f, 0.0f, 1.9f));
    const Vec3 overlap = pixel(image, kSize, middle.x, middle.y);
    CHECK(overlap.r > overlap.b + 40.0f);

    // A camera inside a box still sees the decal.
    fixture.lookFrom(Vec3(0.0f, 1.5f, 3.0f), Vec3(0.0f, 0.0f, 1.0f));
    fixture.render(*renderer, world);
    const std::vector<std::byte> outside = fixture.image();
    addDecal(world, at(Vec3(0.0f, 0.5f, 2.0f)), Vec3(8.0f, 8.0f, 4.0f), green, 2);
    fixture.render(*renderer, world);
    const std::vector<std::byte> inside = fixture.image();
    const Vec3 centreBefore = pixel(outside, kSize, kSize / 2, kSize / 2);
    const Vec3 centreAfter = pixel(inside, kSize, kSize / 2, kSize / 2);
    CHECK(centreBefore.g < centreBefore.r + 10.0f);
    CHECK(centreAfter.g > centreAfter.r + 40.0f);
}

TEST_CASE("a decal moving with its cube under TAA leaves no ghost beyond its golden image")
{
    Fixture fixture;
    RenderResources& resources = *fixture.resources;
    const MeshHandle plane = resources.createMesh(makePlane(6.0f), "Ground");
    const MeshHandle cube = resources.createMesh(makeCube(1.0f), "Cube");
    const MaterialHandle paint = fixture.material(fixture.paint);
    SceneRendererDesc desc = description(false);
    desc.post.temporalAntiAliasing.enabled = true;
    auto renderer = SceneRenderer::create(*fixture.device, resources, desc);
    REQUIRE(renderer != nullptr);
    World world;
    addMesh(world, Vec3(0.0f), plane);
    const Entity box = addMesh(world, Vec3(-1.5f, 0.5f, 0.0f), cube);
    addLight(world);
    const Entity decal = addDecal(world, at(Vec3(-1.5f, 1.0f, 0.0f)), Vec3(0.8f, 0.8f, 0.4f), paint);
    fixture.view.deltaSeconds = 1.0f / 60.0f;
    for (u32 frame = 0; frame < 16; ++frame)
    {
        // The decal moves with the cube, as a child of it would.
        const f32 x = -1.5f + 0.15f * static_cast<f32>(frame);
        world.get<Transform>(box).position.x = x;
        world.get<Transform>(decal).position.x = x;
        fixture.render(*renderer, world);
    }
    CHECK(renderer->stats().decals == 1);
    golden("decal-moving", fixture.image());
}

TEST_CASE("a frame without decals renders byte-identically with and without the decal resources")
{
    Fixture fixture;
    RenderResources& resources = *fixture.resources;
    const MeshHandle plane = resources.createMesh(makePlane(6.0f), "Ground");
    const MeshHandle sphere = resources.createMesh(makeSphere(0.7f), "Sphere");
    MaterialDesc masked;
    masked.parameters.alphaMode = AlphaMode::Mask;
    masked.parameters.baseColorFactor = Vec4(0.2f, 0.6f, 0.9f, 1.0f);
    const MaterialHandle maskedMaterial = resources.createMaterial(masked);
    MaterialDesc blended;
    blended.parameters.alphaMode = AlphaMode::Blend;
    blended.parameters.baseColorFactor = Vec4(0.9f, 0.6f, 0.2f, 0.5f);
    const MaterialHandle blendedMaterial = resources.createMaterial(blended);
    const MaterialHandle paint = fixture.material(fixture.paint);
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        std::vector<std::byte> images[2];
        for (const bool decals : {false, true})
        {
            auto renderer = SceneRenderer::create(*fixture.device, resources, description(bindless, decals));
            REQUIRE(renderer != nullptr);
            World world;
            addMesh(world, Vec3(0.0f), plane);
            addMesh(world, Vec3(-1.0f, 0.7f, 0.0f), sphere, maskedMaterial);
            addMesh(world, Vec3(1.0f, 0.7f, 0.0f), sphere, blendedMaterial);
            addLight(world);
            // A hidden decal and one without a material draw nothing.
            const Entity hidden = addDecal(world, at(Vec3(0.0f)), Vec3(2.0f), paint);
            world.get<Decal>(hidden).visible = false;
            addDecal(world, at(Vec3(0.5f, 0.0f, 0.5f)), Vec3(2.0f), MaterialHandle{});
            fixture.render(*renderer, world);
            fixture.render(*renderer, world);
            CHECK(renderer->stats().decals == 0);
            CHECK(renderer->stats().decalDrawCalls == 0);
            images[decals ? 1 : 0] = fixture.image();
        }
        CHECK(images[0] == images[1]);
    }
}

TEST_CASE("decals blend into surfaces of every shading model in the bound and bindless paths")
{
    Fixture fixture;
    RenderResources& resources = *fixture.resources;
    const MeshHandle cube = resources.createMesh(makeCube(0.8f), "Cube");
    const ShaderHandle unlit = createShader(resources, test_shaders::unlitShader(), "Unlit");
    const ShaderHandle skin = createShader(resources, test_shaders::skinShader(), "Skin");
    const ShaderHandle coat = createShader(resources, test_shaders::coatShader(), "Coat");
    MaterialDesc foliage;
    foliage.parameters.diffuseTransmission = 0.5f;
    std::vector<MaterialHandle> materials{resources.defaultMaterial(), resources.createMaterial(foliage),
                                          fixture.material(unlit), fixture.material(skin),
                                          fixture.material(coat)};
    const MaterialHandle paint = fixture.material(fixture.paint, {{"paint", {0.1f, 0.2f, 0.9f, 0}}});
    fixture.lookFrom(Vec3(0.0f, 6.0f, 0.001f));
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        auto renderer = SceneRenderer::create(*fixture.device, resources, description(bindless));
        REQUIRE(renderer != nullptr);
        World world;
        for (usize i = 0; i < materials.size(); ++i)
        {
            addMesh(world, Vec3(static_cast<f32>(i) - 2.0f, 0.0f, 0.0f), cube, materials[i]);
        }
        addLight(world);
        // Looking down +y, the box's local y runs along world x (decalRotation()).
        const Entity decal = addDecal(world, at(Vec3(0.0f, 0.4f, 0.0f)), Vec3(0.6f, 6.0f, 0.4f), paint);
        world.get<Decal>(decal).visible = false;
        fixture.render(*renderer, world);
        const std::vector<std::byte> clean = fixture.image();
        world.get<Decal>(decal).visible = true;
        fixture.render(*renderer, world);
        const std::vector<std::byte> painted = fixture.image();
        for (usize i = 0; i < materials.size(); ++i)
        {
            CAPTURE(i);
            const UVec2 top = fixture.project(Vec3(static_cast<f32>(i) - 2.0f, 0.4f, 0.0f));
            const Vec3 before = pixel(clean, kSize, top.x, top.y);
            const Vec3 after = pixel(painted, kSize, top.x, top.y);
            const Vec3 change = glm::abs(after - before);
            CHECK(std::max({change.r, change.g, change.b}) > 30.0f);
        }
    }
}

TEST_CASE("a decal material on a mesh draws the error material, a surface material on a decal draws nothing")
{
    Fixture fixture;
    RenderResources& resources = *fixture.resources;
    const MeshHandle plane = resources.createMesh(makePlane(6.0f), "Ground");
    const MaterialHandle paint = fixture.material(fixture.paint);
    auto renderer = SceneRenderer::create(*fixture.device, resources, description(false));
    REQUIRE(renderer != nullptr);
    World world;
    addMesh(world, Vec3(0.0f), plane, paint);
    addDecal(world, at(Vec3(0.0f)), Vec3(2.0f), resources.defaultMaterial());
    fixture.render(*renderer, world);
    CHECK(renderer->stats().decals == 0);
    const std::vector<std::byte> image = fixture.image();
    usize magenta = 0;
    for (u32 y = 0; y < kSize; ++y)
    {
        for (u32 x = 0; x < kSize; ++x)
        {
            const Vec3 colour = pixel(image, kSize, x, y);
            magenta += colour.r > 200.0f && colour.g < 60.0f && colour.b > 200.0f ? 1u : 0u;
        }
    }
    CHECK(magenta > kSize * kSize / 10);
}

TEST_CASE(
    "a decal shader with more than eight textures paints them, and a mesh with it draws the error material")
{
    Fixture fixture;
    RenderResources& resources = *fixture.resources;
    const ShaderHandle shader =
        createShader(resources, test_shaders::decalManyTexturesShader(), "Many-texture decal");
    REQUIRE(resources.shaderLayout(shader)->textures.size() > 8);
    const MeshHandle plane = resources.createMesh(makePlane(6.0f), "Ground");
    MaterialDesc dark;
    dark.parameters.baseColorFactor = Vec4(0.02f, 0.02f, 0.02f, 1.0f);
    const MaterialHandle ground = resources.createMaterial(dark);
    const UVec2 centre = fixture.project(Vec3(0.0f));
    // The cube map and cascade casters of a masked material bind its own set.
    MaterialDesc masked;
    masked.shader = shader;
    masked.parameters.alphaMode = AlphaMode::Mask;
    const MaterialHandle onMesh = resources.createMaterial(masked);
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        auto renderer = SceneRenderer::create(*fixture.device, resources, description(bindless));
        REQUIRE(renderer != nullptr);
        World world;
        addMesh(world, Vec3(0.0f), plane, ground);
        addLight(world);
        fixture.render(*renderer, world);
        const Vec3 bare = pixel(fixture.image(), kSize, centre.x, centre.y);
        addDecal(world, at(Vec3(0.0f)), Vec3(2.0f), fixture.material(shader));
        fixture.render(*renderer, world);
        const Vec3 painted = pixel(fixture.image(), kSize, centre.x, centre.y);
        CHECK(renderer->stats().decals == 1);
        CHECK(painted.g > bare.g + 60.0f);

        World surface;
        addMesh(surface, Vec3(0.0f), plane, onMesh);
        addLight(surface);
        fixture.render(*renderer, surface);
        const std::vector<std::byte> image = fixture.image();
        usize magenta = 0;
        for (u32 y = 0; y < kSize; ++y)
        {
            for (u32 x = 0; x < kSize; ++x)
            {
                const Vec3 colour = pixel(image, kSize, x, y);
                magenta += colour.r > 200.0f && colour.g < 60.0f && colour.b > 200.0f ? 1u : 0u;
            }
        }
        CHECK(magenta > kSize * kSize / 10);
    }
}

TEST_CASE("1,000 decals of four materials in two sort orders draw at 1920x1080 with one draw call per run")
{
    Fixture fixture(UVec2(1920, 1080));
    RenderResources& resources = *fixture.resources;
    const MeshHandle plane = resources.createMesh(makePlane(40.0f), "Ground");
    const MeshHandle cube = resources.createMesh(makeCube(2.0f), "Wall");
    const std::vector<MaterialHandle> materials{
        fixture.material(fixture.paint), fixture.material(fixture.bumps), fixture.material(fixture.metal),
        fixture.material(fixture.glow)};
    fixture.lookFrom(Vec3(0.0f, 9.0f, 12.0f), Vec3(0.0f, 0.0f, -2.0f));
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        auto renderer = SceneRenderer::create(*fixture.device, resources, description(bindless));
        REQUIRE(renderer != nullptr);
        World world;
        addMesh(world, Vec3(0.0f), plane);
        for (u32 i = 0; i < 6; ++i)
        {
            addMesh(world, Vec3(static_cast<f32>(i) * 3.0f - 7.5f, 1.0f, -9.0f), cube);
        }
        addLight(world);
        for (u32 i = 0; i < 1000; ++i)
        {
            const Vec3 position(static_cast<f32>(i % 40) * 0.45f - 9.0f, 0.0f,
                                static_cast<f32>(i / 40) * 0.45f - 8.0f);
            addDecal(world, at(position), Vec3(0.5f), materials[i % materials.size()],
                     static_cast<i32>((i / 4) % 2));
        }
        fixture.render(*renderer, world);
        CHECK(renderer->stats().decals == 1000);
        CHECK(renderer->stats().decalsDropped == 0);
        CHECK(renderer->stats().decalDrawCalls == 8); // four materials in two sort orders, one pass each
    }
}

TEST_CASE("beyond the visible limit the nearest decals are drawn and the farthest counted as dropped")
{
    Fixture fixture;
    RenderResources& resources = *fixture.resources;
    const MeshHandle plane = resources.createMesh(makePlane(30.0f), "Ground");
    const MaterialHandle near = fixture.material(fixture.paint);
    const MaterialHandle far = fixture.material(fixture.glow);
    auto renderer = SceneRenderer::create(*fixture.device, resources, description(false));
    REQUIRE(renderer != nullptr);
    World world;
    addMesh(world, Vec3(0.0f), plane);
    for (u32 i = 0; i < SceneRenderer::kMaxVisibleDecals; ++i)
    {
        const Vec3 position(static_cast<f32>(i % 64) * 0.05f - 1.6f, 0.0f,
                            static_cast<f32>(i / 64) * 0.05f - 1.6f);
        addDecal(world, at(position), Vec3(0.2f), near);
    }
    for (u32 i = 0; i < 4; ++i)
    {
        addDecal(world, at(Vec3(static_cast<f32>(i) - 1.5f, 0.0f, -8.0f)), Vec3(0.5f), far);
    }
    fixture.render(*renderer, world);
    CHECK(renderer->stats().decals == SceneRenderer::kMaxVisibleDecals);
    CHECK(renderer->stats().decalsDropped == 4);
    CHECK(renderer->stats().decalDrawCalls == 1); // the near material only: the far decals were dropped
}

TEST_CASE("pooled decals fade in and out at fixed steps, follow their Entity and draw over scene decals")
{
    Fixture fixture;
    RenderResources& resources = *fixture.resources;
    const MeshHandle plane = resources.createMesh(makePlane(6.0f), "Ground");
    const MeshHandle cube = resources.createMesh(makeCube(1.0f), "Cube");
    // Red is made first: in material order alone it would lie under the blue scene decal.
    const MaterialHandle red = fixture.material(fixture.paint);
    const MaterialHandle blue = fixture.material(fixture.paint, {{"paint", {0.1f, 0.2f, 0.9f, 0}}});
    const MaterialHandle green = fixture.material(fixture.paint, {{"paint", {0.1f, 0.8f, 0.2f, 0}}});
    auto renderer = SceneRenderer::create(*fixture.device, resources, description(false));
    REQUIRE(renderer != nullptr);
    World world;
    addMesh(world, Vec3(0.0f), plane);
    const Entity box = addMesh(world, Vec3(1.5f, 0.5f, -1.0f), cube);
    addLight(world);
    addDecal(world, at(Vec3(0.0f, 0.0f, 1.5f)), Vec3(1.6f, 1.6f, 0.6f), blue);

    DecalPool pool(world, {.capacity = 8, .materialCapacity = 4});
    const DecalMaterial poolRed = pool.material(AssetRef("game:/decals/red.material")).value();
    const DecalMaterial poolGreen = pool.material(AssetRef("game:/decals/green.material")).value();
    const DecalMaterial unresolved = pool.material(AssetRef("game:/decals/loading.material")).value();
    pool.setResolvedMaterial(poolRed, red);
    pool.setResolvedMaterial(poolGreen, green);
    fixture.view.decals = &pool;

    // Over the blue scene decal at the same sort order; in over 0.5 s, out over 0.5 s after 1 s.
    DecalSpawn overlap;
    overlap.material = poolRed;
    overlap.position = Vec3(0.3f, 0.0f, 1.5f);
    overlap.rotation = decalRotation(Vec3(0.0f, 1.0f, 0.0f));
    overlap.size = Vec3(1.0f, 1.0f, 0.6f);
    overlap.lifetime = 1.0f;
    overlap.fadeInSeconds = 0.5f;
    overlap.fadeOutSeconds = 0.5f;
    REQUIRE(pool.spawn(overlap).hasValue());
    // On top of the cube, following it.
    DecalSpawn mark;
    mark.material = poolGreen;
    mark.position = Vec3(1.5f, 1.0f, -1.0f);
    mark.rotation = decalRotation(Vec3(0.0f, 1.0f, 0.0f));
    mark.size = Vec3(0.8f, 0.8f, 0.4f);
    mark.attachTo = box;
    const DecalHandle follower = pool.spawn(mark).value();
    // A material that never resolved draws nothing.
    DecalSpawn pending = mark;
    pending.material = unresolved;
    pending.attachTo = Entity{};
    pending.position = Vec3(-1.5f, 0.0f, -1.0f);
    REQUIRE(pool.spawn(pending).hasValue());

    const UVec2 middle = fixture.project(Vec3(0.3f, 0.0f, 1.5f));
    fixture.render(*renderer, world);
    CHECK(renderer->stats().decals == 2); // the scene decal and the mark; the fading-in one has weight 0
    const Vec3 before = pixel(fixture.image(), kSize, middle.x, middle.y);
    CHECK(before.b > before.r + 40.0f);

    pool.update(0.25f); // half in
    fixture.render(*renderer, world);
    CHECK(renderer->stats().decals == 3);
    CHECK(renderer->stats().decalDrawCalls == 3); // blue scene, then the pool's red and green
    const Vec3 half = pixel(fixture.image(), kSize, middle.x, middle.y);
    CHECK(half.r > before.r + 20.0f);

    pool.update(0.25f); // fully in, drawn over the blue scene decal
    world.get<Transform>(box).position.x = 0.5f;
    pool.update(0.0f);
    fixture.render(*renderer, world);
    const std::vector<std::byte> full = fixture.image();
    golden("decal-pool", full);
    const Vec3 top = pixel(full, kSize, middle.x, middle.y);
    CHECK(top.r > top.b + 40.0f);
    const UVec2 cubeTop = fixture.project(Vec3(0.5f, 1.0f, -1.0f));
    const Vec3 marked = pixel(full, kSize, cubeTop.x, cubeTop.y);
    CHECK(marked.g > marked.r + 30.0f);

    // Out after its lifetime; the mark stays until it is faded out.
    for (u32 step = 0; step < 4; ++step)
    {
        pool.update(0.25f);
    }
    CHECK(pool.aliveCount() == 2);
    REQUIRE(pool.fadeOut(follower, 0.0f).hasValue());
    pool.update(0.25f);
    CHECK(pool.aliveCount() == 1);
    fixture.render(*renderer, world);
    CHECK(renderer->stats().decals == 1);
    const Vec3 after = pixel(fixture.image(), kSize, middle.x, middle.y);
    CHECK(std::abs(after.b - before.b) < 6.0f);

    // Without the pool in the view only the scene decal draws.
    fixture.view.decals = nullptr;
    fixture.render(*renderer, world);
    CHECK(renderer->stats().decals == 1);
}
