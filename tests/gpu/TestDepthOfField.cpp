// Depth of field in the renderer (docs/adr/0067-cinematic-post-effects.md): bokeh shapes, the near field
// over a sharp surface and the far field behind it, sharp pixels and scenes without a DepthOfField left
// unchanged, a uniform image kept uniform, the quality levels, the ScreenPoint focus, repeatability, the
// circle of confusion view and the counters. The scenes are emissive surfaces on black, so the images show
// the blur alone. Every test checks that the validation layers report nothing.

#include "TestSupport.hpp"

#include <illusion/assets/Image.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/render/CinematicEffects.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/ReadbackRing.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <doctest/doctest.h>

#include <cmath>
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

constexpr u32 kSize = 192;
// Side of each bokeh image, larger so that the shapes show.
constexpr u32 kBokehSize = 320;
// An 85 mm lens on full frame: a narrow view with a shallow depth of field.
constexpr f32 kFov = 0.2805f;

SceneRendererDesc description()
{
    SceneRendererDesc desc;
    desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
    desc.clearColor = Vec4(0, 0, 0, 1);
    desc.ambient = Vec3(0.0f);
    desc.shadows.resolution = 256;
    desc.post.temporalAntiAliasing.enabled = false;
    desc.post.bloom.enabled = false;
    desc.post.ambientOcclusion.enabled = false;
    return desc;
}

// A device, resources, a renderer and a square target (kSize by default), the camera at the origin looking
// along -z.
struct Fixture
{
    std::unique_ptr<RenderDevice> device =
        RenderDevice::create({.validation = ValidationMode::Enabled, .headless = true});
    std::unique_ptr<RenderResources> resources;
    std::unique_ptr<ReadbackRing> ring;
    std::unique_ptr<SceneRenderer> renderer;
    nvrhi::TextureHandle target;
    MeshHandle cube;
    MeshHandle sphere;
    World world;
    Camera camera;
    u32 size = kSize;

