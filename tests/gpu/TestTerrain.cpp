// Terrain in the renderer (docs/adr/0074-terrain.md): TerrainTiles resolved into height textures and tile
// materials, CDLOD nodes drawn without cracks into the camera and shadow passes in the bound and bindless
// paths, layers, painted surface layers blended by height and projected triplanar on slopes, and the GPU
// resources released with the tiles. Every test checks that the validation layers report nothing.

#include "TestSupport.hpp"
#include "assets/AssetTestProject.hpp"

#include <illusion/assets/AssetReflection.hpp>
#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/assets/Image.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/assets/TerrainData.hpp>
#include <illusion/core/AssetRef.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/ReadbackRing.hpp>
#include <illusion/render/RenderAssets.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneRenderer.hpp>
#include <illusion/terrain/TerrainComponents.hpp>
#include <illusion/terrain/TerrainStreaming.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <format>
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
constexpr u32 kResolution = 65;
constexpr f32 kTileSize = 32.0f;

SceneRendererDesc description(bool bindless)
{
    SceneRendererDesc desc;
    desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
    desc.entityIds = true;
    desc.bindless = bindless;
    desc.clearColor = Vec4(0, 0, 0, 1);
    desc.ambient = Vec3(0.15f);
    desc.shadows.resolution = 256;
    desc.post.temporalAntiAliasing.enabled = false;
    desc.post.bloom.enabled = false;
    desc.post.ambientOcclusion.enabled = false;
    return desc;
}

// What the fixture's terrain looks like.
enum class Ground : u8
{
    Hills,        // rolling hills, unpainted
    PaintedHills, // the hills with four painted layers
    Ramp,         // a 60-degree ramp across the terrain's middle, one layer
    HoledHills,   // the hills with a round hole in one tile and a square one in another
};

// True if the quad centred at (@p x, @p z) is a hole of Ground::HoledHills.
bool holeAt(f32 x, f32 z)
{
    const bool disc = std::hypot(x + 9.0f, z - 9.0f) < 6.0f;
    const bool square = x > 5.0f && x < 13.0f && z > -15.0f && z < -7.0f;
    return disc || square;
}

// Rolling hills, continuous across tiles so that neighbours share their edge samples.
f32 hills(f32 x, f32 z)
{
    return 3.0f + 3.0f * std::sin(x * 0.15f) * std::cos(z * 0.12f) + 0.05f * x;
}

// tan(60 degrees): the ramp rises this many metres per metre along +Z.
constexpr f32 kRampRise = 1.7320508f;

// Flat ground that rises at 60 degrees from z = -16 to z = 16.
f32 ramp(f32, f32 z)
{
    return std::clamp(z + 16.0f, 0.0f, 32.0f) * kRampRise;
}

// Weights (0 to 255) of the four painted layers at (@p x, @p z): grass everywhere, a band of earth along X,
// rock on the hilltops and sand in a disc, continuous across tiles.
std::array<f32, 4> paint(f32 x, f32 z)
{
    const f32 band = std::clamp(1.0f - std::abs(x - 4.0f) / 6.0f, 0.0f, 1.0f);
    const f32 rock = std::clamp((hills(x, z) - 4.5f) / 1.5f, 0.0f, 1.0f);
    const f32 sand = std::clamp(1.0f - std::hypot(x + 14.0f, z + 10.0f) / 9.0f, 0.0f, 1.0f);
    return {80.0f, 255.0f * band, 255.0f * rock, 255.0f * sand};
}

