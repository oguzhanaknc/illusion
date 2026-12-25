// Frame-time benchmarks of the SceneRenderer on the local GPU (CPU recording plus GPU execution, with
// a wait for completion). Run in Release on real hardware; CI's software rasterizer does not run them.

#include "Budget.hpp"

#include <illusion/assets/Image.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/assets/ProbeData.hpp>
#include <illusion/assets/ShaderAsset.hpp>
#include <illusion/assets/TerrainData.hpp>
#include <illusion/assets/TerrainLayerPack.hpp>
#include <illusion/core/Assert.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/particles/ParticleComponents.hpp>
#include <illusion/particles/ParticleWorld.hpp>
#include <illusion/render/CinematicEffects.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/DecalComponents.hpp>
#include <illusion/render/ProbeComponents.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneRenderer.hpp>
#include <illusion/terrain/TerrainComponents.hpp>
#include <illusion/terrain/TerrainSampling.hpp>

#include <glm/gtc/packing.hpp>

#include <array>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace illusion::bench_shaders
{
// tests/data/shaders/Glow.shader, compiled at build time (benchmarks/CMakeLists.txt).
std::span<const std::byte> glowShader() noexcept;
} // namespace illusion::bench_shaders

using namespace illusion;

namespace
{

constexpr u32 kWidth = 1280;
constexpr u32 kHeight = 720;

struct Scene
{
    std::unique_ptr<RenderDevice> device;
    std::unique_ptr<RenderResources> resources;
    std::unique_ptr<SceneRenderer> renderer;
    nvrhi::TextureHandle target;
    nvrhi::CommandListHandle commands;
    World world;
    JobSystem jobs;
    RenderView view;

    explicit Scene(UVec2 size = UVec2(kWidth, kHeight), bool gpuTimers = false)
    {
        RenderDeviceDesc desc;
        desc.headless = true;
        desc.validation = ValidationMode::Disabled;
        device = RenderDevice::create(desc);
        ILL_CHECK(device != nullptr, "the GPU benchmarks need a Vulkan 1.3 device");
        resources = std::make_unique<RenderResources>(*device);
        SceneRendererDesc rendererDesc;
        rendererDesc.colorFormat = nvrhi::Format::RGBA8_UNORM;
        rendererDesc.gpuTimers = gpuTimers;
        renderer = SceneRenderer::create(*device, *resources, rendererDesc);
        nvrhi::TextureDesc targetDesc;
        targetDesc.width = size.x;
        targetDesc.height = size.y;
        targetDesc.format = nvrhi::Format::RGBA8_UNORM;
        targetDesc.isRenderTarget = true;
        targetDesc.debugName = "Benchmark target";
        targetDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
        target = device->device()->createTexture(targetDesc);
        commands = device->device()->createCommandList();

        Transform camera;
        camera.position = Vec3(0.0f, 8.0f, 30.0f);
        camera.rotation = glm::quatLookAt(glm::normalize(Vec3(0.0f, -8.0f, -30.0f)), Vec3(0.0f, 1.0f, 0.0f));
        view = RenderView::fromCamera(camera, Camera{}, static_cast<f32>(size.x) / static_cast<f32>(size.y));
        Transform sun;
        sun.rotation = glm::quatLookAt(glm::normalize(Vec3(-0.4f, -1.0f, -0.6f)), Vec3(0.0f, 1.0f, 0.0f));
        world.create(sun, DirectionalLight{});
    }

    // A grid of `count` cubes using `materials` different materials.
    void addCubes(u32 count, u32 materials)
    {
        const MeshHandle cube = resources->createMesh(makeCube(0.5f), "Cube");
        std::vector<MaterialHandle> handles;
        for (u32 m = 0; m < materials; ++m)
        {
            MaterialDesc material;
            material.parameters.baseColorFactor =
                Vec4(static_cast<f32>(m) / static_cast<f32>(materials), 0.5f, 0.5f, 1.0f);
            handles.push_back(resources->createMaterial(material));
        }
        for (u32 i = 0; i < count; ++i)
        {
            Transform t;
            t.position = Vec3(static_cast<f32>(i % 100) - 50.0f, 0.0f, -static_cast<f32>(i / 100));
            world.create(t, RenderMesh{cube, 0, handles[i % materials]});
        }
    }

    void frame()
    {
        commands->open();
        renderer->render(commands, target, world, view, &jobs);
        commands->close();
        device->device()->executeCommandList(commands);
        device->device()->waitForIdle();
        device->device()->runGarbageCollection();
    }
};

} // namespace

// Budgets are roughly 5-10x an RTX 4070 SUPER result (see Budget.hpp).

ILL_BENCHMARK("render/empty-frame", 3'000'000.0)
{
    Scene scene;
    bench.batch(1).unit("frame").run("shadows, culling, GTAO, bloom, tonemap at 1280x720, no meshes",
                                     [&] { scene.frame(); });
}

ILL_BENCHMARK("render/volumetric-fog", 3'000'000.0)
{
    Scene scene;
    scene.world.create(VolumetricFog{});
    for (u32 i = 0; i < 16; ++i)
    {
        Transform at;
        at.position = Vec3(static_cast<f32>(i % 4) * 6.0f - 9.0f, 1.0f, -static_cast<f32>(i / 4) * 6.0f);
        scene.world.create(at, PointLight{});
    }
    bench.batch(1).unit("frame").run("empty frame plus shadowed fog with 16 point lights at 1280x720",
                                     [&] { scene.frame(); });
}