    explicit Fixture(const SceneRendererDesc& desc = description(), u32 side = kSize)
        : size(side)
    {
        REQUIRE(device != nullptr);
        resources = std::make_unique<RenderResources>(*device);
        ring = ReadbackRing::create(*device);
        REQUIRE(ring != nullptr);
        renderer = SceneRenderer::create(*device, *resources, desc);
        REQUIRE(renderer != nullptr);
        nvrhi::TextureDesc targetDesc;
        targetDesc.width = size;
        targetDesc.height = size;
        targetDesc.format = nvrhi::Format::RGBA8_UNORM;
        targetDesc.isRenderTarget = true;
        targetDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
        target = device->device()->createTexture(targetDesc);
        cube = resources->createMesh(makeCube(1.0f), "Cube");
        sphere = resources->createMesh(makeSphere(1.0f), "Sphere");
        camera.fovY = kFov;
        camera.fStop = 1.4f;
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

    Entity add(MeshHandle mesh, Vec3 position, Vec3 scale, MaterialHandle material)
    {
        Transform transform;
        transform.position = position;
        transform.scale = scale;
        return world.create(transform, RenderMesh{mesh, 0, material});
    }

    // A checkerboard of cubes of @p cell metres whose front faces lie at z = @p z, over [x0, x1] x [y0, y1].
    void addWall(f32 z, f32 x0, f32 x1, f32 y0, f32 y1, f32 cell, Vec3 a, Vec3 b)
    {
        const MaterialHandle first = emissive(a);
        const MaterialHandle second = emissive(b);
        const auto columns = static_cast<i32>(std::lround((x1 - x0) / cell));
        const auto rows = static_cast<i32>(std::lround((y1 - y0) / cell));
        for (i32 row = 0; row < rows; ++row)
        {
            for (i32 column = 0; column < columns; ++column)
            {
                const Vec3 centre(x0 + (static_cast<f32>(column) + 0.5f) * cell,
                                  y0 + (static_cast<f32>(row) + 0.5f) * cell, z - cell * 0.5f);
                add(cube, centre, Vec3(cell), (row + column) % 2 == 0 ? first : second);
            }
        }
    }

    void render(bool cut = false, f32 deltaSeconds = 1.0f / 30.0f)
    {
        RenderView view = RenderView::fromCamera(Transform{}, camera, 1.0f);
        view.deltaSeconds = deltaSeconds;
        view.cameraCut = cut;
        auto commands = device->device()->createCommandList();
        commands->open();
        renderer->render(commands, target, world, view);
        commands->close();
        device->device()->executeCommandList(commands);
        // Frames finish one at a time, so the volatile constant buffers never run out of versions.
        device->device()->waitForIdle();
        device->device()->runGarbageCollection();
    }

    std::vector<std::byte> image()
    {
        std::vector<std::byte> result(static_cast<usize>(size) * size * 4);
        const auto ticket = ring->request(target, UVec2(0), UVec2(size));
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

Vec3 pixel(const std::vector<std::byte>& image, u32 width, u32 x, u32 y)
{
    const usize at = (static_cast<usize>(y) * width + x) * 4;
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

// Whether the columns [x0, x1) of two kSize-wide images are byte-identical.
bool sameColumns(const std::vector<std::byte>& a, const std::vector<std::byte>& b, u32 x0, u32 x1)
{
    for (u32 y = 0; y < kSize; ++y)
    {
        for (u32 x = x0; x < x1; ++x)
        {
            if (pixel(a, kSize, x, y) != pixel(b, kSize, x, y))
            {
                return false;
            }
        }
    }
    return true;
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

// Five bright spheres 10 m away, far behind the focus at 2 m.
void addHighlights(Fixture& fixture)
{
    fixture.camera.focusDistance = 2.0f;
    const MaterialHandle glow = fixture.emissive(Vec3(15.0f, 10.0f, 5.0f));
    for (const Vec2 at :
         {Vec2(0.0f), Vec2(-0.6f, -0.6f), Vec2(0.6f, -0.6f), Vec2(-0.6f, 0.6f), Vec2(0.6f, 0.6f)})
    {
        fixture.add(fixture.sphere, Vec3(at, -10.0f), Vec3(0.04f), glow);
    }
}

// An in-focus checkerboard at 3 m on the left, a red post at 1.2 m in front of its right edge and a far
// checkerboard at 15 m behind.
void addNearFar(Fixture& fixture)
{
    fixture.camera.focusDistance = 3.0f;
    fixture.addWall(-3.0f, -0.45f, 0.15f, -0.5f, 0.5f, 0.1f, Vec3(0.9f), Vec3(0.1f, 0.3f, 0.9f));
    fixture.addWall(-15.0f, -4.0f, 4.0f, -4.0f, 4.0f, 1.0f, Vec3(0.2f, 0.8f, 0.2f), Vec3(0.05f));
    fixture.add(fixture.cube, Vec3(0.06f, 0.0f, -1.2f), Vec3(0.03f, 1.0f, 0.03f),
                fixture.emissive(Vec3(1.0f, 0.1f, 0.05f)));
}

// Columns of the near-far scene that no blur reaches: the in-focus wall, more than two tiles from the post.
constexpr u32 kSharpColumns = 64;

} // namespace

TEST_CASE("bright points behind the focus blur into round, hexagonal and anamorphic bokeh")
{
    constexpr u32 side = kBokehSize;
    std::vector<std::byte> strip(static_cast<usize>(side) * 3 * side * 4);
    for (u32 variant = 0; variant < 3; ++variant)
    {
        Fixture fixture(description(), side);
        addHighlights(fixture);
        const std::vector<std::byte> sharp = fixture.frame();
        DepthOfField dof;
        dof.maxBlur = 0.05f;
        if (variant == 1)
        {
            dof.bladeCount = 6;
            dof.bladeRotation = 0.3f;
        }
        if (variant == 2)
        {
            dof.bokehAspect = 0.5f;
        }
        fixture.world.create(dof);
        const std::vector<std::byte> blurred = fixture.frame();
        CHECK(differingPixels(sharp, blurred) > 500);
        // The highlight at the centre spreads to a bokeh several pixels wide.
        CHECK(pixel(blurred, side, side / 2 + 8, side / 2).x > pixel(sharp, side, side / 2 + 8, side / 2).x);
        for (u32 y = 0; y < side; ++y)
        {
            const usize from = static_cast<usize>(y) * side * 4;
            const usize to = (static_cast<usize>(y) * side * 3 + static_cast<usize>(variant) * side) * 4;
            std::copy(blurred.begin() + static_cast<std::ptrdiff_t>(from),
                      blurred.begin() + static_cast<std::ptrdiff_t>(from + side * 4),
                      strip.begin() + static_cast<std::ptrdiff_t>(to));
        }
    }
    golden("dof-bokeh", strip, side * 3, side);
}

TEST_CASE(
    "a near post blurs over an in-focus wall, the far wall blurs behind it, and sharp pixels stay as they "
    "were")
{
    Fixture fixture;
    addNearFar(fixture);
    const std::vector<std::byte> sharp = fixture.frame();
    CHECK(fixture.renderer->stats().cinematicPasses == 0);
    DepthOfField dof;
    dof.maxBlur = 0.04f;
    fixture.world.create(dof);
    const std::vector<std::byte> blurred = fixture.frame();
    golden("dof-near-far", blurred, kSize, kSize);
    // Prefilter, tiles, dilation, two gathers, two medians, plus the circle of confusion and the composite.
    CHECK(fixture.renderer->stats().cinematicPasses == 9);
    CHECK(sameColumns(sharp, blurred, 0, kSharpColumns));
    CHECK(differingPixels(sharp, blurred) > 1000);
    // The red post spreads to the right of its silhouette, over the far wall.
    CHECK(pixel(blurred, kSize, 141, kSize / 2).x > pixel(sharp, kSize, 141, kSize / 2).x);
    CHECK(pixel(blurred, kSize, 150, kSize / 2) != pixel(sharp, kSize, 150, kSize / 2));
}

TEST_CASE("without an active DepthOfField, or with depth of field switched off, the image does not change")
{
    Fixture fixture;
    addNearFar(fixture);
    const std::vector<std::byte> sharp = fixture.frame();
    DepthOfField dof;
    const Entity entity = fixture.world.create(dof);
    fixture.world.emplace<Inactive>(entity);
    CHECK(fixture.frame() == sharp);
    CHECK(fixture.renderer->stats().cinematicPasses == 0);
    fixture.world.remove<Inactive>(entity);
    CHECK(fixture.frame() != sharp);
    PostProcessSettings off = fixture.renderer->postProcessSettings();
    off.depthOfField = false;
    fixture.renderer->setPostProcessSettings(off);
    CHECK(fixture.frame() == sharp);
    CHECK(fixture.renderer->stats().cinematicPasses == 0);
}

TEST_CASE("an orthographic camera never blurs")
{
    Fixture fixture;
    addNearFar(fixture);
    fixture.camera.projection = CameraProjection::Orthographic;
    fixture.camera.orthoHeight = 1.0f;
    fixture.camera.farPlane = 50.0f;
    const std::vector<std::byte> sharp = fixture.frame();
    fixture.world.create(DepthOfField{});
    CHECK(fixture.frame() == sharp);
    CHECK(fixture.renderer->stats().cinematicPasses == 0);
}

TEST_CASE("a uniform image stays uniform through the depth of field (white furnace)")
{
    SceneRendererDesc desc = description();
    desc.clearColor = Vec4(0.5f, 0.5f, 0.5f, 1.0f);
    Fixture fixture(desc);
    fixture.camera.focusDistance = 4.0f;
    // A floor from under the camera to the horizon, glowing like the background.
    fixture.add(fixture.cube, Vec3(0.0f, -1.05f, -50.0f), Vec3(100.0f, 0.1f, 100.0f),
                fixture.emissive(Vec3(0.5f)));
    const std::vector<std::byte> plain = fixture.frame();
    REQUIRE(pixel(plain, kSize, 0, 0) == pixel(plain, kSize, kSize - 1, kSize - 1));
    DepthOfField dof;
    dof.maxBlur = 0.05f;
    dof.bladeCount = 5;
    fixture.world.create(dof);
    const std::vector<std::byte> blurred = fixture.frame();
    CHECK(fixture.renderer->stats().cinematicPasses > 0);
    CHECK(differingPixels(plain, blurred, 1) == 0);
}

TEST_CASE("every quality level blurs alike with its own number of passes")
{
    Fixture fixture;
    addNearFar(fixture);
    DepthOfField dof;
    dof.maxBlur = 0.04f;
    fixture.world.create(dof);
    const std::vector<std::byte> high = fixture.frame();
    const f32 highMean = meanBrightness(high);
    for (const RenderQuality quality : {RenderQuality::Low, RenderQuality::Medium, RenderQuality::Ultra})
    {
        CAPTURE(static_cast<int>(quality));
        PostProcessSettings settings = fixture.renderer->postProcessSettings();
        settings.quality = postQualityOf(quality);
        fixture.renderer->setPostProcessSettings(settings);
        const std::vector<std::byte> image = fixture.frame();
        CHECK(fixture.renderer->stats().cinematicPasses == (quality == RenderQuality::Low ? 7u : 9u));
        CHECK(meanBrightness(image) == doctest::Approx(highMean).epsilon(0.05));
        CHECK(differingPixels(image, high) < kSize * kSize / 10);
        CHECK(sameColumns(image, high, 0, kSharpColumns));
    }
}

TEST_CASE("the ScreenPoint focus snaps on the first frame, follows a new depth in fixed steps and snaps on a "
          "camera cut")
{
    // A checkerboard filling the image; the Manual reference focuses on it exactly. Only one device may
    // exist at a time, so the references come first.
    const auto build = [](Fixture& f, f32 z) {
        f.addWall(z, -2.0f, 2.0f, -2.0f, 2.0f, 0.25f, Vec3(0.9f), Vec3(0.1f, 0.3f, 0.9f));
    };
    // Moves the checkerboard of @p f by @p dz metres along z.
    const auto move = [](Fixture& f, f32 dz) {
        f.world.query<Transform, const RenderMesh>().each(
            [dz](Transform& transform, const RenderMesh&) { transform.position.z += dz; });
    };
    const auto manual = [&](f32 z) {
        Fixture reference;
        reference.camera.focusDistance = -z;
        build(reference, z);
        DepthOfField dof;
        dof.maxBlur = 0.04f;
        reference.world.create(dof);
        return reference.frame();
    };
    const std::vector<std::byte> sharpAt4 = manual(-4.0f);
    const std::vector<std::byte> sharpAt8 = manual(-8.0f);
    REQUIRE(sharpAt4 != sharpAt8);

    Fixture fixture;

    DepthOfField dof;
    dof.focusMode = FocusMode::ScreenPoint;
    dof.focusSpeed = 4.0f;
    dof.maxBlur = 0.04f;
    fixture.camera.focusDistance = 50.0f; // ignored by ScreenPoint
    build(fixture, -4.0f);
    fixture.world.create(dof);
    CHECK(fixture.frame() == sharpAt4);
    CHECK(fixture.renderer->stats().cinematicPasses == 10); // the focus pass too

    move(fixture, -4.0f);
    // 1 - exp(-4 / 30) of the way per frame, in dioptres: blurred at first, sharp within 60 frames.
    CHECK(fixture.frame() != sharpAt8);
    for (u32 i = 0; i < 60; ++i)
    {
        fixture.render();
    }
    CHECK(fixture.frame() == sharpAt8);

    move(fixture, 4.0f);
    CHECK(fixture.frame(true) == sharpAt4);
}

TEST_CASE("repeated depth of field frames are byte-identical")
{
    Fixture fixture;
    addNearFar(fixture);
    DepthOfField dof;
    dof.maxBlur = 0.04f;
    dof.bladeCount = 7;
    dof.focusMode = FocusMode::ScreenPoint;
    dof.focusPoint = Vec2(0.25f, 0.5f);
    fixture.world.create(dof);
    const std::vector<std::byte> first = fixture.frame();
    const std::vector<std::byte> second = fixture.frame();
    const std::vector<std::byte> third = fixture.frame();
    CHECK(first == second);
    CHECK(second == third);
}

TEST_CASE(
    "the circle of confusion view shows the near field blue, the far field orange and sharp pixels black")
{
    Fixture fixture;
    addNearFar(fixture);
    fixture.renderer->setDebugView(RenderDebugView::CircleOfConfusion);
    const std::vector<std::byte> none = fixture.frame();
    CHECK(pixel(none, kSize, 20, 20) == Vec3(0.0f));
    CHECK(pixel(none, kSize, 180, 20) == Vec3(0.0f));
    DepthOfField dof;
    dof.maxBlur = 0.04f;
    fixture.world.create(dof);
    const std::vector<std::byte> image = fixture.frame();
    CHECK(pixel(image, kSize, 20, 20) == Vec3(0.0f)); // the in-focus wall
    const Vec3 far = pixel(image, kSize, 180, 20);
    CHECK(far.x > 100.0f);
    CHECK(far.x > far.z);
    const Vec3 near = pixel(image, kSize, 130, kSize / 2);
    CHECK(near.z > 100.0f);
    CHECK(near.z > near.x);
}