// The tile at @p corner, quantised over the height range shared by all tiles, so that the edge samples of
// neighbours are equal.
std::vector<std::byte> tileFile(Vec2 corner, Ground ground)
{
    std::vector<f32> heights(static_cast<usize>(kResolution) * kResolution);
    const f32 spacing = kTileSize / static_cast<f32>(kResolution - 1u);
    std::vector<u8> weights;
    if (ground == Ground::PaintedHills)
    {
        weights.assign(terrainLayerWeightBytes(kResolution), 0);
    }
    for (u32 z = 0; z < kResolution; ++z)
    {
        for (u32 x = 0; x < kResolution; ++x)
        {
            const f32 wx = corner.x + static_cast<f32>(x) * spacing;
            const f32 wz = corner.y + static_cast<f32>(z) * spacing;
            const usize texel = static_cast<usize>(z) * kResolution + x;
            heights[texel] = ground == Ground::Ramp ? ramp(wx, wz) : hills(wx, wz);
            if (!weights.empty())
            {
                const std::array<f32, 4> layers = paint(wx, wz);
                for (u32 layer = 0; layer < 4; ++layer)
                {
                    weights[texel * 4 + layer] = static_cast<u8>(std::lround(layers[layer]));
                }
            }
        }
    }
    TerrainTileData data = ground == Ground::Ramp ? makeTerrainTileData(kResolution, heights, -5.0f, 60.0f)
                                                  : makeTerrainTileData(kResolution, heights, -5.0f, 10.0f);
    data.layerWeights = std::move(weights);
    for (u32 z = 0; z + 1 < kResolution && ground == Ground::HoledHills; ++z)
    {
        for (u32 x = 0; x + 1 < kResolution; ++x)
        {
            if (holeAt(corner.x + (static_cast<f32>(x) + 0.5f) * spacing,
                       corner.y + (static_cast<f32>(z) + 0.5f) * spacing))
            {
                setTerrainHole(data, x, z, true);
            }
        }
    }
    Expected<std::vector<std::byte>, TerrainDataError> bytes = encodeTerrainData(data);
    REQUIRE(bytes);
    return std::move(*bytes);
}

// A PNG of @p size pixels: checks of @p checks per edge in @p a and @p b, with a soft speckle of @p noise.
std::vector<std::byte> checkerPng(u32 size, u32 checks, Vec3 a, Vec3 b, f32 noise)
{
    Image image = makeSolidImage(size, size, Vec4(1.0f), ImageFormat::RGBA8Srgb);
    for (u32 y = 0; y < size; ++y)
    {
        for (u32 x = 0; x < size; ++x)
        {
            const bool odd = ((x * checks / size) + (y * checks / size)) % 2u == 1u;
            const f32 speckle = 1.0f - noise * static_cast<f32>((x * 7u + y * 13u) % 5u) / 4.0f;
            const Vec3 color = (odd ? b : a) * speckle;
            std::byte* texel = image.data.data() + (static_cast<usize>(y) * size + x) * 4;
            for (u32 c = 0; c < 3; ++c)
            {
                texel[c] = static_cast<std::byte>(
                    std::lround(std::clamp(color[static_cast<int>(c)], 0.0f, 1.0f) * 255.0f));
            }
        }
    }
    return encodePng(image);
}

