// Benchmarks of the RenderAssetResolver. It needs RenderResources (and so a Vulkan device), but measures
// only CPU work: checking a World whose renderers are all resolved, and streaming terrain tiles.

#include "Budget.hpp"

#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/assets/TerrainData.hpp>
#include <illusion/core/Assert.hpp>
#include <illusion/core/AssetRef.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/core/Time.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/RenderAssets.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/terrain/TerrainComponents.hpp>
#include <illusion/terrain/TerrainStreaming.hpp>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <format>
#include <memory>
#include <string>
#include <vector>

using namespace illusion;

// Budgets are roughly 5-10x a desktop result (see Budget.hpp).

ILL_BENCHMARK("render/asset-resolve-steady", 5.0)
{
    constexpr u32 kCount = 100'000;
    RenderDeviceDesc desc;
    desc.headless = true;
    desc.validation = ValidationMode::Disabled;
    const std::unique_ptr<RenderDevice> device = RenderDevice::create(desc);
    ILL_CHECK(device != nullptr, "the GPU benchmarks need a Vulkan 1.3 device");
    {
        JobSystem jobs;
        VirtualFileSystem files;
        AssetStreamer streamer(files, jobs, AssetStreamerDesc{.cacheMount = ""});
        RenderResources resources(*device);
        RenderAssetCache cache(resources, streamer);
        RenderAssetResolver resolver(cache);
        World world;
        const AssetRef meshes[] = {AssetRef("builtin:/mesh/cube"), AssetRef("builtin:/mesh/sphere")};
        for (u32 i = 0; i < kCount; ++i)
        {
            Transform transform;
            transform.position = Vec3(static_cast<f32>(i % 100), 0.0f, static_cast<f32>(i / 100));
            world.create(transform, MeshRenderer{.mesh = meshes[i % 2]});
        }
        resolver.waitIdle(world, &jobs);
        resolver.update(world, &jobs);
        bench.batch(kCount)
            .unit("renderer")
            .minEpochIterations(200)
            .run("100k resolved MeshRenderers checked on the Job System",
                 [&] { resolver.update(world, &jobs); });
    }
    device->waitIdle();
}

ILL_BENCHMARK("render/asset-cache-steady", 50.0)
{
    // The per-frame cost of a cache with nothing to load or reload: RenderResources::collect() included.
    RenderDeviceDesc desc;
    desc.headless = true;
    desc.validation = ValidationMode::Disabled;
    const std::unique_ptr<RenderDevice> device = RenderDevice::create(desc);
    ILL_CHECK(device != nullptr, "the GPU benchmarks need a Vulkan 1.3 device");
    {
        JobSystem jobs;
        VirtualFileSystem files;
        AssetStreamer streamer(files, jobs, AssetStreamerDesc{.cacheMount = ""});
        RenderResources resources(*device);
        RenderAssetCache cache(resources, streamer);
        RenderAssetResolver resolver(cache);
        World world;
        world.create(Transform{}, MeshRenderer{.mesh = AssetRef("builtin:/mesh/cube")});
        resolver.waitIdle(world, &jobs);
        bench.unit("update").minEpochIterations(10'000).run("RenderAssetCache::update with nothing to do",
                                                            [&] { cache.update(); });
    }
    device->waitIdle();
}

