// Lens flares and lens dirt in the renderer (docs/adr/0067-cinematic-post-effects.md): a bright sun disc off
// centre flares into ghosts and a halo on the far side of the centre with red and blue shifted apart, and
// lights a dirt texture loaded through the RenderAssetResolver; default and zero lens fields, missing bloom,
// Low quality and light below the threshold draw no flares; a missing dirt texture draws no dirt; frames
// repeat byte for byte. Every test checks that the validation layers report nothing.

#include "TestSupport.hpp"
#include "assets/AssetTestProject.hpp"

#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/assets/Image.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/core/Log.hpp>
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
#include <sstream>
#include <string>
#include <string_view>
#include <vector>

using namespace illusion;

namespace
{

constexpr u32 kSize = 256;
constexpr std::string_view kDirtPath = "game:/lens_dirt.png";

SceneRendererDesc description(bool bloom = true)
{
    SceneRendererDesc desc;
    desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
    desc.clearColor = Vec4(0, 0, 0, 1);
    desc.ambient = Vec3(0.0f);
    desc.shadows.resolution = 256;
    desc.post.temporalAntiAliasing.enabled = false;
    desc.post.bloom.enabled = bloom;
    desc.post.ambientOcclusion.enabled = false;
    return desc;
}

// A smudged lens: soft round spots and streaks of different sizes on a faint haze, 128x128 sRGB.
std::vector<std::byte> dirtPng()
{
    constexpr u32 kDirtSize = 128;
    Image image;
    image.mips.push_back({kDirtSize, kDirtSize, 0, static_cast<usize>(kDirtSize) * kDirtSize * 4});
    image.data.resize(image.mips[0].size);
    const Vec3 spots[] = {{0.2f, 0.3f, 0.12f},  {0.7f, 0.25f, 0.08f}, {0.55f, 0.7f, 0.15f},
                          {0.25f, 0.8f, 0.06f}, {0.85f, 0.6f, 0.1f},  {0.4f, 0.5f, 0.05f}};
    for (u32 y = 0; y < kDirtSize; ++y)
    {
        for (u32 x = 0; x < kDirtSize; ++x)
        {
            const Vec2 uv((static_cast<f32>(x) + 0.5f) / kDirtSize, (static_cast<f32>(y) + 0.5f) / kDirtSize);
            f32 dirt = 0.15f;
            for (const Vec3& spot : spots)
            {
                const f32 distance = glm::length(uv - Vec2(spot.x, spot.y)) / spot.z;
                dirt += std::max(1.0f - distance * distance, 0.0f);
            }
            const auto value = static_cast<u8>(std::lround(std::min(dirt, 1.0f) * 255.0f));
            const usize at = (static_cast<usize>(y) * kDirtSize + x) * 4;
            image.data[at] = std::byte{value};
            image.data[at + 1] = std::byte{value};
            image.data[at + 2] = std::byte{value};
            image.data[at + 3] = std::byte{255};
        }
    }
    return encodePng(image);
}

// A device, the asset pipeline (with the dirt texture in the project), a renderer and a square target; the
// camera at the origin looking along -z; a small, very bright sun disc up and to the left.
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
    World world;
    Camera camera;

    explicit Fixture(const SceneRendererDesc& desc = description())
    {
        REQUIRE(device != nullptr);
        REQUIRE(project.files.writeFile(kDirtPath, dirtPng()) == FileError::None);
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

        MaterialDesc sun;
        sun.parameters.baseColorFactor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        sun.parameters.metallicFactor = 0.0f;
        sun.parameters.emissiveFactor = Vec3(30.0f, 26.0f, 20.0f);
        Transform transform;
        transform.position = Vec3(-1.4f, 0.9f, -6.0f);
        transform.scale = Vec3(0.2f);
        world.create(transform, RenderMesh{resources->createMesh(makeSphere(1.0f), "Sun"), 0,
                                           resources->createMaterial(sun)});
    }