// A PNG normal map of @p size pixels with bumps of @p bumps per edge.
std::vector<std::byte> bumpsPng(u32 size, u32 bumps)
{
    Image image = makeSolidImage(size, size, Vec4(1.0f), ImageFormat::RGBA8);
    for (u32 y = 0; y < size; ++y)
    {
        for (u32 x = 0; x < size; ++x)
        {
            const f32 u = static_cast<f32>(x * bumps) / static_cast<f32>(size) * 6.2831853f;
            const f32 v = static_cast<f32>(y * bumps) / static_cast<f32>(size) * 6.2831853f;
            std::byte* texel = image.data.data() + (static_cast<usize>(y) * size + x) * 4;
            texel[0] = static_cast<std::byte>(std::lround(127.5f + 90.0f * std::sin(u)));
            texel[1] = static_cast<std::byte>(std::lround(127.5f + 90.0f * std::sin(v)));
        }
    }
    return encodePng(image);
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
// more than 12 in a channel). ILLUSION_UPDATE_GOLDENS=1 rewrites it.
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

// A device, resources, an asset project with a 2 x 2 tile terrain, a resolver and a target seen from above
// the terrain's south edge.
struct Fixture
{
    std::unique_ptr<RenderDevice> device =
        RenderDevice::create({.validation = ValidationMode::Enabled, .headless = true});
    test::AssetProject project;
    JobSystem jobs{JobSystemDesc{2, 256}};
    std::unique_ptr<AssetStreamer> streamer;
    std::unique_ptr<RenderResources> resources;
    std::unique_ptr<RenderAssetCache> cache;
    std::unique_ptr<RenderAssetResolver> resolver;
    std::unique_ptr<ReadbackRing> ring;
    nvrhi::TextureHandle target;
    RenderView view;
    World world;
    Entity sunLight;
    Entity terrain;
    std::vector<Entity> tiles;

    explicit Fixture(Ground ground = Ground::Hills)
    {
        reflectCoreComponents();
        reflectRenderComponents();
        reflectAssetStructs();
        REQUIRE(device != nullptr);
        streamer = std::make_unique<AssetStreamer>(project.files, jobs);
        resources = std::make_unique<RenderResources>(*device);
        RenderAssetCacheDesc cacheDesc;
        cacheDesc.environment = EnvironmentDesc{32, 16, 8, false};
        cache = std::make_unique<RenderAssetCache>(*resources, *streamer, cacheDesc);
        resolver = std::make_unique<RenderAssetResolver>(*cache);
        ring = ReadbackRing::create(*device);
        REQUIRE(ring != nullptr);
        nvrhi::TextureDesc desc;
        desc.width = kSize;
        desc.height = kSize;
        desc.format = nvrhi::Format::RGBA8_UNORM;
        desc.isRenderTarget = true;
        desc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
        target = device->device()->createTexture(desc);
        lookFrom(Vec3(0.0f, 28.0f, 46.0f));

        Transform sun;
        sun.rotation = glm::quatLookAt(glm::normalize(Vec3(-1.0f, -0.6f, -0.4f)), Vec3(0, 1, 0));
        DirectionalLight light{Vec3(1.0f), 3.0f};
        light.castShadows = true;
        sunLight = world.create(sun, light);

        terrain = world.create(
            Transform{}, Terrain{.tileSize = kTileSize, .resolution = kResolution, .lodDistance = 20.0f});
        if (ground == Ground::PaintedHills)
        {
            writeLayer(0, checkerPng(64, 8, Vec3(0.20f, 0.42f, 0.12f), Vec3(0.28f, 0.50f, 0.16f), 0.3f), {});
            writeLayer(1, checkerPng(32, 2, Vec3(0.45f, 0.30f, 0.18f), Vec3(0.30f, 0.20f, 0.12f), 0.2f),
                       bumpsPng(32, 4));
            writeLayer(2, checkerPng(128, 4, Vec3(0.55f, 0.55f, 0.55f), Vec3(0.35f, 0.35f, 0.38f), 0.4f), {});
            writeLayer(3, checkerPng(64, 16, Vec3(0.85f, 0.78f, 0.55f), Vec3(0.75f, 0.68f, 0.45f), 0.1f), {});
            Terrain& settings = world.get<Terrain>(terrain);
            for (u32 i = 0; i < 4; ++i)
            {
                settings.surfaceLayers.push_back(
                    TerrainLayer{.material = AssetRef(std::format("game:/terrain/layer{}.material", i)),
                                 .tiling = 3.0f + static_cast<f32>(i) * 2.0f,
                                 .triplanarSlope = 0.5f,
                                 .surface = {}});
            }
        }
        else if (ground == Ground::Ramp)
        {
            writeLayer(0, checkerPng(64, 4, Vec3(0.95f), Vec3(0.05f), 0.0f), {});
            world.get<Terrain>(terrain).surfaceLayers.push_back(
                TerrainLayer{.material = AssetRef("game:/terrain/layer0.material"),
                             .tiling = 8.0f,
                             .triplanarSlope = 0.5f,
                             .surface = {}});
        }
        for (u32 i = 0; i < 4; ++i)
        {
            const Vec2 corner(static_cast<f32>(i % 2u) * kTileSize - kTileSize,
                              static_cast<f32>(i / 2u) * kTileSize - kTileSize);
            const std::string path = std::format("game:/terrain/tile{}.terrain", i);
            REQUIRE(project.files.writeFile(path, tileFile(corner, ground)) == FileError::None);
            Transform transform;
            transform.position = Vec3(corner.x, 0.0f, corner.y);
            const Entity tile = world.create(transform, TerrainTile{AssetRef(path)});
            REQUIRE(setParent(world, tile, terrain).hasValue());
            tiles.push_back(tile);
        }
    }

    ~Fixture()
    {
        device->waitIdle();
        CHECK(device->validationErrorCount() == 0);
    }

    Fixture(const Fixture&) = delete;
    Fixture& operator=(const Fixture&) = delete;

    // Writes game:/terrain/layer<index>.material with the base colour @p color and, if given, the normal map
    // @p normal.
    void writeLayer(u32 index, const std::vector<std::byte>& color, const std::vector<std::byte>& normal)
    {
        const std::string base = std::format("game:/terrain/layer{}", index);
        REQUIRE(project.files.writeFile(base + ".png", color) == FileError::None);
        std::string textures = std::format(R"("baseColor": "{}.png")", base);
        if (!normal.empty())
        {
            REQUIRE(project.files.writeFile(base + "_n.png", normal) == FileError::None);
            textures += std::format(R"(, "normal": "{}_n.png")", base);
        }
        const std::string json = std::format(
            R"({{"format": "illusion.material", "version": 1, "material": {{"roughnessFactor": 0.8, "metallicFactor": 0}}, "textures": {{{}}}}})",
            textures);
        REQUIRE(
            project.files.writeFile(base + ".material", std::as_bytes(std::span(json.data(), json.size()))) ==
            FileError::None);
    }

    void lookFrom(Vec3 position, Vec3 at = Vec3(0.0f, 3.0f, 0.0f))
    {
        Transform camera;
        camera.position = position;
        camera.rotation = glm::quatLookAt(glm::normalize(at - position), Vec3(0, 1, 0));
        view = RenderView::fromCamera(camera, Camera{}, 1.0f);
    }

    void render(SceneRenderer& renderer)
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

    // Pixels showing the clear colour between terrain pixels on both sides (left and right, or above and
    // below): cracks between nodes. The silhouette against the sky is not one.
    [[nodiscard]] static u32 holes(const std::vector<std::byte>& pixels)
    {
        const auto ground = [&](u32 x, u32 y) {
            const usize at = (static_cast<usize>(y) * kSize + x) * 4;
            return pixels[at] != std::byte{0} || pixels[at + 1] != std::byte{0} ||
                   pixels[at + 2] != std::byte{0};
        };
        u32 count = 0;
        for (u32 y = 1; y + 1 < kSize; ++y)
        {
            for (u32 x = 1; x + 1 < kSize; ++x)
            {
                count += !ground(x, y) && ((ground(x - 1, y) && ground(x + 1, y)) ||
                                           (ground(x, y - 1) && ground(x, y + 1)))
                             ? 1u
                             : 0u;
            }
        }
        return count;
    }

    // Pixels that show terrain.
    [[nodiscard]] static u32 covered(const std::vector<std::byte>& pixels)
    {
        u32 count = 0;
        for (usize at = 0; at < pixels.size(); at += 4)
        {
            count +=
                pixels[at] != std::byte{0} || pixels[at + 1] != std::byte{0} || pixels[at + 2] != std::byte{0}
                    ? 1u
                    : 0u;
        }
        return count;
    }
};

} // namespace