ILL_BENCHMARK("render/update-material", 500'000.0)
{
    // Live material editing: one updateMaterial() per frame with new factors (no new binding set).
    RenderDeviceDesc desc;
    desc.headless = true;
    desc.validation = ValidationMode::Disabled;
    const std::unique_ptr<RenderDevice> device = RenderDevice::create(desc);
    ILL_CHECK(device != nullptr, "the GPU benchmarks need a Vulkan 1.3 device");
    {
        RenderResources resources(*device);
        MaterialDesc material;
        const MaterialHandle handle = resources.createMaterial(material);
        f32 roughness = 0.0f;
        bench.unit("update").minEpochIterations(200).run("RenderResources::updateMaterial", [&] {
            roughness = roughness >= 1.0f ? 0.0f : roughness + 0.01f;
            material.parameters.roughnessFactor = roughness;
            resources.updateMaterial(handle, material);
        });
    }
    device->waitIdle();
}

ILL_BENCHMARK("render/terrain-streaming", 200'000.0)
{
    // A camera flying over a streamed world of 16 x 16 tiles of 257 samples: per frame, the streaming
    // decision and the resolver's loads, texture uploads and releases (file reads and decoding run on the
    // streamer's threads, texels on background Jobs). The median frame has the usual budget; the worst frame
    // is checked against the ADR's load budget of 2 ms.
    constexpr u32 kTiles = 16;
    constexpr u32 kResolution = 257;
    constexpr f32 kTileSize = 128.0f;
    RenderDeviceDesc desc;
    desc.headless = true;
    desc.validation = ValidationMode::Disabled;
    const std::unique_ptr<RenderDevice> device = RenderDevice::create(desc);
    ILL_CHECK(device != nullptr, "the GPU benchmarks need a Vulkan 1.3 device");
    const std::filesystem::path root =
        std::filesystem::temp_directory_path() / "illusion-bench-terrain-streaming";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root);
    {
        JobSystem jobs;
        VirtualFileSystem files;
        ILL_CHECK(files.mount("game", root, MountAccess::ReadWrite) == FileError::None, "cannot mount {}",
                  root.string());
        AssetStreamer streamer(files, jobs, AssetStreamerDesc{.cacheMount = ""});
        RenderResources resources(*device);
        RenderAssetCache cache(resources, streamer);
        RenderAssetResolver resolver(cache);
        World world;
        Terrain settings{.tileSize = kTileSize, .resolution = kResolution};
        settings.streamingDistance = 300.0f;
        const Entity terrain = world.create(Transform{}, settings);
        std::vector<f32> heights(static_cast<usize>(kResolution) * kResolution);
        std::vector<TerrainTileData> tiles;
        tiles.reserve(kTiles * kTiles);
        for (u32 i = 0; i < kTiles * kTiles; ++i)
        {
            const f32 cornerX = static_cast<f32>(i % kTiles) * kTileSize;
            const f32 cornerZ = static_cast<f32>(i / kTiles) * kTileSize;
            const f32 step = kTileSize / static_cast<f32>(kResolution - 1);
            for (u32 z = 0; z < kResolution; ++z)
            {
                for (u32 x = 0; x < kResolution; ++x)
                {
                    const f32 wx = cornerX + static_cast<f32>(x) * step;
                    const f32 wz = cornerZ + static_cast<f32>(z) * step;
                    heights[static_cast<usize>(z) * kResolution + x] =
                        30.0f * std::sin(wx * 0.004f) * std::cos(wz * 0.005f) + 4.0f * std::sin(wx * 0.05f);
                }
            }
            tiles.push_back(makeTerrainTileData(kResolution, heights, -40.0f, 40.0f));
        }
        std::vector<TerrainOverviewSource> sources;
        for (u32 i = 0; i < kTiles * kTiles; ++i)
        {
            sources.push_back(TerrainOverviewSource{
                .x = static_cast<i32>(i % kTiles), .z = static_cast<i32>(i / kTiles), .data = &tiles[i]});
        }
        tiles[0].overview = makeTerrainOverview(sources);
        for (u32 i = 0; i < kTiles * kTiles; ++i)
        {
            const std::string path = std::format("game:/terrain/tile{}.terrain", i);
            ILL_CHECK(files.writeFile(path, *encodeTerrainData(tiles[i])) == FileError::None,
                      "cannot write {}", path);
            Transform at;
            at.position = Vec3(static_cast<f32>(i % kTiles) * kTileSize, 0.0f,
                               static_cast<f32>(i / kTiles) * kTileSize);
            const Entity tile = world.create(at, TerrainTile{AssetRef(path)});
            (void)setParent(world, tile, terrain);
        }
        tiles.clear();

        TerrainStreaming streaming(1.0);
        f64 seconds = 0.0;
        u32 frame = 0;
        f64 worst = 0.0;
        const f32 extent = kTileSize * static_cast<f32>(kTiles);
        const auto flyFrame = [&] {
            // Back and forth along the diagonal at 8 m per frame (480 m/s at 60 frames per second).
            const f32 travel = std::fmod(static_cast<f32>(frame) * 8.0f, 2.0f * extent);
            const f32 along = travel < extent ? travel : 2.0f * extent - travel;
            const Vec3 view(along, 60.0f, along);
            const Stopwatch watch;
            streamer.update();
            streaming.update(world, std::span(&view, 1), seconds);
            cache.update();
            resolver.update(world, &jobs);
            worst = std::max(worst, watch.elapsedSeconds());
            ++frame;
            seconds += 1.0 / 60.0;
        };
        // The loading screen: the tiles around the start, then the fly-over starts.
        flyFrame();
        resolver.waitIdle(world, &jobs);
        ILL_CHECK(world.tryGet<RenderTerrainOverview>(terrain) != nullptr,
                  "the streamed terrain has an overview");
        worst = 0.0;
        bench.batch(1).unit("frame").epochs(400).epochIterations(1).run(
            "16 x 16 tiles of 257 samples flown over, loads and uploads per frame", flyFrame);
        f64 tolerance = 1.0;
        if (const char* env = std::getenv("ILLUSION_BENCH_TOLERANCE"))
        {
            tolerance = std::max(std::strtod(env, nullptr), 1.0);
        }
        std::printf("render/terrain-streaming: worst frame %.3f ms over %u frames\n", worst * 1e3, frame);
        if (worst > 0.002 * tolerance)
        {
            illusion::bench::fail(std::format(
                "render/terrain-streaming: a frame took {:.3f} ms, over the 2 ms load budget", worst * 1e3));
        }
    }
    device->waitIdle();
    std::filesystem::remove_all(root);
}
