// Terrain in the renderer (docs/adr/0074-terrain.md): TerrainTiles resolved into height textures and tile
// materials, CDLOD nodes drawn without cracks into the camera and shadow passes in the bound and bindless
// paths, layers, and the GPU resources released with the tiles. Every test checks that the validation layers
// report nothing.

#include "TestSupport.hpp"
#include "assets/AssetTestProject.hpp"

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

#include <doctest/doctest.h>

#include <algorithm>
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

// Rolling hills, continuous across tiles so that neighbours share their edge samples.
f32 hills(f32 x, f32 z)
{
    return 3.0f + 3.0f * std::sin(x * 0.15f) * std::cos(z * 0.12f) + 0.05f * x;
}

// The tile at @p corner, quantised over the height range shared by all tiles, so that the edge samples of
// neighbours are equal.
std::vector<std::byte> tileFile(Vec2 corner)
{
    std::vector<f32> heights(static_cast<usize>(kResolution) * kResolution);
    const f32 spacing = kTileSize / static_cast<f32>(kResolution - 1u);
    for (u32 z = 0; z < kResolution; ++z)
    {
        for (u32 x = 0; x < kResolution; ++x)
        {
            heights[static_cast<usize>(z) * kResolution + x] =
                hills(corner.x + static_cast<f32>(x) * spacing, corner.y + static_cast<f32>(z) * spacing);
        }
    }
    Expected<std::vector<std::byte>, TerrainDataError> bytes =
        encodeTerrainData(makeTerrainTileData(kResolution, heights, -5.0f, 10.0f));
    REQUIRE(bytes);
    return std::move(*bytes);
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
    Entity terrain;
    std::vector<Entity> tiles;

    Fixture()
    {
        reflectCoreComponents();
        reflectRenderComponents();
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
        world.create(sun, light);

        terrain = world.create(
            Transform{}, Terrain{.tileSize = kTileSize, .resolution = kResolution, .lodDistance = 20.0f});
        for (u32 i = 0; i < 4; ++i)
        {
            const Vec2 corner(static_cast<f32>(i % 2u) * kTileSize - kTileSize,
                              static_cast<f32>(i / 2u) * kTileSize - kTileSize);
            const std::string path = std::format("game:/terrain/tile{}.terrain", i);
            REQUIRE(project.files.writeFile(path, tileFile(corner)) == FileError::None);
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