TEST_CASE("terrain tiles resolve to height textures and draw as crack-free CDLOD nodes in both paths")
{
    Fixture fixture;
    fixture.resolver->waitIdle(fixture.world);
    for (const Entity tile : fixture.tiles)
    {
        const RenderTerrainTile* resolved = fixture.world.tryGet<RenderTerrainTile>(tile);
        REQUIRE(resolved != nullptr);
        REQUIRE(resolved->data != nullptr);
        CHECK(resolved->data->resolution == kResolution);
        CHECK(fixture.resources->isValid(resolved->heights));
        CHECK(fixture.resources->isValid(resolved->material));
        CHECK(fixture.resources->materialShader(resolved->material) == fixture.resources->terrainShader());
    }
    CHECK(fixture.resolver->statistics().failures == 0);
    CHECK(fixture.resources->isValid(fixture.resources->terrainPatch()));
    CHECK(fixture.resources->submeshCount(fixture.resources->terrainPatch()) == 1);

    std::vector<std::byte> bound;
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(bindless));
        REQUIRE(renderer != nullptr);
        fixture.render(*renderer);
        const RenderStats first = renderer->stats();
        CHECK(first.terrainNodes > 4);
        CHECK(first.visible > 0);
        CHECK(first.shadowCasters > 0);
        fixture.render(*renderer);
        CHECK(renderer->stats().pipelinesBuilt == 0);
        CHECK(renderer->stats().terrainNodes == first.terrainNodes);
        const std::vector<std::byte> image = fixture.image();
        CHECK(Fixture::holes(image) == 0);
        CHECK(Fixture::covered(image) > kSize * kSize / 2);
        if (!bindless)
        {
            golden("terrain", image);
            bound = image;
        }
        else if (renderer->usesBindless())
        {
            CHECK(differingPixels(image, bound) <= kSize * kSize / 100);
        }
    }
}