    ~Fixture()
    {
        device->waitIdle();
        CHECK(device->validationErrorCount() == 0);
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    std::vector<std::byte> frame()
    {
        resolver->waitIdle(world, &jobs);
        const RenderView view = RenderView::fromCamera(Transform{}, camera, 1.0f);
        auto commands = device->device()->createCommandList();
        commands->open();
        renderer->render(commands, target, world, view, &jobs);
        commands->close();
        device->device()->executeCommandList(commands);
        device->device()->waitForIdle();
        device->device()->runGarbageCollection();
        std::vector<std::byte> result(static_cast<usize>(kSize) * kSize * 4);
        const auto ticket = ring->request(target, UVec2(0), UVec2(kSize));
        REQUIRE(ticket.has_value());
        REQUIRE(ring->read(*ticket, result, true) == ReadbackStatus::Ready);
        return result;
    }

    void setQuality(RenderQuality quality)
    {
        PostProcessSettings settings = renderer->postProcessSettings();
        settings.quality = postQualityOf(quality);
        renderer->setPostProcessSettings(settings);
    }
};

// Manual exposure, and every lens field non-default with flares at @p flares and dirt at @p dirt.
PostEffects lensEffects(f32 flares, f32 dirt)
{
    PostEffects effects;
    effects.autoExposure = false;
    effects.lensDirt = AssetRef(kDirtPath);
    effects.lensDirtIntensity = dirt;
    effects.flareIntensity = flares;
    effects.flareThreshold = 1.5f;
    effects.flareGhosts = 5;
    effects.flareGhostSpacing = 0.35f;
    effects.flareHalo = 0.45f;
    effects.flareChromaticShift = 0.02f;
    return effects;
}

PostEffects plainEffects()
{
    PostEffects effects;
    effects.autoExposure = false;
    return effects;
}

// Sum of RGB over the pixels [x0, x1) x [y0, y1).
f64 regionSum(const std::vector<std::byte>& image, u32 x0, u32 y0, u32 x1, u32 y1)
{
    f64 sum = 0.0;
    for (u32 y = y0; y < y1; ++y)
    {
        for (u32 x = x0; x < x1; ++x)
        {
            const usize at = (static_cast<usize>(y) * kSize + x) * 4;
            sum += std::to_integer<int>(image[at]) + std::to_integer<int>(image[at + 1]) +
                   std::to_integer<int>(image[at + 2]);
        }
    }
    return sum;
}

// Sum of one channel over the pixels [x0, x1) x [y0, y1).
f64 channelSum(const std::vector<std::byte>& image, u32 channel, u32 x0, u32 y0, u32 x1, u32 y1)
{
    f64 sum = 0.0;
    for (u32 y = y0; y < y1; ++y)
    {
        for (u32 x = x0; x < x1; ++x)
        {
            sum += std::to_integer<int>(image[(static_cast<usize>(y) * kSize + x) * 4 + channel]);
        }
    }
    return sum;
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

} // namespace

TEST_CASE("a bright sun off centre flares into ghosts and a halo across the centre and lights the lens dirt")
{
    Fixture fixture;
    const Entity entity = fixture.world.create(plainEffects());
    const std::vector<std::byte> plain = fixture.frame();
    CHECK(fixture.renderer->stats().cinematicPasses == 0);
    fixture.world.get<PostEffects>(entity) = lensEffects(1.0f, 0.0f);
    const std::vector<std::byte> flares = fixture.frame();
    CHECK(fixture.renderer->stats().cinematicPasses == 1);
    fixture.world.get<PostEffects>(entity) = lensEffects(1.0f, 1.5f);
    const std::vector<std::byte> dirty = fixture.frame();
    REQUIRE(fixture.world.has<RenderLensDirt>(entity));
    CHECK(fixture.resources->isValid(fixture.world.get<RenderLensDirt>(entity).texture));

    // The sun is in the top left quadrant: its ghosts land in the bottom right one, where nothing else is.
    const f64 farPlain = regionSum(plain, kSize / 2, kSize / 2, kSize, kSize);
    const f64 farFlares = regionSum(flares, kSize / 2, kSize / 2, kSize, kSize);
    CHECK(farFlares > farPlain + 2000.0);
    // Red and blue are shifted apart: the ghosts are not grey.
    CHECK(channelSum(flares, 0, kSize / 2, kSize / 2, kSize, kSize) !=
          channelSum(flares, 2, kSize / 2, kSize / 2, kSize, kSize));
    // The dirt only adds light, and more of it where the bloom and the flares are.
    CHECK(regionSum(dirty, 0, 0, kSize, kSize) > regionSum(flares, 0, 0, kSize, kSize) + 2000.0);
    CHECK(differingPixels(flares, dirty, 2) > 500);

    std::vector<std::byte> strip(static_cast<usize>(kSize) * 2 * kSize * 4);
    const auto put = [&](const std::vector<std::byte>& image, u32 slot) {
        for (u32 y = 0; y < kSize; ++y)
        {
            const usize from = static_cast<usize>(y) * kSize * 4;
            const usize to = (static_cast<usize>(y) * kSize * 2 + static_cast<usize>(slot) * kSize) * 4;
            std::copy(image.begin() + static_cast<std::ptrdiff_t>(from),
                      image.begin() + static_cast<std::ptrdiff_t>(from + kSize * 4),
                      strip.begin() + static_cast<std::ptrdiff_t>(to));
        }
    };
    put(flares, 0);
    put(dirty, 1);
    golden("lens-flare", strip, kSize * 2, kSize);
}

TEST_CASE("default and zero lens fields draw no flares and no dirt")
{
    Fixture fixture;
    const Entity entity = fixture.world.create(plainEffects());
    const std::vector<std::byte> plain = fixture.frame();
    fixture.world.get<PostEffects>(entity) = lensEffects(0.0f, 0.0f);
    CHECK(fixture.frame() == plain);
    CHECK(fixture.renderer->stats().cinematicPasses == 0);
    // Dirt without a texture is no dirt either.
    PostEffects noTexture = lensEffects(0.0f, 2.0f);
    noTexture.lensDirt = AssetRef();
    fixture.world.get<PostEffects>(entity) = noTexture;
    CHECK(fixture.frame() == plain);
    CHECK_FALSE(fixture.world.has<RenderLensDirt>(entity));
}

TEST_CASE("without bloom there are no flares and no dirt, and at Low quality no flares")
{
    SUBCASE("bloom off")
    {
        Fixture fixture(description(false));
        const Entity entity = fixture.world.create(plainEffects());
        const std::vector<std::byte> plain = fixture.frame();
        fixture.world.get<PostEffects>(entity) = lensEffects(2.0f, 2.0f);
        CHECK(fixture.frame() == plain);
        CHECK(fixture.renderer->stats().cinematicPasses == 0);
    }
    SUBCASE("Low quality")
    {
        Fixture fixture;
        fixture.setQuality(RenderQuality::Low);
        const Entity entity = fixture.world.create(plainEffects());
        const std::vector<std::byte> plain = fixture.frame();
        fixture.world.get<PostEffects>(entity) = lensEffects(2.0f, 0.0f);
        CHECK(fixture.frame() == plain);
        CHECK(fixture.renderer->stats().cinematicPasses == 0);
        // Lens dirt is drawn at every quality.
        fixture.world.get<PostEffects>(entity) = lensEffects(2.0f, 2.0f);
        CHECK(fixture.frame() != plain);
        CHECK(fixture.renderer->stats().cinematicPasses == 0);
    }
}

TEST_CASE("light below the flare threshold does not flare")
{
    Fixture fixture;
    const Entity entity = fixture.world.create(plainEffects());
    const std::vector<std::byte> plain = fixture.frame();
    PostEffects effects = lensEffects(4.0f, 0.0f);
    effects.flareThreshold = 1.0e6f;
    fixture.world.get<PostEffects>(entity) = effects;
    CHECK(fixture.frame() == plain);
    CHECK(fixture.renderer->stats().cinematicPasses == 1);
}

TEST_CASE("a lens dirt texture that does not load is logged and draws no dirt")
{
    Fixture fixture;
    auto sink = std::make_shared<MemorySink>();
    Logger::instance().addSink(sink);
    const Entity entity = fixture.world.create(plainEffects());
    const std::vector<std::byte> plain = fixture.frame();
    PostEffects effects = lensEffects(0.0f, 2.0f);
    effects.lensDirt = AssetRef("game:/missing_dirt.png");
    fixture.world.get<PostEffects>(entity) = effects;
    const u32 failures = fixture.resolver->statistics().failures;
    CHECK(fixture.frame() == plain);
    CHECK(fixture.frame() == plain);
    Logger::instance().removeSink(sink.get());
    CHECK(fixture.resolver->statistics().failures == failures + 1);
    REQUIRE(fixture.world.has<RenderLensDirt>(entity));
    CHECK_FALSE(fixture.resources->isValid(fixture.world.get<RenderLensDirt>(entity).texture));
    usize warnings = 0;
    for (const MemorySink::Entry& entry : sink->entries())
    {
        const bool about = entry.text.find("missing_dirt.png") != std::string::npos;
        warnings += entry.level == LogLevel::Warn && about ? 1u : 0u;
    }
    CHECK(warnings == 1);
    // Removing the texture removes the resolved Component.
    fixture.world.get<PostEffects>(entity).lensDirt = AssetRef();
    CHECK(fixture.frame() == plain);
    CHECK_FALSE(fixture.world.has<RenderLensDirt>(entity));
}

TEST_CASE("repeated lens flare frames are byte-identical")
{
    Fixture fixture;
    fixture.world.create(lensEffects(1.0f, 1.0f));
    const std::vector<std::byte> first = fixture.frame();
    CHECK(fixture.frame() == first);
    CHECK(fixture.frame() == first);
}