ILL_BENCHMARK("render/point-light-shadows", 6'000'000.0)
{
    Scene scene;
    scene.addCubes(2'000, 10);
    for (u32 i = 0; i < kMaxShadowedPointLights; ++i)
    {
        Transform at;
        at.position = Vec3(static_cast<f32>(i) * 12.0f - 18.0f, 2.0f, -5.0f);
        PointLight light{Vec3(1.0f), 40.0f, 12.0f};
        light.castShadows = true;
        scene.world.create(at, light);
    }
    bench.batch(1).unit("frame").run("2k cubes lit by 4 point lights with 512x512 cube shadow maps, 1280x720",
                                     [&] { scene.frame(); });
}

ILL_BENCHMARK("render/clustered-lights-512", 8'000'000.0)
{
    Scene scene;
    scene.addCubes(2'000, 10);
    // 512 point and spot lights over the cubes, a few dozen of them overlapping any pixel.
    for (u32 i = 0; i < 512; ++i)
    {
        Transform at;
        at.position = Vec3(static_cast<f32>(i % 32) * 1.5f - 24.0f, 1.0f + static_cast<f32>(i % 3),
                           -2.0f - static_cast<f32>(i / 32) * 2.5f);
        const Vec3 color(0.5f + 0.5f * static_cast<f32>(i % 2), 0.6f,
                         0.5f + 0.5f * static_cast<f32>(i % 5) / 4.0f);
        if (i % 4 == 0)
        {
            at.rotation = glm::angleAxis(-1.5707964f, Vec3(1.0f, 0.0f, 0.0f));
            scene.world.create(at, SpotLight{color, 30.0f, 8.0f, 0.3f, 0.6f});
        }
        else
        {
            scene.world.create(at, PointLight{color, 10.0f, 4.0f});
        }
    }
    bench.batch(1).unit("frame").run("2k cubes lit by 384 point and 128 spot lights, 1280x720",
                                     [&] { scene.frame(); });
}

ILL_BENCHMARK("render/reflection-probes-32", 8'000'000.0)
{
    Scene scene(UVec2(1920, 1080));
    scene.addCubes(2'000, 10);
    // 32 probes in two overlapping rows, so that most pixels blend two or three of them.
    for (u32 i = 0; i < 32; ++i)
    {
        Transform at;
        at.position =
            Vec3(static_cast<f32>(i % 16) * 6.0f - 45.0f, 2.0f, -5.0f - static_cast<f32>(i / 16) * 8.0f);
        ReflectionProbe probe;
        probe.size = Vec3(9.0f, 6.0f, 12.0f);
        probe.blendDistance = 1.5f;
        probe.priority = static_cast<i32>(i % 3);
        scene.world.create(at, probe);
    }
    while (scene.renderer->stats().reflectionProbes < 32 ||
           scene.renderer->stats().reflectionProbesPending > 0)
    {
        scene.frame();
    }
    bench.batch(1).unit("frame").run("2k cubes reflecting 32 overlapping probes, 1920x1080",
                                     [&] { scene.frame(); });
}

namespace
{

// Baked data for a volume of @p counts probes: grey light from above, every probe live and 2 m from its
// walls; with @p surfaces a surface map of grey walls around each.
std::shared_ptr<const ProbeData> benchmarkVolumeData(std::array<u32, 3> counts, bool surfaces = false)
{
    ProbeData data;
    data.kind = ProbeKind::Irradiance;
    data.faceSize = kIrradianceDistanceTexels;
    data.mipCount = 1;
    data.probeCounts = counts;
    const u32 probes = irradianceProbeCount(counts);
    data.surfaceTexels = surfaces ? kIrradianceSurfaceTexels : 0u;
    data.payload.resize(irradiancePayloadBytes(probes, data.surfaceTexels));
    const usize distanceTexels = static_cast<usize>(kIrradianceDistanceTexels) * kIrradianceDistanceTexels;
    for (u32 p = 0; p < probes; ++p)
    {
        const std::array<u64, kIrradianceShTexels> texels{glm::packHalf4x16(Vec4(2.0f, 2.0f, 2.0f, 0.5f)),
                                                          glm::packHalf4x16(Vec4(0.5f, 0.5f, 0.0f, 0.0f)),
                                                          0,
                                                          0,
                                                          0,
                                                          0,
                                                          glm::packHalf4x16(Vec4(0.0f, 0.0f, 0.0f, 1.0f))};
        std::memcpy(data.payload.data() + static_cast<usize>(p) * sizeof(texels), texels.data(),
                    sizeof(texels));
    }
    const u32 moments = glm::packHalf2x16(Vec2(2.0f, 4.5f));
    for (usize t = 0; t < probes * distanceTexels; ++t)
    {
        std::memcpy(data.payload.data() + probes * kIrradianceShTexels * sizeof(u64) + t * sizeof(u32),
                    &moments, sizeof(moments));
    }
    const ProbeSurface wall{.albedo = 0xFF808080u, .normal = 0x7FFF7FFFu, .distance = 2.0f, .emission = 0};
    const usize surfaceTexels = static_cast<usize>(data.surfaceTexels) * data.surfaceTexels * probes;
    const usize firstSurface = data.payload.size() - surfaceTexels * sizeof(wall);
    for (usize t = 0; t < surfaceTexels; ++t)
    {
        std::memcpy(data.payload.data() + firstSurface + t * sizeof(wall), &wall, sizeof(wall));
    }
    return std::make_shared<const ProbeData>(std::move(data));
}

} // namespace

ILL_BENCHMARK("render/irradiance-volume-1080p", 8'000'000.0)
{
    Scene scene(UVec2(1920, 1080), true);
    scene.addCubes(2'000, 10);
    std::vector<Entity> probes;
    // The 32 reflection probes of render/reflection-probes-32 and four overlapping volumes of 1,024 probes
    // each over the whole view: every pixel samples probes and one volume, two where the boxes overlap.
    for (u32 i = 0; i < 32; ++i)
    {
        Transform at;
        at.position =
            Vec3(static_cast<f32>(i % 16) * 6.0f - 45.0f, 2.0f, -5.0f - static_cast<f32>(i / 16) * 8.0f);
        ReflectionProbe probe;
        probe.size = Vec3(9.0f, 6.0f, 12.0f);
        probe.blendDistance = 1.5f;
        probe.priority = static_cast<i32>(i % 3);
        probes.push_back(scene.world.create(at, probe));
    }
    const std::array<u32, 3> counts{16, 4, 16};
    const auto data = benchmarkVolumeData(counts);
    for (u32 i = 0; i < 4; ++i)
    {
        Transform at;
        at.position = Vec3(static_cast<f32>(i % 2) * 50.0f - 25.0f, 3.0f, -static_cast<f32>(i / 2) * 15.0f);
        IrradianceVolume volume;
        volume.size = Vec3(60.0f, 8.0f, 40.0f);
        volume.probeCounts = counts;
        volume.blendDistance = 1.0f;
        volume.priority = static_cast<i32>(i);
        probes.push_back(scene.world.create(at, volume, RenderIrradianceVolume{data, 0}));
    }
    while (scene.renderer->stats().reflectionProbes < 32 ||
           scene.renderer->stats().reflectionProbesPending > 0)
    {
        scene.frame();
    }
    ILL_CHECK(scene.renderer->stats().irradianceVolumes == 4,
              "every volume of the benchmark must be sampled");
    bench.batch(1).unit("frame").run("2k cubes in 32 reflection probes and 4 irradiance volumes, 1920x1080",
                                     [&] { scene.frame(); });
    // The shading pass with and without the probes: the difference is the cost of sampling them.
    const auto shading = [&] {
        f32 sum = 0.0f;
        for (u32 frame = 0; frame < 60; ++frame)
        {
            scene.frame();
            sum += scene.renderer->gpuTimings().shading;
        }
        return sum / 60.0f;
    };
    const f32 withProbes = shading();
    for (const Entity entity : probes)
    {
        scene.world.destroy(entity);
    }
    const f32 withoutProbes = shading();
    if (scene.renderer->gpuTimings().valid)
    {
        std::printf(
            "render/irradiance-volume-1080p: shading %.3f ms with probes, %.3f ms without: probe sampling "
            "%.3f ms on the GPU\n",
            static_cast<double>(withProbes), static_cast<double>(withoutProbes),
            static_cast<double>(withProbes - withoutProbes));
    }
}

ILL_BENCHMARK("render/irradiance-relight-512", 5'000'000.0)
{
    Scene scene(UVec2(kWidth, kHeight), true);
    // 1,024 live probes, 512 of them lit per frame by the sun and eight lamps, four of them with shadows.
    Transform at;
    at.position = Vec3(0.0f, 3.0f, 0.0f);
    IrradianceVolume volume;
    volume.size = Vec3(60.0f, 8.0f, 40.0f);
    volume.probeCounts = {16, 4, 16};
    volume.live = true;
    const Entity entity = scene.world.create(
        at, volume, RenderIrradianceVolume{benchmarkVolumeData(volume.probeCounts, true), 0});
    for (u32 i = 0; i < 8; ++i)
    {
        Transform lamp;
        lamp.position = Vec3(static_cast<f32>(i) * 6.0f - 21.0f, 2.0f, 0.0f);
        PointLight light;
        light.castShadows = i % 2 == 0;
        scene.world.create(lamp, light);
    }
    const auto shading = [&] {
        f32 sum = 0.0f;
        for (u32 frame = 0; frame < 60; ++frame)
        {
            scene.frame();
            sum += scene.renderer->gpuTimings().shading;
        }
        return sum / 60.0f;
    };
    const f32 live = shading();
    ILL_CHECK(scene.renderer->stats().irradianceProbesRelit == 512, "the benchmark must light 512 probes");
    bench.batch(1).unit("frame").run("512 of 1,024 live probes lit by the sun and 8 lamps",
                                     [&] { scene.frame(); });
    scene.world.get<IrradianceVolume>(entity).live = false;
    const f32 baked = shading();
    if (scene.renderer->gpuTimings().valid)
    {
        std::printf("render/irradiance-relight-512: shading %.3f ms live, %.3f ms baked: relighting %.3f ms "
                    "on the GPU\n",
                    static_cast<double>(live), static_cast<double>(baked), static_cast<double>(live - baked));
    }
}

namespace
{

constexpr u32 kTerrainResolution = 257;
constexpr f32 kTerrainTileSize = 128.0f;
constexpr u32 kTerrainLayerSize = 512;

// A noisy RGBA8 image of @p size squared around @p color, the texture of one benchmark layer.
Image terrainLayerImage(Vec3 color, u32 seed, ImageFormat format)
{
    Image image;
    image.format = format;
    image.data.resize(static_cast<usize>(kTerrainLayerSize) * kTerrainLayerSize * 4);
    u32 state = seed * 747796405u + 2891336453u;
    for (usize i = 0; i < image.data.size(); i += 4)
    {
        state = state * 1664525u + 1013904223u;
        const f32 noise = 0.6f + 0.4f * static_cast<f32>(state >> 24) / 255.0f;
        for (usize c = 0; c < 3; ++c)
        {
            image.data[i + c] =
                static_cast<std::byte>(static_cast<u32>(color[static_cast<i32>(c)] * noise * 255.0f));
        }
        image.data[i + 3] = std::byte{255};
    }
    image.mips.push_back(ImageMip{
        .width = kTerrainLayerSize, .height = kTerrainLayerSize, .offset = 0, .size = image.data.size()});
    return image;
}

// Rolling hills over a tile at @p corner, continuous across tiles, with four layers painted in bands that
// overlap, so that most pixels blend two to four layers.
TerrainTileData benchmarkTerrainTile(Vec2 corner)
{
    std::vector<f32> heights(static_cast<usize>(kTerrainResolution) * kTerrainResolution);
    std::vector<u8> weights(terrainLayerWeightBytes(kTerrainResolution), 0);
    const f32 step = kTerrainTileSize / static_cast<f32>(kTerrainResolution - 1);
    for (u32 z = 0; z < kTerrainResolution; ++z)
    {
        for (u32 x = 0; x < kTerrainResolution; ++x)
        {
            const f32 wx = corner.x + static_cast<f32>(x) * step;
            const f32 wz = corner.y + static_cast<f32>(z) * step;
            const usize sample = static_cast<usize>(z) * kTerrainResolution + x;
            heights[sample] =
                6.0f * std::sin(wx * 0.05f) * std::cos(wz * 0.04f) + 2.0f * std::sin(wx * 0.17f + wz * 0.11f);
            for (u32 layer = 0; layer < 4; ++layer)
            {
                const f32 band = std::sin(wx * 0.03f + wz * 0.02f + static_cast<f32>(layer) * 1.5708f);
                weights[sample * 4 + layer] = static_cast<u8>(std::clamp(band, 0.0f, 1.0f) * 255.0f);
            }
        }
    }
    TerrainTileData tile = makeTerrainTileData(kTerrainResolution, heights, -10.0f, 10.0f);
    tile.layerWeights = std::move(weights);
    normalizeTerrainLayerWeights(kTerrainResolution, tile.layerWeights);
    return tile;
}

} // namespace

ILL_BENCHMARK("render/terrain-1080p", 12'000'000.0)
{
    Scene scene(UVec2(1920, 1080), true);
    Transform camera;
    camera.position = Vec3(0.0f, 20.0f, 40.0f);
    camera.rotation = glm::quatLookAt(glm::normalize(Vec3(0.0f, -20.0f, -100.0f)), Vec3(0.0f, 1.0f, 0.0f));
    scene.view = RenderView::fromCamera(camera, Camera{}, 1920.0f / 1080.0f);
    RenderResources& resources = *scene.resources;
    const std::array<Vec3, 4> colors{Vec3(0.3f, 0.45f, 0.2f), Vec3(0.5f, 0.45f, 0.35f),
                                     Vec3(0.55f, 0.55f, 0.5f), Vec3(0.4f, 0.3f, 0.2f)};
    std::vector<Image> images;
    images.reserve(8);
    for (u32 layer = 0; layer < 4; ++layer)
    {
        images.push_back(terrainLayerImage(colors[layer], layer, ImageFormat::RGBA8Srgb));
        images.push_back(terrainLayerImage(Vec3(0.5f, 0.5f, 1.0f), layer + 4, ImageFormat::RGBA8));
    }
    std::array<TerrainLayerSource, 4> sources{};
    for (u32 layer = 0; layer < 4; ++layer)
    {
        sources[layer] =
            TerrainLayerSource{.baseColor = &images[layer * 2], .normal = &images[layer * 2 + 1]};
    }
    const TerrainLayerArrays packed = packTerrainLayers(sources, kTerrainLayerMaxSize, true, &scene.jobs);
    const std::array<TextureHandle, 3> arrays{
        resources.createTextureArray(packed.baseColor, "Layer base colour"),
        resources.createTextureArray(packed.normal, "Layer normals"),
        resources.createTextureArray(packed.orm, "Layer ORM")};

    Terrain settings{.tileSize = kTerrainTileSize, .resolution = kTerrainResolution};
    settings.surfaceLayers.resize(4);
    const Entity terrain = scene.world.create(Transform{}, settings);
    for (u32 i = 0; i < 4; ++i)
    {
        const Vec2 corner(static_cast<f32>(i % 2) * kTerrainTileSize - kTerrainTileSize,
                          static_cast<f32>(i / 2) * kTerrainTileSize - 2.0f * kTerrainTileSize + 32.0f);
        auto data = std::make_shared<const TerrainTileData>(benchmarkTerrainTile(corner));
        Image heights;
        heights.format = ImageFormat::RGBA8;
        heights.data = makeTerrainHeightTexels(*data, kTerrainTileSize);
        heights.mips.push_back(ImageMip{.width = kTerrainResolution,
                                        .height = kTerrainResolution,
                                        .offset = 0,
                                        .size = heights.data.size()});
        MaterialDesc desc;
        desc.shader = resources.terrainShader();
        desc.shaderTextures.push_back(
            {std::string(kTerrainHeightsTexture), resources.createTexture(heights, "Heights")});
        const usize mapBytes = data->layerWeights.size() / kTerrainLayerWeightMaps;
        for (usize map = 0; map < kTerrainLayerWeightMaps; ++map)
        {
            Image weights;
            weights.format = ImageFormat::RGBA8;
            weights.data.resize(mapBytes);
            std::memcpy(weights.data.data(), data->layerWeights.data() + map * mapBytes, mapBytes);
            weights.mips.push_back(ImageMip{
                .width = kTerrainResolution, .height = kTerrainResolution, .offset = 0, .size = mapBytes});
            desc.shaderTextures.push_back(
                {std::string(kTerrainLayerWeightTextures[map]), resources.createTexture(weights, "Weights")});
        }
        for (usize array = 0; array < arrays.size(); ++array)
        {
            desc.shaderTextures.push_back({std::string(kTerrainLayerTextureArrays[array]), arrays[array]});
        }
        desc.shaderParameters.push_back(
            {std::string(kTerrainResolutionParameter), {static_cast<f32>(kTerrainResolution)}});
        desc.shaderParameters.push_back({std::string(kTerrainLayerCountParameter), {4.0f}});
        for (u32 layer = 0; layer < 4; ++layer)
        {
            desc.shaderParameters.push_back(
                {std::string(kTerrainLayerParameters[layer]), {4.0f, 0.7071f, 1.0f, 0.0f}});
        }
        Transform at;
        at.position = Vec3(corner.x, 0.0f, corner.y);
        const Entity tile = scene.world.create(
            at, RenderTerrainTile{
                    .data = data, .heights = {}, .material = resources.createMaterial(desc), .sourceKey = 0});
        (void)setParent(scene.world, tile, terrain);
    }
    for (u32 frame = 0; frame < 1000 && scene.renderer->stats().terrainNodes == 0; ++frame)
    {
        scene.frame();
    }
    ILL_CHECK(scene.renderer->stats().terrainNodes > 0, "the benchmark terrain must be drawn");
    bench.batch(1).unit("frame").run("2 x 2 tiles of 257 samples with four painted layers, 1920x1080",
                                     [&] { scene.frame(); });
    if (scene.renderer->gpuTimings().valid)
    {
        std::printf("render/terrain-1080p: depth %.3f ms, shading %.3f ms, shadows %.3f ms on the GPU\n",
                    static_cast<double>(scene.renderer->gpuTimings().depth),
                    static_cast<double>(scene.renderer->gpuTimings().shading),
                    static_cast<double>(scene.renderer->gpuTimings().shadows));
    }
}

ILL_BENCHMARK("render/contact-shadows-1080p", 12'000'000.0)
{
    Scene scene(UVec2(1920, 1080), true);
    scene.addCubes(2'000, 10);
    const MeshHandle ground = scene.resources->createMesh(makePlane(120.0f), "Ground");
    Transform floor;
    floor.position = Vec3(0.0f, -0.5f, 0.0f);
    scene.world.create(floor, RenderMesh{ground, 0, MaterialHandle{}});
    // The sun (the shadowed light) and 16 point lights near the camera march contact shadows on every pixel.
    for (u32 i = 0; i < 16; ++i)
    {
        Transform at;
        at.position =
            Vec3(static_cast<f32>(i % 8) * 6.0f - 21.0f, 1.5f, -2.0f - static_cast<f32>(i / 8) * 6.0f);
        PointLight light{Vec3(1.0f), 20.0f, 10.0f};
        light.contactShadows = true;
        scene.world.create(at, light);
    }
    scene.frame();
    bench.batch(1).unit("frame").run("2k cubes, the sun and 16 point lights with contact shadows, 1920x1080",
                                     [&] { scene.frame(); });
    // The shading pass with and without contact shadows: the difference is the cost of the march.
    const auto shading = [&] {
        f32 sum = 0.0f;
        for (u32 frame = 0; frame < 60; ++frame)
        {
            scene.frame();
            sum += scene.renderer->gpuTimings().shading;
        }
        return sum / 60.0f;
    };
    const f32 with = shading();
    PostProcessSettings post = scene.renderer->postProcessSettings();
    post.contactShadows.enabled = false;
    scene.renderer->setPostProcessSettings(post);
    const f32 without = shading();
    if (scene.renderer->gpuTimings().valid)
    {
        std::printf(
            "render/contact-shadows-1080p: shading %.3f ms with contact shadows, %.3f ms without: the "
            "march %.3f ms on the GPU\n",
            static_cast<double>(with), static_cast<double>(without), static_cast<double>(with - without));
    }
}

ILL_BENCHMARK("render/reflection-probe-capture", 15'000'000.0)
{
    Scene scene;
    scene.addCubes(2'000, 10);
    Transform at;
    at.position = Vec3(0.0f, 2.0f, -10.0f);
    ReflectionProbe probe;
    probe.mode = ReflectionProbeMode::Realtime;
    scene.world.create(at, probe);
    scene.frame();
    bench.batch(1).unit("frame").run("2k cubes, one 128-texel probe captured every frame, 1280x720",
                                     [&] { scene.frame(); });
}

ILL_BENCHMARK("render/10k-instances", 2'000.0)
{
    Scene scene;
    scene.addCubes(10'000, 50);
    bench.batch(10'000).unit("instance").run("full frame, 10k cubes, 50 materials, 1280x720", [&] {
        scene.frame();
    });
}

ILL_BENCHMARK("render/material-shaders", 2'000.0)
{
    Scene scene;
    const std::optional<ShaderAsset> glow = deserializeShader(bench_shaders::glowShader());
    ILL_CHECK(glow.has_value(), "the embedded benchmark shader is invalid");
    // 20 shaders (one source, but each its own pipelines), 50 materials of each.
    std::vector<MaterialHandle> materials;
    for (u32 s = 0; s < 20; ++s)
    {
        const ShaderHandle shader = scene.resources->createShader(*glow, "Benchmark shader");
        ILL_CHECK(shader.index != 0, "cannot create the benchmark shader");
        for (u32 m = 0; m < 50; ++m)
        {
            MaterialDesc material;
            material.shader = shader;
            const f32 hue = static_cast<f32>(s * 50 + m) / 1000.0f;
            material.shaderParameters = {{"glowColor", {hue, 1.0f - hue, 0.5f, 0.0f}},
                                         {"intensity", {0.5f, 0.0f, 0.0f, 0.0f}}};
            materials.push_back(scene.resources->createMaterial(material));
        }
    }
    const MeshHandle cube = scene.resources->createMesh(makeCube(0.5f), "Cube");
    for (u32 i = 0; i < 10'000; ++i)
    {
        Transform t;
        t.position = Vec3(static_cast<f32>(i % 100) - 50.0f, 0.0f, -static_cast<f32>(i / 100));
        scene.world.create(t, RenderMesh{cube, 0, materials[i % materials.size()]});
    }
    scene.frame(); // builds the pipelines
    bench.batch(10'000)
        .unit("instance")
        .run("full frame, 10k cubes, 1,000 materials over 20 shaders, 1280x720", [&] { scene.frame(); });
}

ILL_BENCHMARK("render/decals-1000", 8'000.0)
{
    Scene scene(UVec2(1920, 1080), true);
    RenderResources& resources = *scene.resources;
    const MeshHandle ground = resources.createMesh(makePlane(80.0f), "Ground");
    const MeshHandle wall = resources.createMesh(makeCube(1.0f), "Wall");
    scene.world.create(Transform{}, RenderMesh{ground, 0, MaterialHandle{}});
    for (u32 i = 0; i < 2; ++i)
    {
        Transform t;
        t.position = Vec3(i == 0 ? -12.5f : 12.5f, 4.0f, -10.0f);
        t.scale = Vec3(1.0f, 8.0f, 30.0f);
        scene.world.create(t, RenderMesh{wall, 0, MaterialHandle{}});
    }
    // Four materials of the standard decal shader, every channel, in two sort orders.
    std::vector<MaterialHandle> materials;
    for (u32 m = 0; m < 4; ++m)
    {
        MaterialDesc material;
        material.shader = resources.decalShader();
        const f32 hue = static_cast<f32>(m) / 4.0f;
        material.shaderParameters = {{"baseColorFactor", {hue, 1.0f - hue, 0.5f, 0.8f}},
                                     {"emissiveFactor", {0.2f * hue, 0.1f, 0.0f, 0.0f}},
                                     {"roughnessFactor", {0.3f, 0.0f, 0.0f, 0.0f}}};
        materials.push_back(resources.createMaterial(material));
    }
    for (u32 i = 0; i < 1000; ++i)
    {
        Transform t;
        const bool onWall = i % 5 == 4;
        if (onWall)
        {
            // On the inner faces of the walls.
            const f32 side = (i / 5) % 2 == 0 ? -12.0f : 12.0f;
            t.position =
                Vec3(side, 1.0f + static_cast<f32>((i / 10) % 6) * 1.0f, -static_cast<f32>(i / 60) * 1.5f);
            t.rotation = decalRotation(Vec3(side < 0.0f ? 1.0f : -1.0f, 0.0f, 0.0f));
        }
        else
        {
            t.position =
                Vec3(static_cast<f32>(i % 40) * 0.6f - 12.0f, 0.0f, -static_cast<f32>(i / 40) * 1.0f);
            t.rotation = decalRotation(Vec3(0.0f, 1.0f, 0.0f));
        }
        Decal decal;
        decal.size = Vec3(0.5f);
        decal.sortOrder = static_cast<i32>((i / 4) % 2);
        scene.world.create(t, decal, RenderDecal{materials[i % materials.size()], 0});
    }
    scene.frame(); // builds the pipelines and the decal buffer
    ILL_CHECK(scene.renderer->stats().decals == 1000, "every decal of the benchmark must be visible");
    bench.batch(1000).unit("decal").run("full frame, 1,000 decals of 4 materials in 2 sort orders, 1920x1080",
                                        [&] { scene.frame(); });
    const RenderGpuTimings& timings = scene.renderer->gpuTimings();
    if (timings.valid)
    {
        std::printf("render/decals-1000: decal passes %.3f ms, shading %.3f ms on the GPU\n",
                    static_cast<double>(timings.decals), static_cast<double>(timings.shading));
    }
}

ILL_BENCHMARK("render/10k-lod-spheres", 2'000.0)
{
    Scene scene;
    MeshData sphere = makeSphere(0.5f, 64, 32); // 4096 triangles at full detail
    generateLods(sphere);
    const MeshHandle mesh = scene.resources->createMesh(sphere, "LOD sphere");
    for (u32 i = 0; i < 10'000; ++i)
    {
        Transform t;
        t.position = Vec3(static_cast<f32>(i % 100) - 50.0f, 0.0f, -static_cast<f32>(i / 100));
        scene.world.create(t, RenderMesh{mesh, 0, MaterialHandle{}});
    }
    bench.batch(10'000).unit("instance").run("full frame, 10k spheres with levels of detail, 1280x720", [&] {
        scene.frame();
    });
}

ILL_BENCHMARK("render/100k-particles", 200.0)
{
    Scene scene;
    ParticleWorld particles(scene.world);
    for (u32 i = 0; i < 50; ++i)
    {
        ParticleEmitter emitter;
        emitter.maxParticles = 2000;
        emitter.rate = 0.0f;
        emitter.burst = 2000;
        emitter.speedMin = 0.5f;
        emitter.speedMax = 2.0f;
        emitter.lifetimeMin = 1000.0f;
        emitter.lifetimeMax = 1000.0f;
        emitter.sizeStart = 0.2f;
        emitter.sizeEnd = 0.2f;
        emitter.colorStart = Vec4(2.0f, 1.0f, 0.5f, 0.5f);
        emitter.colorEnd = emitter.colorStart;
        emitter.blend = i % 2 == 0 ? ParticleBlend::Additive : ParticleBlend::Alpha; // half are sorted
        emitter.seed = i + 1;
        Transform at;
        at.position = Vec3(static_cast<f32>(i % 10) * 4.0f - 20.0f, 2.0f, -static_cast<f32>(i / 10) * 4.0f);
        scene.world.create(at, emitter);
    }
    particles.update(0.5f, &scene.jobs);
    bench.batch(100'000).unit("particle").run("full frame, 100k particles in 50 emitters, 1280x720", [&] {
        scene.frame();
    });
}

ILL_BENCHMARK("render/1m-gpu-particles", 10.0)
{
    Scene scene;
    ParticleWorld particles(scene.world);
    for (u32 i = 0; i < 16; ++i)
    {
        ParticleEmitter emitter;
        emitter.simulation = ParticleSimulation::Gpu;
        emitter.maxParticles = 65536;
        emitter.rate = 65536.0f; // a full emitter after the first second, refilled as particles die
        emitter.lifetimeMin = 2.0f;
        emitter.lifetimeMax = 4.0f;
        emitter.speedMin = 0.5f;
        emitter.speedMax = 2.0f;
        emitter.gravityFactor = 0.2f;
        emitter.sizeStart = 0.05f;
        emitter.sizeEnd = 0.02f;
        emitter.colorStart = Vec4(2.0f, 1.0f, 0.5f, 1.0f);
        emitter.colorEnd = Vec4(0.5f, 0.2f, 0.1f, 0.0f);
        emitter.seed = i + 1;
        Transform at;
        at.position = Vec3(static_cast<f32>(i % 4) * 8.0f - 12.0f, 2.0f, -static_cast<f32>(i / 4) * 8.0f);
        scene.world.create(at, emitter);
    }
    for (int i = 0; i < 90; ++i)
    {
        particles.update(1.0f / 60.0f);
        scene.frame();
    }
    bench.batch(1'048'576)
        .unit("particle")
        .run("full frame, 16 GPU emitters of 65536 particles, 1280x720", [&] {
            particles.update(1.0f / 60.0f);
            scene.frame();
        });
}

namespace
{

// 2k cubes from 8 m to 50 m away seen through a 60 mm f/1.4 focused at 12 m, with a hexagonal-bokeh
// DepthOfField: most pixels blur in the near or the far field.
void depthOfFieldScene(Scene& scene)
{
    scene.addCubes(2'000, 10);
    scene.view.lens =
        ThinLens{.focalLength = 0.06f, .fStop = 1.4f, .focusDistance = 12.0f, .sensorHeight = 0.024f};
    DepthOfField dof;
    dof.bladeCount = 6;
    scene.world.create(dof);
    scene.frame(); // creates the depth of field's textures
}

void reportDepthOfField(Scene& scene, const char* name)
{
    const RenderGpuTimings& timings = scene.renderer->gpuTimings();
    if (timings.valid)
    {
        std::printf("%s: depth of field %.3f ms, post %.3f ms on the GPU\n", name,
                    static_cast<double>(timings.depthOfField), static_cast<double>(timings.post));
    }
}

} // namespace

// ADR 0067 targets on the RTX 4070 SUPER at High: 0.45 ms of depth of field at 1920x1080, 1.5 ms at
// 3840x2160 (printed from the GPU timers; measured 0.41 ms and 1.6 ms). The budgets are for the whole frame
// (measured 1.2 ms and 3.2 ms).
ILL_BENCHMARK("render/depth-of-field-1080p", 8'000'000.0)
{
    Scene scene(UVec2(1920, 1080), true);
    depthOfFieldScene(scene);
    ILL_CHECK(scene.renderer->stats().cinematicPasses > 0, "the benchmark must draw its depth of field");
    bench.batch(1).unit("frame").run("full frame with depth of field (High), 2k cubes, 1920x1080",
                                     [&] { scene.frame(); });
    reportDepthOfField(scene, "render/depth-of-field-1080p");
}

ILL_BENCHMARK("render/depth-of-field-4k", 20'000'000.0)
{
    Scene scene(UVec2(3840, 2160), true);
    depthOfFieldScene(scene);
    ILL_CHECK(scene.renderer->stats().cinematicPasses > 0, "the benchmark must draw its depth of field");
    bench.batch(1).unit("frame").run("full frame with depth of field (High), 2k cubes, 3840x2160",
                                     [&] { scene.frame(); });
    reportDepthOfField(scene, "render/depth-of-field-4k");
}

namespace
{

// 2k cubes seen by a camera that turns 0.02 radians every frame, back and forth, with a MotionBlur: every
// pixel blurs (the default 180 degree shutter).
void motionBlurScene(Scene& scene)
{
    scene.addCubes(2'000, 10);
    scene.world.create(MotionBlur{});
    scene.frame(); // the first frame has no previous camera
}

void turn(Scene& scene, u64 frame)
{
    const f32 angle = frame % 2 == 0 ? 0.02f : -0.02f;
    scene.view.view = glm::rotate(Mat4(1.0f), angle, Vec3(0.0f, 1.0f, 0.0f)) * scene.view.view;
}

void reportMotionBlur(Scene& scene, const char* name)
{
    const RenderGpuTimings& timings = scene.renderer->gpuTimings();
    if (timings.valid)
    {
        std::printf("%s: motion blur %.3f ms, post %.3f ms on the GPU\n", name,
                    static_cast<double>(timings.motionBlur), static_cast<double>(timings.post));
    }
}

} // namespace

// ADR 0067 targets on the RTX 4070 SUPER at High: 0.25 ms of motion blur at 1920x1080, 0.9 ms at 3840x2160
// (printed from the GPU timers; measured 0.20 ms and 0.81 ms). The budgets are for the whole frame (measured
// 1.1 ms and 2.5 ms).
ILL_BENCHMARK("render/motion-blur-1080p", 8'000'000.0)
{
    Scene scene(UVec2(1920, 1080), true);
    motionBlurScene(scene);
    u64 frame = 0;
    turn(scene, frame++);
    scene.frame();
    ILL_CHECK(scene.renderer->stats().cinematicPasses > 0, "the benchmark must draw its motion blur");
    bench.batch(1).unit("frame").run("full frame with motion blur (High), 2k cubes, 1920x1080", [&] {
        turn(scene, frame++);
        scene.frame();
    });
    reportMotionBlur(scene, "render/motion-blur-1080p");
}

ILL_BENCHMARK("render/motion-blur-4k", 20'000'000.0)
{
    Scene scene(UVec2(3840, 2160), true);
    motionBlurScene(scene);
    u64 frame = 0;
    turn(scene, frame++);
    scene.frame();
    ILL_CHECK(scene.renderer->stats().cinematicPasses > 0, "the benchmark must draw its motion blur");
    bench.batch(1).unit("frame").run("full frame with motion blur (High), 2k cubes, 3840x2160", [&] {
        turn(scene, frame++);
        scene.frame();
    });
    reportMotionBlur(scene, "render/motion-blur-4k");
}

namespace
{

// 2k cubes, a bright emissive sun off centre and a PostEffects with lens flares and a 512x512 lens dirt
// texture (made by code, as a RenderLensDirt). Returns the GPU post time in milliseconds without the flares
// and the dirt, measured first.
f32 lensFlareScene(Scene& scene)
{
    scene.addCubes(2'000, 10);
    MaterialDesc sun;
    sun.parameters.baseColorFactor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
    sun.parameters.emissiveFactor = Vec3(40.0f, 36.0f, 30.0f);
    Transform transform;
    transform.position = Vec3(-12.0f, 14.0f, -10.0f);
    transform.scale = Vec3(1.5f);
    scene.world.create(transform, RenderMesh{scene.resources->createMesh(makeSphere(1.0f), "Sun"), 0,
                                             scene.resources->createMaterial(sun)});
    Image dirt;
    dirt.mips.push_back({512, 512, 0, 512u * 512u * 4u});
    dirt.data.resize(dirt.mips[0].size);
    for (usize i = 0; i < dirt.data.size(); ++i)
    {
        dirt.data[i] = std::byte{static_cast<u8>((i * 2654435761u) >> 24)};
    }
    const Entity entity = scene.world.create(
        PostEffects{}, RenderLensDirt{scene.resources->createTexture(dirt, "Lens dirt"), 0});
    f32 plain = 0.0f;
    for (u32 i = 0; i < 16; ++i)
    {
        scene.frame();
        plain += scene.renderer->gpuTimings().post / 16.0f;
    }
    PostEffects& effects = scene.world.get<PostEffects>(entity);
    effects.lensDirtIntensity = 0.5f;
    effects.flareIntensity = 1.0f;
    scene.frame(); // creates the flares' texture
    return plain;
}

void reportLensFlares(Scene& scene, const char* name, f32 plain)
{
    const RenderGpuTimings& timings = scene.renderer->gpuTimings();
    if (timings.valid)
    {
        std::printf("%s: post %.3f ms with flares and dirt, %.3f ms without, on the GPU\n", name,
                    static_cast<double>(timings.post), static_cast<double>(plain));
    }
}

} // namespace

// ADR 0067 target on the RTX 4070 SUPER: 0.08 ms of flares and dirt at 1920x1080 (0.15 ms at 3840x2160),
// the difference of the printed post times. The budget is for the whole frame.
ILL_BENCHMARK("render/lens-flares-1080p", 8'000'000.0)
{
    Scene scene(UVec2(1920, 1080), true);
    const f32 plain = lensFlareScene(scene);
    ILL_CHECK(scene.renderer->stats().cinematicPasses > 0, "the benchmark must draw its lens flares");
    bench.batch(1).unit("frame").run("full frame with lens flares and dirt (High), 2k cubes, 1920x1080",
                                     [&] { scene.frame(); });
    reportLensFlares(scene, "render/lens-flares-1080p", plain);
}