TEST_CASE("tiles with holes draw through the masked terrain pipelines and tiles without keep the opaque ones")
{
    std::vector<std::byte> whole;
    {
        Fixture fixture;
        fixture.resolver->waitIdle(fixture.world);
        auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
        REQUIRE(renderer != nullptr);
        fixture.render(*renderer);
        CHECK(renderer->stats().terrainNodes > 0);
        CHECK(renderer->stats().terrainMaskedNodes == 0);
        whole = fixture.image();
    }

    Fixture fixture(Ground::HoledHills);
    fixture.resolver->waitIdle(fixture.world);
    CHECK(fixture.resolver->statistics().failures == 0);
    // Tiles 1 and 2 have holes, tiles 0 and 3 none.
    const std::array<bool, 4> holed{false, true, true, false};
    for (usize i = 0; i < fixture.tiles.size(); ++i)
    {
        const RenderTerrainTile* resolved = fixture.world.tryGet<RenderTerrainTile>(fixture.tiles[i]);
        REQUIRE(resolved != nullptr);
        REQUIRE(resolved->data != nullptr);
        CHECK(terrainHasHoles(*resolved->data) == holed[i]);
    }
    std::vector<std::byte> bound;
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(bindless));
        REQUIRE(renderer != nullptr);
        fixture.render(*renderer);
        const RenderStats stats = renderer->stats();
        CHECK(stats.terrainMaskedNodes > 0);
        CHECK(stats.terrainMaskedNodes < stats.terrainNodes);
        CHECK(stats.shadowCasters > 0);
        fixture.render(*renderer);
        CHECK(renderer->stats().pipelinesBuilt == 0);
        const std::vector<std::byte> image = fixture.image();
        // The sky shows through the holes.
        CHECK(Fixture::covered(image) + kSize < Fixture::covered(whole));
        CHECK(Fixture::covered(image) > kSize * kSize / 3);
        if (!bindless)
        {
            golden("terrain-holes", image);
            bound = image;
        }
        else if (renderer->usesBindless())
        {
            CHECK(differingPixels(image, bound) <= kSize * kSize / 100);
        }
    }
}

TEST_CASE("a streamed terrain draws only its resident tiles and its overview where tiles are not loaded")
{
    Fixture fixture;
    // Bake the overview of the four tiles into the first tile's file.
    std::vector<TerrainTileData> data;
    std::vector<TerrainOverviewSource> sources;
    for (u32 i = 0; i < 4; ++i)
    {
        const Vec2 corner(static_cast<f32>(i % 2u) * kTileSize - kTileSize,
                          static_cast<f32>(i / 2u) * kTileSize - kTileSize);
        Expected<TerrainTileData, TerrainDataError> tile = decodeTerrainData(tileFile(corner, Ground::Hills));
        REQUIRE(tile);
        data.push_back(std::move(*tile));
    }
    for (u32 i = 0; i < 4; ++i)
    {
        sources.push_back(TerrainOverviewSource{
            .x = static_cast<i32>(i % 2u) - 1, .z = static_cast<i32>(i / 2u) - 1, .data = &data[i]});
    }
    data[0].overview = makeTerrainOverview(sources);
    REQUIRE(data[0].overview.tiles == 2);
    REQUIRE(fixture.project.files.writeFile("game:/terrain/tile0.terrain", *encodeTerrainData(data[0])) ==
            FileError::None);
    fixture.world.get<Terrain>(fixture.terrain).streamingDistance = 4.0f;

    // Only the tile with its corner at the origin is near the streaming view.
    TerrainStreaming streaming(1.0);
    const Vec3 near[] = {Vec3(20.0f, 30.0f, 20.0f)};
    streaming.update(fixture.world, near, 0.0);
    fixture.resolver->waitIdle(fixture.world);
    CHECK(fixture.resolver->statistics().failures == 0);
    for (usize i = 0; i < fixture.tiles.size(); ++i)
    {
        CAPTURE(i);
        const RenderTerrainTile* resolved = fixture.world.tryGet<RenderTerrainTile>(fixture.tiles[i]);
        REQUIRE(resolved != nullptr);
        CHECK((resolved->data != nullptr) == (i == 3));
    }
    const RenderTerrainOverview* overview = fixture.world.tryGet<RenderTerrainOverview>(fixture.terrain);
    REQUIRE(overview != nullptr);
    REQUIRE(overview->data != nullptr);
    CHECK(overview->data->resolution == kTerrainOverviewResolution);
    CHECK(overview->corner.x == doctest::Approx(-kTileSize));
    CHECK(overview->corner.z == doctest::Approx(-kTileSize));
    CHECK(overview->size == doctest::Approx(2.0f * kTileSize));

    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(bindless));
        REQUIRE(renderer != nullptr);
        fixture.render(*renderer);
        const RenderStats stats = renderer->stats();
        // One overview node for each of the three tiles that are not loaded, CDLOD nodes for the fourth.
        CHECK(stats.terrainOverviewNodes == 3);
        CHECK(stats.terrainNodes > stats.terrainOverviewNodes);
        fixture.render(*renderer);
        CHECK(renderer->stats().pipelinesBuilt == 0);
        // The overview covers the ground the unloaded tiles would.
        CHECK(Fixture::covered(fixture.image()) > kSize * kSize / 2);
    }

    // Without an overview, the tiles that are not loaded draw nothing at all.
    {
        auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
        REQUIRE(renderer != nullptr);
        fixture.render(*renderer);
        const u32 nodes = renderer->stats().terrainNodes;
        const std::vector<std::byte> withOverview = fixture.image();
        fixture.world.remove<RenderTerrainOverview>(fixture.terrain);
        fixture.render(*renderer);
        CHECK(renderer->stats().terrainOverviewNodes == 0);
        CHECK(renderer->stats().terrainNodes == nodes - 3);
        CHECK(Fixture::covered(fixture.image()) + kSize < Fixture::covered(withOverview));
    }

    // Far away and after the cooldown, the last tile is released and nothing of the terrain is resident.
    const Vec3 far[] = {Vec3(500.0f, 30.0f, 500.0f)};
    streaming.update(fixture.world, far, 0.5);
    fixture.resolver->update(fixture.world);
    CHECK(fixture.world.get<RenderTerrainTile>(fixture.tiles[3]).data != nullptr);
    streaming.update(fixture.world, far, 2.0);
    fixture.resolver->update(fixture.world);
    for (const Entity tile : fixture.tiles)
    {
        CHECK(fixture.world.get<RenderTerrainTile>(tile).data == nullptr);
    }
    REQUIRE(fixture.world.tryGet<RenderTerrainOverview>(fixture.terrain) != nullptr);
    CHECK(fixture.world.get<RenderTerrainOverview>(fixture.terrain).data != nullptr);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.render(*renderer);
    CHECK(renderer->stats().terrainOverviewNodes == 4);
    CHECK(renderer->stats().terrainNodes == 4);
    fixture.device->waitIdle();
}

TEST_CASE("terrain nodes stay closed from many viewpoints while the levels change")
{
    Fixture fixture;
    fixture.resolver->waitIdle(fixture.world);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    u32 fewest = ~0u;
    u32 most = 0;
    for (const Vec3 eye : {Vec3(0.0f, 12.0f, 40.0f), Vec3(25.0f, 40.0f, 25.0f), Vec3(-36.0f, 18.0f, 10.0f),
                           Vec3(0.0f, 90.0f, 60.0f), Vec3(10.0f, 8.0f, -40.0f)})
    {
        CAPTURE(eye);
        fixture.lookFrom(eye);
        fixture.render(*renderer);
        fewest = std::min(fewest, renderer->stats().terrainNodes);
        most = std::max(most, renderer->stats().terrainNodes);
        const std::vector<std::byte> image = fixture.image();
        CHECK(Fixture::holes(image) == 0);
        CHECK(Fixture::covered(image) > kSize * kSize / 8);
    }
    CHECK(fewest < most); // the levels differ between the views
}

TEST_CASE(
    "terrain follows its layers, shadow setting and tiles, and releases the GPU resources of removed tiles")
{
    Fixture fixture;
    fixture.resolver->waitIdle(fixture.world);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.render(*renderer);
    const u32 nodes = renderer->stats().terrainNodes;
    REQUIRE(nodes > 0);

    // Not cast into shadow maps: nothing else casts.
    fixture.world.get<Terrain>(fixture.terrain).castShadows = false;
    fixture.render(*renderer);
    CHECK(renderer->stats().shadowCasters == 0);
    CHECK(renderer->stats().terrainNodes > 0);
    fixture.world.get<Terrain>(fixture.terrain).castShadows = true;

    // Layers the view does not draw.
    fixture.view.layerMask = 1;
    fixture.world.get<Terrain>(fixture.terrain).layers = 2;
    fixture.render(*renderer);
    CHECK(renderer->stats().terrainNodes == 0);
    CHECK(Fixture::covered(fixture.image()) == 0);
    fixture.world.get<Terrain>(fixture.terrain).layers = 1;

    // A mesh drawn with a terrain material is not drawn: terrain materials draw only nodes.
    fixture.render(*renderer);
    const u32 visible = renderer->stats().visible;
    const MaterialHandle tileMaterial = fixture.world.get<RenderTerrainTile>(fixture.tiles[0]).material;
    fixture.world.create(Transform{},
                         RenderMesh{fixture.resources->createMesh(makeCube(2.0f)), 0, tileMaterial});
    fixture.render(*renderer);
    CHECK(renderer->stats().terrainNodes == nodes);
    CHECK(renderer->stats().candidates == 1);
    CHECK(renderer->stats().visible == visible);

    // A removed tile stops drawing and its height texture and material are released.
    const RenderTerrainTile removed = fixture.world.get<RenderTerrainTile>(fixture.tiles[3]);
    fixture.world.remove<TerrainTile>(fixture.tiles[3]);
    fixture.resolver->update(fixture.world);
    CHECK_FALSE(fixture.world.has<RenderTerrainTile>(fixture.tiles[3]));
    CHECK_FALSE(fixture.resources->isValid(removed.heights));
    CHECK_FALSE(fixture.resources->isValid(removed.material));
    fixture.render(*renderer);
    CHECK(renderer->stats().terrainNodes < nodes);

    // A tile whose resolution differs from its Terrain's is not drawn and counts as a failure.
    const u32 failures = fixture.resolver->statistics().failures;
    fixture.world.get<Terrain>(fixture.terrain).resolution = 129;
    fixture.resolver->waitIdle(fixture.world);
    CHECK(fixture.resolver->statistics().failures == failures + 3);
    fixture.render(*renderer);
    CHECK(renderer->stats().terrainNodes == 0);
}

TEST_CASE("texture arrays upload layers of one layout and reject the others")
{
    std::unique_ptr<RenderDevice> device =
        RenderDevice::create({.validation = ValidationMode::Enabled, .headless = true});
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        const std::array<Image, 3> layers{
            makeSolidImage(8, 8, Vec4(1.0f, 0.0f, 0.0f, 1.0f), ImageFormat::RGBA8),
            makeSolidImage(8, 8, Vec4(0.0f, 1.0f, 0.0f, 1.0f), ImageFormat::RGBA8),
            makeSolidImage(8, 8, Vec4(0.0f, 0.0f, 1.0f, 1.0f), ImageFormat::RGBA8)};
        const u32 textures = resources.textureCount();
        const u64 bytes = resources.statistics().textureBytes;
        const TextureHandle array = resources.createTextureArray(layers);
        REQUIRE(resources.isValid(array));
        CHECK(resources.textureLayerCount(array) == 3);
        CHECK(resources.textureCount() == textures + 1);
        CHECK(resources.statistics().textureBytes == bytes + 3u * 8u * 8u * 4u);
        CHECK_FALSE(resources.setTextureMips(array, 0));
        const TextureHandle plain = resources.createTexture(layers[0]);
        CHECK(resources.textureLayerCount(plain) == 0);

        const std::array<Image, 2> mixed{layers[0], makeSolidImage(4, 4, Vec4(1.0f), ImageFormat::RGBA8)};
        CHECK(resources.createTextureArray(mixed).index == 0);
        CHECK(resources.createTextureArray({}).index == 0);

        // A 2D field given an array, or an array field given a 2D texture, samples its fallback.
        MaterialDesc desc;
        desc.shader = resources.terrainShader();
        desc.shaderTextures = {ShaderTextureValue{"layerBaseColor", plain},
                               ShaderTextureValue{"heights", array}};
        const MaterialHandle material = resources.createMaterial(desc);
        CHECK(resources.isValid(material));
        resources.releaseMaterial(material);
        resources.releaseTexture(array);
        resources.releaseTexture(plain);
        CHECK(resources.textureLayerCount(array) == 0);
        device->waitIdle();
        resources.collect();
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("a four-layer terrain blends its painted layers alike in the bound and bindless paths")
{
    Fixture fixture(Ground::PaintedHills);
    fixture.resolver->waitIdle(fixture.world);
    CHECK(fixture.resolver->statistics().failures == 0);
    for (const Entity tile : fixture.tiles)
    {
        const RenderTerrainTile& resolved = fixture.world.get<RenderTerrainTile>(tile);
        REQUIRE(resolved.data != nullptr);
        CHECK(resolved.data->layerWeights.size() == terrainLayerWeightBytes(kResolution));
    }

    std::vector<std::byte> bound;
    for (const bool bindless : {false, true})
    {
        CAPTURE(bindless);
        auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(bindless));
        REQUIRE(renderer != nullptr);
        fixture.render(*renderer);
        fixture.render(*renderer);
        CHECK(renderer->stats().pipelinesBuilt == 0);
        const std::vector<std::byte> image = fixture.image();
        CHECK(Fixture::holes(image) == 0);
        CHECK(Fixture::covered(image) > kSize * kSize / 2);
        if (!bindless)
        {
            bound = image;
        }
        else if (renderer->usesBindless())
        {
            CHECK(differingPixels(image, bound) <= kSize * kSize / 100);
        }
    }

    // Without its layers the terrain draws its unpainted look, which differs.
    fixture.world.get<Terrain>(fixture.terrain).surfaceLayers.clear();
    fixture.resolver->waitIdle(fixture.world);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    fixture.render(*renderer);
    CHECK(differingPixels(fixture.image(), bound) > kSize * kSize / 10);
    golden("terrain-layers", bound);
}

namespace
{

// Brightness changes across the middle half of @p pixels (kSize x kSize), summed over its rows (@p rows) or
// its columns: a checker texture stretched along one screen axis changes less often along it.
u32 transitions(const std::vector<std::byte>& pixels, bool rows)
{
    const auto luma = [&](u32 x, u32 y) {
        const usize at = (static_cast<usize>(y) * kSize + x) * 4;
        return std::to_integer<u32>(pixels[at]) + std::to_integer<u32>(pixels[at + 1]) +
               std::to_integer<u32>(pixels[at + 2]);
    };
    const u32 begin = kSize / 4;
    const u32 end = kSize - kSize / 4;
    u32 low = ~0u;
    u32 high = 0;
    for (u32 y = begin; y < end; ++y)
    {
        for (u32 x = begin; x < end; ++x)
        {
            low = std::min(low, luma(x, y));
            high = std::max(high, luma(x, y));
        }
    }
    const u32 middle = (low + high) / 2;
    u32 count = 0;
    for (u32 line = begin; line < end; ++line)
    {
        bool previous = false;
        for (u32 step = begin; step < end; ++step)
        {
            const bool bright = rows ? luma(step, line) > middle : luma(line, step) > middle;
            count += step > begin && bright != previous ? 1u : 0u;
            previous = bright;
        }
    }
    return count;
}

} // namespace

TEST_CASE("triplanar projection removes the stretching of a planar one on a 60-degree slope")
{
    Fixture fixture(Ground::Ramp);
    fixture.world.get<Transform>(fixture.sunLight).rotation =
        glm::quatLookAt(glm::normalize(Vec3(0.2f, -0.6f, 0.77f)), Vec3(0, 1, 0));
    // Straight at the slope, whose normal is (0, 1/2, -sqrt(3)/2), from 30 m.
    const Vec3 centre(0.0f, 16.0f * kRampRise, 0.0f);
    fixture.lookFrom(centre + Vec3(0.0f, 0.5f, -0.8660254f) * 30.0f, centre);
    auto renderer = SceneRenderer::create(*fixture.device, *fixture.resources, description(false));
    REQUIRE(renderer != nullptr);
    std::array<f32, 2> ratios{};
    for (const bool triplanar : {false, true})
    {
        CAPTURE(triplanar);
        fixture.world.get<Terrain>(fixture.terrain).surfaceLayers[0].triplanarSlope =
            triplanar ? 0.5f : 1.5707964f;
        fixture.resolver->waitIdle(fixture.world);
        fixture.render(*renderer);
        const std::vector<std::byte> image = fixture.image();
        CHECK(Fixture::covered(image) > kSize * kSize * 9 / 10);
        // Columns run up the slope, rows across it.
        const u32 along = transitions(image, false);
        const u32 across = transitions(image, true);
        REQUIRE(across > 0);
        ratios[triplanar ? 1 : 0] = static_cast<f32>(along) / static_cast<f32>(across);
    }
    // Seen face-on, a planar projection from above stretches the checks twice along the slope (1 / cos 60);
    // the side projection of the triplanar one keeps them nearly square.
    CHECK(ratios[0] < 0.65f);
    CHECK(ratios[1] > 0.75f);
}
