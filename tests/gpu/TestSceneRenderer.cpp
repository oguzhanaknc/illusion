#include <illusion/assets/Environment.hpp>
#include <illusion/assets/Image.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/assets/Model.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Wind.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/particles/ParticleComponents.hpp>
#include <illusion/particles/ParticleWorld.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <doctest/doctest.h>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <numbers>
#include <thread>

using namespace illusion;

namespace
{

constexpr u32 kSize = 64;

struct Rgb
{
    int r;
    int g;
    int b;
};

/// Renders @p world from a camera at (0, 0, 5) looking down -z into a 64x64 RGBA8 target and reads it back.
/// Level-of-detail settings of the test view (RenderView fields of the same names). Fades are off unless a
/// test asks for them, so every frame shows the level chosen for it.
struct LodOptions
{
    f32 lodPixelError = 1.0f;
    f32 lodFadeSeconds = 0.0f;
    f32 deltaSeconds = 1.0f / 60.0f;
    Vec3 camera{0.0f, 0.0f, 5.0f};
    f32 yaw = 0.0f;
    f32 fovY = Camera{}.fovY;
};

std::vector<u8> renderScene(RenderDevice& device, SceneRenderer& renderer, World& world, JobSystem* jobs,
                            const LodOptions& lod = {})
{
    nvrhi::IDevice* gpu = device.device();
    nvrhi::TextureDesc targetDesc;
    targetDesc.width = kSize;
    targetDesc.height = kSize;
    targetDesc.format = nvrhi::Format::RGBA8_UNORM;
    targetDesc.isRenderTarget = true;
    targetDesc.debugName = "Scene test target";
    targetDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
    nvrhi::TextureHandle target = gpu->createTexture(targetDesc);
    nvrhi::TextureDesc readbackDesc = targetDesc;
    readbackDesc.isRenderTarget = false;
    nvrhi::StagingTextureHandle readback =
        gpu->createStagingTexture(readbackDesc, nvrhi::CpuAccessMode::Read);

    Transform cameraTransform;
    cameraTransform.position = lod.camera;
    cameraTransform.rotation = glm::angleAxis(lod.yaw, Vec3(0.0f, 1.0f, 0.0f));
    Camera camera;
    camera.fovY = lod.fovY;
    RenderView view = RenderView::fromCamera(cameraTransform, camera, 1.0f);
    view.lodPixelError = lod.lodPixelError;
    view.lodFadeSeconds = lod.lodFadeSeconds;
    view.deltaSeconds = lod.deltaSeconds;

    nvrhi::CommandListHandle commands = gpu->createCommandList();
    commands->open();
    renderer.render(commands, target, world, view, jobs);
    commands->copyTexture(readback, nvrhi::TextureSlice(), target, nvrhi::TextureSlice());
    commands->close();
    gpu->executeCommandList(commands);
    gpu->waitForIdle();

    size_t rowPitch = 0;
    const auto* bytes = static_cast<const u8*>(
        gpu->mapStagingTexture(readback, nvrhi::TextureSlice(), nvrhi::CpuAccessMode::Read, &rowPitch));
    std::vector<u8> pixels(static_cast<usize>(kSize) * kSize * 4);
    for (u32 y = 0; y < kSize; ++y)
    {
        std::memcpy(pixels.data() + static_cast<usize>(y) * kSize * 4, bytes + y * rowPitch, kSize * 4);
    }
    gpu->unmapStagingTexture(readback);
    return pixels;
}

Rgb pixelAt(const std::vector<u8>& pixels, u32 x, u32 y)
{
    const u8* p = pixels.data() + (static_cast<usize>(y) * kSize + x) * 4;
    return Rgb{p[0], p[1], p[2]};
}

RenderDeviceDesc headless()
{
    RenderDeviceDesc desc;
    desc.headless = true;
    desc.validation = ValidationMode::Enabled;
    return desc;
}

} // namespace

TEST_CASE("the scene renderer lights, culls and instances meshes")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc;
        desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
        desc.clearColor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        desc.ambient = Vec3(0.0f);
        desc.post.bloom.enabled = false; // exact clear-colour checks below
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        const MeshHandle sphere = resources.createMesh(makeSphere(1.0f, 32, 16), "Sphere");
        MaterialDesc red;
        red.parameters.baseColorFactor = Vec4(1.0f, 0.0f, 0.0f, 1.0f);
        red.parameters.metallicFactor = 0.0f;
        red.parameters.roughnessFactor = 0.6f;
        const MaterialHandle redMaterial = resources.createMaterial(red);

        World world;
        world.create(Transform{}, RenderMesh{sphere, 0, redMaterial});
        Transform behind;
        behind.position = Vec3(10.0f, 0.0f, 20.0f); // behind the camera, off the light's path (no shadow)
        world.create(behind, RenderMesh{sphere, 0, redMaterial});
        world.create(Transform{}, DirectionalLight{Vec3(1.0f), 3.0f}); // shines along -z, towards the sphere

        JobSystem jobs(JobSystemDesc{2, 256});
        const std::vector<u8> pixels = renderScene(*device, *renderer, world, &jobs);
        CHECK(renderer->stats().candidates == 2);
        CHECK(renderer->stats().visible == 1);
        CHECK(renderer->stats().drawCalls == 4); // 2 culling phases x (depth prepass + shading)

        // Red diffuse plus a neutral (white) specular highlight: the light comes from the camera's
        // direction, so at the center GGX gives ~0.074 linear specular, ~79/255 after ACES and sRGB.
        const Rgb center = pixelAt(pixels, 32, 32);
        CHECK(center.r > 200);
        CHECK(center.r > center.g + 100);
        CHECK(std::abs(center.g - center.b) <= 2);
        const Rgb rim = pixelAt(pixels, 32, 23); // near the top edge: little specular, darker diffuse
        CHECK(rim.r > 20);
        CHECK(rim.r < center.r);
        CHECK(rim.g < 20);
        const Rgb corner = pixelAt(pixels, 1, 1);
        CHECK(corner.r == 0);
        CHECK(corner.g == 0);

        // Three more spheres with the same mesh and material are drawn with one instanced call.
        for (const f32 x : {-2.5f, 2.5f, 0.0f})
        {
            Transform t;
            t.position = Vec3(x, x == 0.0f ? 2.5f : 0.0f, -2.0f);
            world.create(t, RenderMesh{sphere, 0, redMaterial});
        }
        renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().visible == 4);
        CHECK(renderer->stats().drawCalls == 4); // one indirect draw per phase and pass
        CHECK(renderer->stats().triangles == 4ull * resources.submeshCount(sphere) * 32 * 16 * 2);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("meshes draw the coarsest level of detail within the pixel error, in every pass")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc;
        desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
        desc.clearColor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        desc.post.bloom.enabled = false;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        MeshData sphereData = makeSphere(1.0f, 64, 32);
        generateLods(sphereData);
        const Submesh& levels = sphereData.submeshes[0];
        REQUIRE(levels.lodCount == kMaxSubmeshLods);
        const MeshHandle sphere = resources.createMesh(sphereData, "Sphere");

        World world;
        const Entity ball = world.create(Transform{}, RenderMesh{sphere, 0, MaterialHandle{}});
        Transform sun; // from the camera's side, so the sphere also casts into the shadow cascades
        sun.rotation = glm::angleAxis(-0.3f, Vec3(1.0f, 0.0f, 0.0f));
        world.create(sun, DirectionalLight{Vec3(1.0f), 3.0f});
        Transform floor;
        floor.position = Vec3(0.0f, -1.5f, 0.0f);
        world.create(floor,
                     RenderMesh{resources.createMesh(makePlane(20.0f, 1), "Floor"), 0, MaterialHandle{}});

        // Full detail when levels of detail are off.
        const std::vector<u8> full = renderScene(*device, *renderer, world, nullptr, {.lodPixelError = 0.0f});
        CHECK(renderer->stats().lodInstances[0] == 2);
        const u64 fullTriangles = renderer->stats().triangles;
        CHECK(fullTriangles >= levels.indexCount / 3);

        // At 4 m in a 64 pixel target the sphere is small: a coarser level is within one pixel.
        const std::vector<u8> reduced =
            renderScene(*device, *renderer, world, nullptr, {.lodPixelError = 1.0f});
        CHECK(renderer->stats().lodInstances[0] == 1); // the floor has no levels
        CHECK(renderer->stats().lodInstances[1] + renderer->stats().lodInstances[2] +
                  renderer->stats().lodInstances[3] ==
              1);
        CHECK(renderer->stats().triangles < fullTriangles);
        CHECK(renderer->stats().shadowCasters >= 1);
        // The coarser sphere looks the same, within a pixel along its outline.
        u32 different = 0;
        for (u32 y = 0; y < kSize; ++y)
        {
            for (u32 x = 0; x < kSize; ++x)
            {
                const Rgb a = pixelAt(full, x, y);
                const Rgb b = pixelAt(reduced, x, y);
                different += std::abs(a.r - b.r) + std::abs(a.g - b.g) + std::abs(a.b - b.b) > 24 ? 1u : 0u;
            }
        }
        CHECK(different <= kSize * 2);

        // A huge allowance draws the coarsest level; a tiny one keeps full detail.
        renderScene(*device, *renderer, world, nullptr, {.lodPixelError = 1.0e6f});
        CHECK(renderer->stats().lodInstances[kMaxSubmeshLods] == 1);
        CHECK(renderer->stats().triangles ==
              levels.lods[kMaxSubmeshLods - 1].indexCount / 3 + 2); // + the floor's two triangles
        renderScene(*device, *renderer, world, nullptr, {.lodPixelError = 1.0e-6f});
        CHECK(renderer->stats().lodInstances[0] == 2);
        CHECK(renderer->stats().triangles == fullTriangles);

        // A renderer's bias multiplies the allowance: a large one draws coarser levels, 0 full detail.
        world.get<RenderMesh>(ball).lodBias = 1.0e12f;
        renderScene(*device, *renderer, world, nullptr, {.lodPixelError = 1.0e-6f});
        CHECK(renderer->stats().lodInstances[kMaxSubmeshLods] == 1);
        world.get<RenderMesh>(ball).lodBias = 0.0f;
        renderScene(*device, *renderer, world, nullptr, {.lodPixelError = 1.0e6f});
        CHECK(renderer->stats().lodInstances[0] == 2);
        CHECK(renderer->stats().triangles == fullTriangles);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("an instance changing its level of detail cross-fades with complementary dithering, without holes")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc;
        desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
        desc.clearColor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        desc.post.bloom.enabled = false;
        desc.post.temporalAntiAliasing.enabled = false; // compare single frames
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        MeshData sphereData = makeSphere(1.0f, 64, 32);
        generateLods(sphereData);
        REQUIRE(sphereData.submeshes[0].lodCount == kMaxSubmeshLods);
        World world;
        world.create(Transform{},
                     RenderMesh{resources.createMesh(sphereData, "Sphere"), 0, MaterialHandle{}});
        Transform sun; // casts the sphere's shadow, so cross-fading casters are drawn too
        sun.rotation = glm::angleAxis(-0.3f, Vec3(1.0f, 0.0f, 0.0f));
        world.create(sun, DirectionalLight{Vec3(1.0f), 3.0f});

        // Pixels the sphere covers (anything brighter than the black background).
        const auto covered = [](const std::vector<u8>& pixels) {
            u32 count = 0;
            for (u32 y = 0; y < kSize; ++y)
            {
                for (u32 x = 0; x < kSize; ++x)
                {
                    const Rgb p = pixelAt(pixels, x, y);
                    count += p.r + p.g + p.b > 0 ? 1u : 0u;
                }
            }
            return count;
        };
        const LodOptions fine{.lodPixelError = 1.0e-6f, .lodFadeSeconds = 1.0f, .deltaSeconds = 0.25f};
        const LodOptions coarse{.lodPixelError = 1.0e6f, .lodFadeSeconds = 1.0f, .deltaSeconds = 0.25f};

        const u32 fullCoverage = covered(renderScene(*device, *renderer, world, nullptr, fine));
        CHECK(renderer->stats().lodFades == 0);
        CHECK(renderer->stats().lodInstances[0] == 1);

        // Switching to the coarsest level fades over four 0.25 s frames: both levels are drawn, dithered so
        // that together they cover the sphere's whole outline.
        for (u32 frame = 1; frame <= 3; ++frame)
        {
            const std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr, coarse);
            CAPTURE(frame);
            CHECK(renderer->stats().lodFades == 1);
            CHECK(renderer->stats().lodInstances[0] == 1);
            CHECK(renderer->stats().lodInstances[kMaxSubmeshLods] == 1);
            CHECK(covered(pixels) + kSize / 2 >= fullCoverage); // no holes; the outlines differ slightly
            const Rgb center = pixelAt(pixels, kSize / 2, kSize / 2);
            CHECK(center.r + center.g + center.b > 0);
        }
        renderScene(*device, *renderer, world, nullptr, coarse);
        CHECK(renderer->stats().lodFades == 0);
        CHECK(renderer->stats().lodInstances[0] == 0);
        CHECK(renderer->stats().lodInstances[kMaxSubmeshLods] == 1);

        // Going back mid-fade reverses the fade instead of restarting it.
        renderScene(*device, *renderer, world, nullptr, fine); // fade 0.25 towards full detail
        CHECK(renderer->stats().lodFades == 1);
        renderScene(*device, *renderer, world, nullptr, coarse); // back: 0.75 + 0.25 = done
        CHECK(renderer->stats().lodFades == 0);
        CHECK(renderer->stats().lodInstances[kMaxSubmeshLods] == 1);

        // Without a fade time the level switches at once.
        renderScene(*device, *renderer, world, nullptr, {.lodPixelError = 1.0e-6f});
        CHECK(renderer->stats().lodFades == 0);
        CHECK(renderer->stats().lodInstances[0] == 1);
        CHECK(renderer->stats().lodInstances[kMaxSubmeshLods] == 0);

        // The level-of-detail debug view colours full detail green and the coarsest level red.
        renderer->setDebugView(RenderDebugView::LevelOfDetail);
        Rgb center = pixelAt(renderScene(*device, *renderer, world, nullptr, {.lodPixelError = 1.0e-6f}),
                             kSize / 2, kSize / 2);
        CHECK(center.g > center.r + 50);
        center = pixelAt(renderScene(*device, *renderer, world, nullptr, {.lodPixelError = 1.0e6f}),
                         kSize / 2, kSize / 2);
        CHECK(center.r > center.g + 50);

        // Halfway through a fade, about half of the sphere's pixels come from each level.
        renderScene(*device, *renderer, world, nullptr, {.lodPixelError = 1.0e-6f});
        const std::vector<u8> half =
            renderScene(*device, *renderer, world, nullptr,
                        {.lodPixelError = 1.0e6f, .lodFadeSeconds = 1.0f, .deltaSeconds = 0.5f});
        u32 fullDetail = 0;
        u32 coarsest = 0;
        for (u32 y = 0; y < kSize; ++y)
        {
            for (u32 x = 0; x < kSize; ++x)
            {
                const Rgb p = pixelAt(half, x, y);
                fullDetail += p.g > p.r + 50 ? 1u : 0u;
                coarsest += p.r > p.g + 50 ? 1u : 0u;
            }
        }
        CHECK(fullDetail > fullCoverage / 4);
        CHECK(coarsest > fullCoverage / 4);
        CHECK(fullDetail + coarsest + kSize >= fullCoverage);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("one-sided surfaces are visible from the front only")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc;
        desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
        desc.clearColor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        desc.ambient = Vec3(1.0f); // unlit check: ambient makes any visible surface bright
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);
        const MeshHandle plane = resources.createMesh(makePlane(4.0f), "Plane");

        World world;
        Transform facing; // rotate +y (the plane normal) to +z, towards the camera
        facing.rotation = glm::angleAxis(std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        const Entity entity = world.create(facing, RenderMesh{plane, 0, MaterialHandle{}});
        CHECK(pixelAt(renderScene(*device, *renderer, world, nullptr), 32, 32).r > 100);

        world.get<Transform>(entity).rotation =
            glm::angleAxis(-std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f)); // normal now faces away
        CHECK(pixelAt(renderScene(*device, *renderer, world, nullptr), 32, 32).r == 0);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("background pipelines can be turned on and off between frames")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc;
        desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
        desc.clearColor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        desc.ambient = Vec3(1.0f);
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);
        World world;
        Transform facing;
        facing.rotation = glm::angleAxis(std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        world.create(facing, RenderMesh{resources.createMesh(makePlane(4.0f), "Plane"), 0, MaterialHandle{}});

        renderer->setBackgroundPipelines(true);
        CHECK(pixelAt(renderScene(*device, *renderer, world, nullptr), 32, 32).r == 0);
        CHECK(renderer->buildingPipelines());

        // Off again: the next frame builds what it draws and shows the plane.
        renderer->setBackgroundPipelines(false);
        CHECK_FALSE(renderer->buildingPipelines());
        CHECK(pixelAt(renderScene(*device, *renderer, world, nullptr), 32, 32).r > 100);
        CHECK(renderer->stats().visible == 1);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE(
    "background pipelines draw a surface only once its pipelines are built, and no frame waits for them")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc;
        desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
        desc.clearColor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        desc.ambient = Vec3(1.0f);
        desc.backgroundPipelines = true;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);
        World world;
        Transform facing;
        facing.rotation = glm::angleAxis(std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        world.create(facing, RenderMesh{resources.createMesh(makePlane(4.0f), "Plane"), 0, MaterialHandle{}});

        // The only worker is busy, so the pipelines cannot be built: the frame still ends, without the plane.
        JobSystem jobs(JobSystemDesc{1, 256, 1});
        std::atomic<bool> started{false};
        std::atomic<bool> release{false};
        JobCounter gate;
        jobs.submit(
            [&] {
                started.store(true, std::memory_order_release);
                while (!release.load(std::memory_order_acquire))
                {
                    std::this_thread::yield();
                }
            },
            &gate);
        while (!started.load(std::memory_order_acquire))
        {
            std::this_thread::yield();
        }
        CHECK(pixelAt(renderScene(*device, *renderer, world, &jobs), 32, 32).r == 0);
        CHECK(renderer->stats().visible == 0);
        CHECK(renderer->buildingPipelines());
        CHECK(pixelAt(renderScene(*device, *renderer, world, &jobs), 32, 32).r == 0);

        release.store(true, std::memory_order_release);
        jobs.wait(gate);
        u32 frames = 0;
        int lit = 0;
        while (lit <= 100 && frames < 10000)
        {
            lit = pixelAt(renderScene(*device, *renderer, world, &jobs), 32, 32).r;
            ++frames;
        }
        CHECK(lit > 100);
        CHECK(renderer->stats().pipelinesBuilt > 0);
        CHECK_FALSE(renderer->buildingPipelines());
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("disabled entities and their children are not drawn")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc;
        desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
        desc.clearColor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        desc.ambient = Vec3(1.0f);
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);
        const MeshHandle sphere = resources.createMesh(makeSphere(1.0f, 16, 8), "Sphere");

        World world;
        HierarchyIndex hierarchy;
        const Entity parent = world.create(Transform{}, RenderMesh{sphere, 0, MaterialHandle{}});
        const Entity child = world.create(Transform{}, RenderMesh{sphere, 0, MaterialHandle{}});
        REQUIRE(setParent(world, child, parent));
        updateTransformHierarchy(world, hierarchy);
        CHECK(pixelAt(renderScene(*device, *renderer, world, nullptr), 32, 32).r > 100);
        CHECK(renderer->stats().candidates == 2);

        setEnabled(world, parent, false);
        updateTransformHierarchy(world, hierarchy);
        CHECK(pixelAt(renderScene(*device, *renderer, world, nullptr), 32, 32).r == 0);
        CHECK(renderer->stats().candidates == 0);
        CHECK(renderer->stats().visible == 0);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("uploading a model skips meshes without triangles")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        // Regression: a glTF primitive with fewer than three indices leaves a mesh with vertices but no
        // indices, which used to reach createMesh() and abort.
        ModelData model;
        MeshData degenerate;
        degenerate.vertices.resize(2);
        degenerate.submeshes.push_back(Submesh{});
        model.meshes.push_back(degenerate);
        model.meshes.push_back(makeCube());
        const ModelHandles handles = resources.uploadModel(model);
        REQUIRE(handles.meshes.size() == 2);
        CHECK(handles.meshes[0].index == 0);
        CHECK(resources.submeshCount(handles.meshes[0]) == 0);
        CHECK(resources.submeshCount(handles.meshes[1]) == 1);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

namespace
{

// Equirectangular RGBA32F environment with radiance given per direction.
template <class Radiance>
Image makeEnvironment(u32 width, Radiance radiance)
{
    Image image = makeSolidImage(width, width / 2, Vec4(0.0f), ImageFormat::RGBA32F);
    auto* pixels = reinterpret_cast<f32*>(image.data.data());
    for (u32 y = 0; y < width / 2; ++y)
    {
        for (u32 x = 0; x < width; ++x)
        {
            const Vec3 d =
                equirectDirection(Vec2((static_cast<f32>(x) + 0.5f) / static_cast<f32>(width),
                                       (static_cast<f32>(y) + 0.5f) / static_cast<f32>(width / 2)));
            const Vec3 value = radiance(d);
            std::memcpy(pixels + (static_cast<usize>(y) * width + x) * 4, &value.x, 12);
        }
    }
    return image;
}

EnvironmentDesc smallEnvironment()
{
    EnvironmentDesc desc;
    desc.cubeSize = 32;
    desc.specularSize = 16;
    desc.sampleCount = 64;
    return desc;
}

SceneRendererDesc unormTarget()
{
    SceneRendererDesc desc;
    desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
    desc.clearColor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
    return desc;
}

} // namespace

TEST_CASE("a uniform environment neither adds nor loses energy (white furnace)")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        auto renderer = SceneRenderer::create(*device, resources, unormTarget());
        REQUIRE(renderer != nullptr);
        const EnvironmentHandle environment = resources.createEnvironment(
            makeEnvironment(64, [](Vec3) { return Vec3(1.0f); }), smallEnvironment());
        CHECK(resources.environmentCount() == 1);
        // Degenerate settings still produce a usable environment.
        EnvironmentDesc tiny;
        tiny.cubeSize = 0;
        tiny.specularSize = 3;
        tiny.sampleCount = 0;
        const EnvironmentHandle degenerate =
            resources.createEnvironment(makeSolidImage(1, 1, Vec4(1.0f), ImageFormat::RGBA8), tiny);
        CHECK(resources.environmentCount() == 2);
        CHECK(resources.irradiance(degenerate).evaluate(Vec3(0, 0, -1)).r > 0.0f); // a 1x1 image is coarse
        CHECK(resources.irradiance(EnvironmentHandle{}).evaluate(Vec3(0, 0, 1)).r == 0.0f);
        CHECK(resources.irradiance(environment).evaluate(Vec3(0, 1, 0)).r ==
              doctest::Approx(std::numbers::pi).epsilon(0.02));
        const MeshHandle sphere = resources.createMesh(makeSphere(1.5f, 48, 24), "Sphere");

        World world;
        world.create(Transform{}, SkyLight{}, RenderSky{environment});
        const Entity entity = world.create(Transform{}, RenderMesh{sphere, 0, MaterialHandle{}});

        // White surfaces in a uniform environment of radiance 1 reflect radiance 1 at every angle, the
        // same as the background: ACES(1) = 0.804 -> sRGB 231.
        struct Case
        {
            f32 metallic;
            f32 roughness;
        };
        for (const Case c : {Case{1.0f, 0.2f}, Case{1.0f, 0.7f}, Case{0.0f, 0.5f}, Case{0.0f, 1.0f}})
        {
            CAPTURE(c.metallic);
            CAPTURE(c.roughness);
            MaterialDesc material;
            material.parameters.metallicFactor = c.metallic;
            material.parameters.roughnessFactor = c.roughness;
            world.get<RenderMesh>(entity).material = resources.createMaterial(material);
            const std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
            const Rgb background = pixelAt(pixels, 1, 1);
            CHECK(std::abs(background.r - 231) <= 2);
            for (const u32 x : {32u, 40u, 23u})
            {
                CAPTURE(x);
                const Rgb surface = pixelAt(pixels, x, 32);
                CHECK(std::abs(surface.r - background.r) <= 12);
                CHECK(std::abs(surface.g - surface.b) <= 2);
            }
        }
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("the environment background and lighting follow the SkyLight orientation")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = unormTarget();
        desc.post.bloom.enabled = false; // exact clear-colour check at the end
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);
        // Red towards -x (west), blue towards +x (east).
        const EnvironmentHandle environment = resources.createEnvironment(
            makeEnvironment(
                64, [](Vec3 d) { return d.x < 0.0f ? Vec3(1.0f, 0.0f, 0.0f) : Vec3(0.0f, 0.0f, 1.0f); }),
            smallEnvironment());
        World world;
        const Entity sky = world.create(Transform{}, SkyLight{}, RenderSky{environment});

        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, 2, 32).r > 150);
        CHECK(pixelAt(pixels, 2, 32).b < 50);
        CHECK(pixelAt(pixels, 61, 32).b > 150);
        CHECK(pixelAt(pixels, 61, 32).r < 50);

        // Turning the environment half way round swaps the sides.
        world.get<Transform>(sky).rotation = glm::angleAxis(std::numbers::pi_v<f32>, Vec3(0.0f, 1.0f, 0.0f));
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, 2, 32).b > 150);
        CHECK(pixelAt(pixels, 61, 32).r > 150);

        // A rough white sphere is lit red on the side facing the red half (here +x after the rotation).
        MaterialDesc white;
        white.parameters.metallicFactor = 0.0f;
        world.create(Transform{}, RenderMesh{resources.createMesh(makeSphere(1.5f, 48, 24), "Sphere"), 0,
                                             resources.createMaterial(white)});
        world.get<SkyLight>(sky).background = false;
        pixels = renderScene(*device, *renderer, world, nullptr);
        const Rgb left = pixelAt(pixels, 20, 32);
        const Rgb right = pixelAt(pixels, 44, 32);
        CHECK(right.r > right.b + 40);
        CHECK(left.b > left.r + 40);
        CHECK(pixelAt(pixels, 1, 1).r == 0); // background disabled: clear colour
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("shadow casters narrower than a texel of a shadow map are not drawn into it")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = unormTarget();
        desc.shadows.resolution = 512;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(40.0f, 1), "Ground"), 0, MaterialHandle{}});
        Transform sun;
        sun.rotation = glm::angleAxis(-std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        world.create(sun, DirectionalLight{Vec3(1.0f), 3.0f});
        (void)renderScene(*device, *renderer, world, nullptr);
        const u32 groundOnly = renderer->stats().shadowCasters;
        CHECK(groundOnly >= 1);

        // A 1 mm pebble is far below a texel of every cascade; a 1 m crate is not.
        Transform pebble;
        pebble.position = Vec3(0.0f, -0.9f, 0.0f);
        world.create(pebble,
                     RenderMesh{resources.createMesh(makePlane(0.001f, 1), "Pebble"), 0, MaterialHandle{}});
        (void)renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().shadowCasters == groundOnly);
        Transform crate;
        crate.position = Vec3(0.0f, -0.5f, 0.0f);
        world.create(crate,
                     RenderMesh{resources.createMesh(makePlane(1.0f, 1), "Crate"), 0, MaterialHandle{}});
        (void)renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().shadowCasters > groundOnly);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("a directional light casts soft shadows from casters outside the view")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = unormTarget();
        desc.ambient = Vec3(0.05f);
        desc.shadows.resolution = 512;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(40.0f, 1), "Ground"), 0, MaterialHandle{}});
        // A 2 m wide roof high above the view: invisible, but it shades the ground for x in [-1, 1].
        Transform roof;
        roof.position = Vec3(0.0f, 10.0f, 0.0f);
        world.create(roof, RenderMesh{resources.createMesh(makePlane(2.0f, 1), "Roof"), 0, MaterialHandle{}});
        Transform sun; // pointing straight down
        sun.rotation = glm::angleAxis(-std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        const Entity light = world.create(sun, DirectionalLight{Vec3(1.0f), 3.0f});

        // Ground points (0, -1, 0), (0.7, -1, 0) (0.3 m inside the shadow edge) and (1.8, -1, 0) seen
        // from the test camera.
        constexpr u32 kShadowX = 32;
        constexpr u32 kNearEdgeX = 40;
        constexpr u32 kLitX = 54;
        constexpr u32 kGroundY = 43;
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().visible == 1);
        CHECK(renderer->stats().shadowCasters >= 2);
        CHECK(renderer->stats().shadowDrawCalls >= 1);
        CHECK(renderer->shadowCascades().count == 4);
        const int shadowed = pixelAt(pixels, kShadowX, kGroundY).r;
        const int lit = pixelAt(pixels, kLitX, kGroundY).r;
        CHECK(lit > 150);
        CHECK(shadowed < lit / 3);
        const int nearEdge = pixelAt(pixels, kNearEdgeX, kGroundY).r;
        CHECK(nearEdge < lit / 3);

        // A light with a large angular size gives a wide penumbra that reaches into the shadow.
        world.get<DirectionalLight>(light).angularDiameter = 0.4f;
        pixels = renderScene(*device, *renderer, world, nullptr);
        const int soft = pixelAt(pixels, kNearEdgeX, kGroundY).r;
        CHECK(soft > nearEdge + 20);
        CHECK(soft < lit);

        // Turning shadows off, per light or for the renderer, lights the ground evenly.
        world.get<DirectionalLight>(light).castShadows = false;
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(std::abs(pixelAt(pixels, kShadowX, kGroundY).r - lit) <= 3);
        CHECK(renderer->shadowCascades().count == 0);
        world.get<DirectionalLight>(light).castShadows = true;
        ShadowSettings off = renderer->shadowSettings();
        off.enabled = false;
        renderer->setShadowSettings(off);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(std::abs(pixelAt(pixels, kShadowX, kGroundY).r - lit) <= 3);
        CHECK(renderer->stats().shadowCasters == 0);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("ambient occlusion darkens indirect light in creases")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = unormTarget();
        desc.post.bloom.enabled = false;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);
        const EnvironmentHandle environment = resources.createEnvironment(
            makeEnvironment(64, [](Vec3) { return Vec3(0.6f); }), smallEnvironment());

        // A sphere resting on the ground, lit only by a uniform sky.
        World world;
        world.create(Transform{}, SkyLight{}, RenderSky{environment});
        world.create(Transform{}, RenderMesh{resources.createMesh(makeSphere(1.0f, 48, 24), "Sphere"), 0,
                                             MaterialHandle{}});
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(20.0f, 1), "Ground"), 0, MaterialHandle{}});

        // Row 44 is the ground just in front of the contact point; x = 32 is next to the sphere, x = 55
        // far from it.
        constexpr u32 kGroundY = 44;
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        const int crease = pixelAt(pixels, 32, kGroundY).r;
        const int open = pixelAt(pixels, 55, kGroundY).r;
        CHECK(crease < open - 20);

        // The scene's PostEffects scale the occlusion: none at 0, deeper above 1.
        const Entity effects =
            world.create(PostEffects{.autoExposure = false, .tonemapper = Tonemapper::Aces});
        world.get<PostEffects>(effects).ambientOcclusionIntensity = 0.0f;
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(std::abs(pixelAt(pixels, 32, kGroundY).r - pixelAt(pixels, 55, kGroundY).r) <= 3);
        world.get<PostEffects>(effects).ambientOcclusionIntensity = 1.0f;
        pixels = renderScene(*device, *renderer, world, nullptr);
        const int normal = pixelAt(pixels, 32, kGroundY).r;
        world.get<PostEffects>(effects).ambientOcclusionIntensity = 2.0f;
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, 32, kGroundY).r < normal - 5);
        world.destroy(effects);

        PostProcessSettings settings = renderer->postProcessSettings();
        settings.ambientOcclusion.enabled = false;
        renderer->setPostProcessSettings(settings);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(std::abs(pixelAt(pixels, 32, kGroundY).r - pixelAt(pixels, 55, kGroundY).r) <= 3);
        CHECK(std::abs(pixelAt(pixels, 55, kGroundY).r - open) <= 3);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("bloom spreads light from bright pixels")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        auto renderer = SceneRenderer::create(*device, resources, unormTarget());
        REQUIRE(renderer != nullptr);
        MaterialDesc glowing;
        glowing.parameters.baseColorFactor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        glowing.parameters.emissiveFactor = Vec3(40.0f);
        World world;
        world.create(Transform{}, RenderMesh{resources.createMesh(makeSphere(0.5f, 32, 16), "Sphere"), 0,
                                             resources.createMaterial(glowing)});

        // The sphere covers about 5.5 pixels around the centre; x = 42 is outside it.
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, 32, 32).r == 255);
        CHECK(pixelAt(pixels, 42, 32).r > 5);
        CHECK(pixelAt(pixels, 42, 32).r < 200);

        PostProcessSettings settings = renderer->postProcessSettings();
        settings.bloom.enabled = false;
        renderer->setPostProcessSettings(settings);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, 42, 32).r == 0);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("temporal anti-aliasing smooths edges and keeps flat areas")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = unormTarget();
        desc.post.bloom.enabled = false;
        desc.post.ambientOcclusion.enabled = false;
        desc.ambient = Vec3(0.0f);
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);
        // A flat (emissive only) disc-like sphere: every covered pixel has the same value.
        MaterialDesc flat;
        flat.parameters.baseColorFactor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        flat.parameters.emissiveFactor = Vec3(0.5f);
        World world;
        world.create(Transform{}, RenderMesh{resources.createMesh(makeSphere(1.5f, 64, 32), "Sphere"), 0,
                                             resources.createMaterial(flat)});

        const std::vector<u8> aliased = renderScene(*device, *renderer, world, nullptr);
        PostProcessSettings settings = renderer->postProcessSettings();
        settings.temporalAntiAliasing.enabled = true;
        renderer->setPostProcessSettings(settings);
        std::vector<u8> smooth;
        for (int frame = 0; frame < 24; ++frame)
        {
            smooth = renderScene(*device, *renderer, world, nullptr);
        }
        // Inside the sphere both images agree.
        CHECK(std::abs(pixelAt(smooth, 32, 32).r - pixelAt(aliased, 32, 32).r) <= 4);
        // Along a row crossing the silhouette, the aliased image jumps from surface to background while
        // the anti-aliased one has partially covered pixels in between.
        const int inside = pixelAt(aliased, 32, 32).r;
        bool aliasedHasPartial = false;
        bool smoothHasPartial = false;
        for (u32 x = 40; x < 64; ++x)
        {
            const int a = pixelAt(aliased, x, 36).r;
            const int s = pixelAt(smooth, x, 36).r;
            aliasedHasPartial |= a > 8 && a < inside - 8;
            smoothHasPartial |= s > 8 && s < inside - 8;
        }
        CHECK_FALSE(aliasedHasPartial);
        CHECK(smoothHasPartial);
        renderer->resetTemporalHistory();
        renderScene(*device, *renderer, world, nullptr);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

namespace
{

// Reads back the RG16F motion vectors of the last render() (UV units).
std::vector<Vec2> readMotion(RenderDevice& device, nvrhi::ITexture* motion)
{
    nvrhi::IDevice* gpu = device.device();
    nvrhi::TextureDesc desc = motion->getDesc();
    desc.isRenderTarget = false;
    desc.debugName = "Motion readback";
    nvrhi::StagingTextureHandle staging = gpu->createStagingTexture(desc, nvrhi::CpuAccessMode::Read);
    nvrhi::CommandListHandle commands = gpu->createCommandList();
    commands->open();
    commands->copyTexture(staging, nvrhi::TextureSlice(), motion, nvrhi::TextureSlice());
    commands->close();
    gpu->executeCommandList(commands);
    gpu->waitForIdle();
    size_t rowPitch = 0;
    const auto* bytes = static_cast<const std::byte*>(
        gpu->mapStagingTexture(staging, nvrhi::TextureSlice(), nvrhi::CpuAccessMode::Read, &rowPitch));
    std::vector<Vec2> result(static_cast<usize>(desc.width) * desc.height);
    for (u32 y = 0; y < desc.height; ++y)
    {
        for (u32 x = 0; x < desc.width; ++x)
        {
            u32 packed = 0;
            std::memcpy(&packed, bytes + y * rowPitch + x * 4, 4);
            result[static_cast<usize>(y) * desc.width + x] = glm::unpackHalf2x16(packed);
        }
    }
    gpu->unmapStagingTexture(staging);
    return result;
}

} // namespace

namespace
{

// The unevenness of a soft shadow edge that runs along the image rows: the root mean square difference of the
// pixels from the mean of their row, over the rows of @p pixels whose mean lies inside the penumbra.
f64 penumbraNoise(const std::vector<u8>& pixels, int umbra, int lit)
{
    f64 sum = 0.0;
    u32 count = 0;
    for (u32 y = 0; y < kSize; ++y)
    {
        f64 mean = 0.0;
        for (u32 x = 0; x < kSize; ++x)
        {
            mean += pixelAt(pixels, x, y).g;
        }
        mean /= kSize;
        if (mean < umbra + 0.1 * (lit - umbra) || mean > umbra + 0.9 * (lit - umbra))
        {
            continue;
        }
        for (u32 x = 0; x < kSize; ++x)
        {
            const f64 difference = pixelAt(pixels, x, y).g - mean;
            sum += difference * difference;
            ++count;
        }
    }
    REQUIRE(count >= 4 * kSize);
    return std::sqrt(sum / count);
}

} // namespace

TEST_CASE("temporal anti-aliasing averages the noise of soft shadow edges, which stands still without it")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = unormTarget();
        desc.ambient = Vec3(0.05f);
        desc.post.bloom.enabled = false;
        desc.post.ambientOcclusion.enabled = false;
        desc.post.reflections.enabled = false;
        desc.shadows.resolution = 1024;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        // The ground below a wide roof whose edge runs from left to right through the view, under a sun with
        // a large angular size: along a row the true shadow does not change.
        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(60.0f, 1), "Ground"), 0, MaterialHandle{}});
        Transform roof;
        roof.position = Vec3(0.0f, 9.0f, -12.5f);
        world.create(roof,
                     RenderMesh{resources.createMesh(makePlane(30.0f, 1), "Roof"), 0, MaterialHandle{}});
        Transform sun;
        sun.rotation = glm::angleAxis(-std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        world.create(sun, DirectionalLight{Vec3(1.0f), 3.0f, true, 0.3f});

        const std::vector<u8> still = renderScene(*device, *renderer, world, nullptr);
        const std::vector<u8> again = renderScene(*device, *renderer, world, nullptr);
        CHECK(still == again);

        PostProcessSettings settings = renderer->postProcessSettings();
        settings.temporalAntiAliasing.enabled = true;
        renderer->setPostProcessSettings(settings);
        std::vector<u8> smooth;
        for (int frame = 0; frame < 40; ++frame)
        {
            smooth = renderScene(*device, *renderer, world, nullptr);
        }
        // Jittering the camera alone leaves 0.6 of the noise, moving the pattern as well leaves 0.2.
        const int umbra = pixelAt(still, 32, 46).g;
        const int lit = pixelAt(still, 32, kSize - 1).g;
        CHECK(lit > 3 * umbra);
        const f64 stillNoise = penumbraNoise(still, umbra, lit);
        const f64 smoothNoise = penumbraNoise(smooth, umbra, lit);
        CAPTURE(stillNoise);
        CAPTURE(smoothNoise);
        CHECK(stillNoise > 3.0);
        CHECK(smoothNoise < 0.35 * stillNoise);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("the prepass writes motion vectors for moving objects")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        auto renderer = SceneRenderer::create(*device, resources, unormTarget());
        REQUIRE(renderer != nullptr);
        World world;
        Transform plane; // facing the camera
        plane.rotation = glm::angleAxis(std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        const Entity entity = world.create(
            plane, RenderMesh{resources.createMesh(makePlane(2.0f, 1), "Plane"), 0, MaterialHandle{}});

        const u64 structure = world.structuralVersion();
        renderScene(*device, *renderer, world, nullptr);
        std::vector<Vec2> motion = readMotion(*device, renderer->motionVectors());
        CHECK(world.structuralVersion() == structure);
        CHECK(glm::length(motion[32 * kSize + 32]) < 1e-4f);

        // Moving 0.2 units right at distance 5 with a 60 degree field of view shifts the image by
        // 0.2 / (5 tan 30) / 2 = 0.0346 in UV units.
        world.get<Transform>(entity).position.x = 0.2f;
        renderScene(*device, *renderer, world, nullptr);
        motion = readMotion(*device, renderer->motionVectors());
        CHECK(motion[32 * kSize + 32].x == doctest::Approx(0.0346).epsilon(0.02));
        CHECK(std::abs(motion[32 * kSize + 32].y) < 1e-3f);
        CHECK(glm::length(motion[1 * kSize + 1]) == 0.0f); // background

        // Standing still again: no motion.
        renderScene(*device, *renderer, world, nullptr);
        motion = readMotion(*device, renderer->motionVectors());
        CHECK(glm::length(motion[32 * kSize + 32]) < 1e-4f);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("materials that sway bend with the wind in every pass, the others stay rigid")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        for (const bool bindless : {true, false})
        {
            CAPTURE(bindless);
            SceneRendererDesc desc = unormTarget();
            desc.ambient = Vec3(1.0f);
            desc.post.bloom.enabled = false;
            desc.bindless = bindless;
            auto renderer = SceneRenderer::create(*device, resources, desc);
            REQUIRE(renderer != nullptr);

            // A 2 m square facing the camera with its origin at its centre, (0, -1, 0): the top half bends.
            World world;
            Transform plane;
            plane.position = Vec3(0.0f, -1.0f, 0.0f);
            plane.rotation = glm::angleAxis(std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
            MaterialDesc grass;
            grass.parameters.metallicFactor = 0.0f;
            grass.parameters.windSway = 0.1f;
            const MaterialHandle swaying = resources.createMaterial(grass);
            // Subdivided, so the lower half has vertices of its own that stay still.
            const Entity entity = world.create(
                plane, RenderMesh{resources.createMesh(makePlane(2.0f, 8), "Plane"), 0, swaying});
            world.create(Transform{},
                         DirectionalLight{Vec3(1.0f), 1.0f}); // casts shadows: the wind caster path

            // The right edge (x = 1) is at column 43; near the top (y = -0.1) it moves right in the wind.
            constexpr u32 kTopY = 33;
            constexpr u32 kBottomY = 52;
            const auto covered = [](const std::vector<u8>& pixels, u32 x, u32 y) {
                return pixelAt(pixels, x, y).r > 40;
            };
            std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
            CHECK(covered(pixels, 42, kTopY));
            CHECK_FALSE(covered(pixels, 45, kTopY)); // no Wind: calm air
            CHECK_FALSE(covered(pixels, 45, kBottomY));

            const Entity wind =
                world.create(Wind{.direction = Vec3(1.0f, 0.0f, 0.0f), .speed = 4.0f, .gustStrength = 0.0f});
            pixels = renderScene(*device, *renderer, world, nullptr);
            CHECK(covered(pixels, 45, kTopY));          // about 0.33 m (3.6 pixels) to the right at the top
            CHECK_FALSE(covered(pixels, 45, kBottomY)); // the lower half stays put
            CHECK(renderer->stats().shadowDrawCalls >= 1);

            // A steady wind leaves no motion; a moving one gives the top motion vectors.
            std::vector<Vec2> motion = readMotion(*device, renderer->motionVectors());
            CHECK(glm::length(motion[kTopY * kSize + 40]) < 1e-4f);
            advanceWind(world, 0.5f);
            renderScene(*device, *renderer, world, nullptr);
            motion = readMotion(*device, renderer->motionVectors());
            CHECK(glm::length(motion[kTopY * kSize + 40]) > 1e-3f);
            CHECK(glm::length(motion[kBottomY * kSize + 32]) < 1e-3f);

            // A rigid material ignores the wind.
            world.get<RenderMesh>(entity).material = MaterialHandle{};
            pixels = renderScene(*device, *renderer, world, nullptr);
            CHECK_FALSE(covered(pixels, 45, kTopY));
            world.destroy(wind);
            resources.releaseMaterial(swaying);
        }
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("translucent materials glow when lit from behind, keep their energy and stay dark in shadow")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        MaterialDesc opaqueDesc;
        opaqueDesc.parameters.metallicFactor = 0.0f;
        opaqueDesc.parameters.doubleSided = true;
        MaterialDesc leafDesc = opaqueDesc;
        leafDesc.parameters.diffuseTransmission = 0.5f;
        leafDesc.parameters.diffuseTransmissionColor = Vec3(1.0f, 0.5f, 0.25f);
        MaterialDesc whiteLeafDesc = opaqueDesc;
        whiteLeafDesc.parameters.diffuseTransmission = 0.5f;
        const MaterialHandle opaque = resources.createMaterial(opaqueDesc);
        const MaterialHandle leaf = resources.createMaterial(leafDesc);
        const MaterialHandle whiteLeaf = resources.createMaterial(whiteLeafDesc);
        for (const bool bindless : {true, false})
        {
            CAPTURE(bindless);
            SceneRendererDesc desc = unormTarget();
            desc.ambient = Vec3(0.0f);
            desc.post.bloom.enabled = false;
            desc.bindless = bindless;
            // Coarse shadow maps, as in distant cascades: the receiver's normal offset (1.5 texels) is then
            // far larger than the depth bias, so an offset towards the viewer would put the leaf behind
            // itself.
            desc.shadows.resolution = 64;
            auto renderer = SceneRenderer::create(*device, resources, desc);
            REQUIRE(renderer != nullptr);

            // A 2 m square at the origin facing the camera, the sun shining from behind it towards the
            // camera.
            World world;
            Transform plane;
            plane.rotation = glm::angleAxis(std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
            const Entity entity =
                world.create(plane, RenderMesh{resources.createMesh(makePlane(2.0f, 1), "Leaf"), 0, opaque});
            Transform sun;
            sun.rotation = glm::angleAxis(std::numbers::pi_v<f32>, Vec3(0.0f, 1.0f, 0.0f));
            const Entity light = world.create(sun, DirectionalLight{Vec3(1.0f), 3.0f}); // casts shadows
            const auto centre = [&](MaterialHandle material) {
                world.get<RenderMesh>(entity).material = material;
                return pixelAt(renderScene(*device, *renderer, world, nullptr), 32, 32);
            };

            // Back-lit: opaque surfaces stay dark, translucent ones glow in their transmission colour. The
            // leaf is the caster in front of itself: its shadow test must not shade its own lit back face.
            CHECK(centre(opaque).r <= 2);
            const Rgb glow = centre(leaf);
            CHECK(glow.r > 40);
            CHECK(glow.g < glow.r);
            CHECK(glow.b < glow.g);
            CHECK(renderer->stats().shadowDrawCalls >= 1);

            // A caster between the sun and the leaf puts the glow out.
            Transform blocker;
            blocker.position = Vec3(0.0f, 0.0f, -3.0f);
            blocker.rotation = glm::angleAxis(-std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
            const Entity wall = world.create(
                blocker, RenderMesh{resources.createMesh(makePlane(6.0f, 1), "Blocker"), 0, opaque});
            CHECK(centre(leaf).r < glow.r / 4);
            world.destroy(wall);

            // Front-lit, the light a translucent surface sends through no longer reaches the viewer.
            world.get<Transform>(light).rotation = Quat(1.0f, 0.0f, 0.0f, 0.0f);
            const Rgb front = centre(opaque);
            CHECK(front.r > 60);
            CHECK(centre(leaf).r < front.r);

            // Even ambient light reaches both sides alike: a white translucent surface looks like an opaque
            // one.
            world.destroy(light);
            renderer.reset();
            desc.ambient = Vec3(1.0f);
            renderer = SceneRenderer::create(*device, resources, desc);
            REQUIRE(renderer != nullptr);
            const Rgb ambientOpaque = centre(opaque);
            const Rgb ambientLeaf = centre(whiteLeaf);
            CHECK(ambientOpaque.r > 40);
            CHECK(std::abs(ambientLeaf.r - ambientOpaque.r) <= 3);
            CHECK(std::abs(ambientLeaf.b - ambientOpaque.b) <= 3);
        }
        resources.releaseMaterial(opaque);
        resources.releaseMaterial(leaf);
        resources.releaseMaterial(whiteLeaf);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("a SkyAtmosphere draws a day and a night sky, lights the scene and redraws only when it changes")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = unormTarget();
        desc.post.bloom.enabled = false;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(40.0f, 1), "Ground"), 0, MaterialHandle{}});
        const Entity skyEntity = world.create(SkyAtmosphere{.timeOfDay = 12.0f});

        constexpr u32 kSkyY = 2;     // near the top of the view: sky
        constexpr u32 kGroundY = 60; // near the bottom: the ground
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().atmosphereUpdates == 1);
        const Rgb daySky = pixelAt(pixels, 32, kSkyY);
        const Rgb dayGround = pixelAt(pixels, 32, kGroundY);
        CHECK(daySky.b > daySky.r + 30);             // blue
        CHECK(dayGround.r > 60);                     // lit by the sun and the sky
        CHECK(renderer->stats().shadowCasters >= 1); // the sun casts shadows

        // An unchanged sky is not redrawn.
        renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().atmosphereUpdates == 0);

        world.get<SkyAtmosphere>(skyEntity).timeOfDay = 0.0f;
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().atmosphereUpdates == 1);
        const Rgb nightSky = pixelAt(pixels, 32, kSkyY);
        const Rgb nightGround = pixelAt(pixels, 32, kGroundY);
        CHECK(nightSky.r + nightSky.g + nightSky.b < daySky.r + daySky.g + daySky.b - 150);
        CHECK(nightGround.r < dayGround.r - 30);
        CHECK(nightGround.b >= nightGround.r); // bluish moonlight

        // An inactive atmosphere is ignored: the clear colour is back.
        world.emplace<Inactive>(skyEntity);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, 32, kSkyY).b == 0);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("a SkyAtmosphere can take its image-based light and background from the scene's SkyLight")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = unormTarget();
        desc.post.bloom.enabled = false;
        desc.post.ambientOcclusion.enabled = false;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(40.0f, 1), "Ground"), 0, MaterialHandle{}});
        // A night sky (nearly no light of its own) and a green HDRI-like environment.
        const Entity skyEntity = world.create(SkyAtmosphere{.timeOfDay = 0.0f, .moonIntensity = 0.0f});
        const EnvironmentHandle green = resources.createEnvironment(
            makeEnvironment(64, [](Vec3) { return Vec3(0.0f, 1.0f, 0.0f); }), smallEnvironment());
        const Entity skyLight = world.create(Transform{}, SkyLight{.background = false}, RenderSky{green});

        constexpr u32 kSkyY = 2;
        constexpr u32 kGroundY = 60;
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().atmosphereUpdates == 1);
        const Rgb skyLit = pixelAt(pixels, 32, kGroundY);
        CHECK(skyLit.g < 30); // the SkyLight is ignored by default

        world.get<SkyAtmosphere>(skyEntity).lighting = SkyAtmosphereLighting::SkyLight;
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().atmosphereUpdates == 0); // its cube map is not needed
        const Rgb hdriLit = pixelAt(pixels, 32, kGroundY);
        CHECK(hdriLit.g > skyLit.g + 60);
        CHECK(hdriLit.g > hdriLit.r + 60);
        const Rgb nightSky = pixelAt(pixels, 32, kSkyY);
        CHECK(nightSky.g < 40); // the atmosphere still draws the sky

        // With its background on, the SkyLight replaces the atmosphere's sky too.
        world.get<SkyLight>(skyLight).background = true;
        pixels = renderScene(*device, *renderer, world, nullptr);
        const Rgb hdriSky = pixelAt(pixels, 32, kSkyY);
        CHECK(hdriSky.g > 150);
        CHECK(hdriSky.r < 20);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("PostEffects adapt the exposure to the scene within limits and grade the image")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = unormTarget();
        desc.post.bloom.enabled = false;
        desc.post.ambientOcclusion.enabled = false;
        desc.ambient = Vec3(0.02f); // a dim scene
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        World world;
        Transform plane; // fills the view, facing the camera
        plane.rotation = glm::angleAxis(std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        MaterialDesc orange;
        orange.parameters.baseColorFactor = Vec4(0.9f, 0.4f, 0.1f, 1.0f);
        orange.parameters.metallicFactor = 0.0f;
        world.create(plane, RenderMesh{resources.createMesh(makePlane(20.0f, 1), "Plane"), 0,
                                       resources.createMaterial(orange)});

        const auto centre = [](const std::vector<u8>& pixels) {
            return pixelAt(pixels, 32, 32);
        };
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        const Rgb manual = centre(pixels);

        // Automatic exposure brightens the dim scene, up to its limit.
        const Entity effects = world.create(
            PostEffects{.autoExposure = true, .maxExposure = 6.0f, .tonemapper = Tonemapper::Aces});
        pixels = renderScene(*device, *renderer, world, nullptr);
        const Rgb adapted = centre(pixels);
        CHECK(adapted.r > manual.r + 60);
        world.get<PostEffects>(effects).maxExposure = 0.0f;     // at most x1: like the manual exposure
        world.get<PostEffects>(effects).adaptationSpeed = 1e4f; // adapt at once
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(std::abs(centre(pixels).r - manual.r) <= 4);

        // At a normal speed it adapts gradually: one frame at 1/60 s moves only part of the way.
        world.get<PostEffects>(effects).maxExposure = 6.0f;
        world.get<PostEffects>(effects).adaptationSpeed = 1.0f;
        pixels = renderScene(*device, *renderer, world, nullptr);
        const Rgb step = centre(pixels);
        CHECK(step.r > manual.r);
        CHECK(step.r < adapted.r - 10);

        // Grading: no saturation gives grey, AgX differs from ACES, the vignette darkens the corners and
        // grain varies a flat area.
        PostEffects& graded = world.get<PostEffects>(effects);
        graded = PostEffects{.autoExposure = false,
                             .exposureCompensation = 3.0f,
                             .tonemapper = Tonemapper::Aces,
                             .saturation = 0.0f};
        pixels = renderScene(*device, *renderer, world, nullptr);
        const Rgb grey = centre(pixels);
        CHECK(std::abs(grey.r - grey.g) <= 2);
        CHECK(std::abs(grey.g - grey.b) <= 2);
        world.get<PostEffects>(effects) =
            PostEffects{.autoExposure = false, .exposureCompensation = 3.0f, .tonemapper = Tonemapper::Aces};
        pixels = renderScene(*device, *renderer, world, nullptr);
        const Rgb aces = centre(pixels);
        const Rgb acesCorner = pixelAt(pixels, 1, 1);
        world.get<PostEffects>(effects).tonemapper = Tonemapper::AgX;
        pixels = renderScene(*device, *renderer, world, nullptr);
        const Rgb agx = centre(pixels);
        CHECK(std::abs(agx.r - aces.r) + std::abs(agx.g - aces.g) + std::abs(agx.b - aces.b) > 10);
        world.get<PostEffects>(effects) = PostEffects{.autoExposure = false,
                                                      .exposureCompensation = 3.0f,
                                                      .tonemapper = Tonemapper::Aces,
                                                      .vignette = 1.0f};
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, 1, 1).r < acesCorner.r - 30);
        CHECK(std::abs(centre(pixels).r - aces.r) <= 2);
        // Lift raises the blacks, gain scales the whites and gamma bends the mid-tones, per channel.
        world.get<PostEffects>(effects) =
            PostEffects{.autoExposure = false, .exposureCompensation = 3.0f, .tonemapper = Tonemapper::Aces};
        world.get<PostEffects>(effects).gain = Vec3(1.0f, 1.0f, 0.5f);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(std::abs(centre(pixels).r - aces.r) <= 2);
        CHECK(centre(pixels).b < aces.b - 2);
        world.get<PostEffects>(effects).gain = Vec3(1.0f);
        world.get<PostEffects>(effects).gamma = Vec3(1.0f, 2.0f, 1.0f);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(centre(pixels).g > aces.g + 10);
        world.get<PostEffects>(effects).gamma = Vec3(1.0f);
        world.get<PostEffects>(effects).lift = Vec3(0.3f);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(centre(pixels).b > aces.b + 10);
        world.get<PostEffects>(effects) = PostEffects{.autoExposure = false,
                                                      .exposureCompensation = 3.0f,
                                                      .tonemapper = Tonemapper::Aces,
                                                      .grain = 1.0f,
                                                      .chromaticAberration = 4.0f};
        pixels = renderScene(*device, *renderer, world, nullptr);
        int lowest = 255;
        int highest = 0;
        for (u32 x = 24; x < 40; ++x)
        {
            lowest = std::min(lowest, pixelAt(pixels, x, 32).g);
            highest = std::max(highest, pixelAt(pixels, x, 32).g);
        }
        CHECK(highest - lowest >= 4);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("occlusion culling skips hidden objects without popping when they appear")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = unormTarget();
        desc.post.bloom.enabled = false;
        desc.post.ambientOcclusion.enabled = false;
        desc.ambient = Vec3(1.0f);
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        World world;
        Transform wall; // facing the camera, covering the whole view
        wall.rotation = glm::angleAxis(std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        const Entity wallEntity = world.create(
            wall, RenderMesh{resources.createMesh(makePlane(20.0f, 1), "Wall"), 0, MaterialHandle{}});
        MaterialDesc red;
        red.parameters.baseColorFactor = Vec4(1.0f, 0.0f, 0.0f, 1.0f);
        const MaterialHandle redMaterial = resources.createMaterial(red);
        const MeshHandle cube = resources.createMesh(makeCube(0.2f), "Cube");
        for (int y = 0; y < 10; ++y)
        {
            for (int x = 0; x < 10; ++x)
            {
                Transform t; // behind the wall
                t.position =
                    Vec3(-1.8f + 0.4f * static_cast<f32>(x), -1.8f + 0.4f * static_cast<f32>(y), -3.0f);
                world.create(t, RenderMesh{cube, 0, redMaterial});
            }
        }

        // Without history everything is drawn; afterwards the wall hides the cubes.
        renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().visible == 101); // all inside the frustum
        CHECK(renderer->readGpuDrawnInstances() == 101);
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->readGpuDrawnInstances() == 1);
        CHECK(pixelAt(pixels, 32, 32).g > 100); // the white wall

        // The wall moves away: the cubes appear in the same frame (phase 2 catches them).
        world.get<Transform>(wallEntity).position = Vec3(0.0f, 0.0f, 50.0f); // behind the camera
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->readGpuDrawnInstances() == 100);
        int redPixels = 0;
        for (u32 y = 0; y < kSize; ++y)
        {
            for (u32 x = 0; x < kSize; ++x)
            {
                const Rgb pixel = pixelAt(pixels, x, y);
                redPixels += pixel.r > 100 && pixel.g < 40 ? 1 : 0;
            }
        }
        CHECK(redPixels > 100); // a hundred small red cubes

        // Turned off, every candidate is drawn.
        world.get<Transform>(wallEntity).position = Vec3(0.0f);
        renderer->setOcclusionCulling(false);
        renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->readGpuDrawnInstances() == 101);
        renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->readGpuDrawnInstances() == 101);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("bindless multi-draw rendering matches per-material rendering")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = unormTarget();
        desc.post.bloom.enabled = false;
        desc.post.ambientOcclusion.enabled = false;
        desc.ambient = Vec3(0.5f);
        auto bindlessRenderer = SceneRenderer::create(*device, resources, desc);
        desc.bindless = false;
        auto classicRenderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(bindlessRenderer != nullptr);
        REQUIRE(classicRenderer != nullptr);

        // Several materials on two meshes: colours, a texture, alpha masking and double-sided faces.
        Image stripes = makeSolidImage(4, 4, Vec4(0.0f), ImageFormat::RGBA8Srgb);
        for (u32 i = 0; i < 16; ++i)
        {
            const bool on = (i % 4) % 2 == 0;
            std::memset(stripes.data.data() + i * 4, on ? 255 : 40, 3);
            stripes.data[i * 4 + 3] = std::byte{static_cast<unsigned char>(on ? 255 : 0)};
        }
        const TextureHandle texture = resources.createTexture(stripes, "Stripes");
        std::vector<MaterialHandle> materials;
        for (int m = 0; m < 6; ++m)
        {
            MaterialDesc material;
            material.parameters.baseColorFactor =
                Vec4(0.2f + 0.15f * static_cast<f32>(m), 0.8f - 0.1f * static_cast<f32>(m), 0.3f, 1.0f);
            material.parameters.metallicFactor = 0.0f;
            if (m == 3)
            {
                material.baseColor = texture;
            }
            if (m == 4)
            {
                material.baseColor = texture;
                material.parameters.alphaMode = AlphaMode::Mask;
            }
            material.parameters.doubleSided = m == 5;
            materials.push_back(resources.createMaterial(material));
        }
        const MeshHandle cube = resources.createMesh(makeCube(0.5f), "Cube");
        const MeshHandle sphere = resources.createMesh(makeSphere(0.3f, 24, 12), "Sphere");
        World world;
        world.create(Transform{}, DirectionalLight{});
        for (int i = 0; i < 24; ++i)
        {
            Transform t;
            t.position =
                Vec3(-2.0f + 0.8f * static_cast<f32>(i % 6), -1.2f + 0.8f * static_cast<f32>(i / 6), -1.0f);
            t.rotation = glm::angleAxis(0.3f * static_cast<f32>(i), glm::normalize(Vec3(1.0f, 1.0f, 0.0f)));
            world.create(t, RenderMesh{i % 2 == 0 ? cube : sphere, 0,
                                       materials[static_cast<usize>(i) % materials.size()]});
        }

        const std::vector<u8> bindless = renderScene(*device, *bindlessRenderer, world, nullptr);
        const u32 bindlessDraws = bindlessRenderer->stats().drawCalls;
        const std::vector<u8> classic = renderScene(*device, *classicRenderer, world, nullptr);
        const u32 classicDraws = classicRenderer->stats().drawCalls;
        CHECK_FALSE(classicRenderer->usesBindless());
        const GpuInfo& gpu = device->gpu();
        CHECK(bindlessRenderer->usesBindless() == (gpu.bindless && gpu.multiDrawIndirect));
        if (bindlessRenderer->usesBindless())
        {
            CHECK(bindlessDraws < classicDraws);
        }
        int maxDifference = 0;
        int covered = 0;
        for (usize i = 0; i < bindless.size(); ++i)
        {
            maxDifference = std::max(maxDifference, std::abs(int(bindless[i]) - int(classic[i])));
            covered += i % 4 == 0 && bindless[i] > 0 ? 1 : 0;
        }
        CHECK(maxDifference <= 2);
        CHECK(covered > 500); // the scene is actually drawn
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

namespace
{

// A renderer without bloom or temporal anti-aliasing, so a pixel shows exactly what was drawn there.
std::unique_ptr<SceneRenderer> plainRenderer(RenderDevice& device, RenderResources& resources)
{
    auto renderer = SceneRenderer::create(device, resources, unormTarget());
    REQUIRE(renderer != nullptr);
    PostProcessSettings settings = renderer->postProcessSettings();
    settings.bloom.enabled = false;
    settings.temporalAntiAliasing.enabled = false;
    settings.ambientOcclusion.enabled = false;
    renderer->setPostProcessSettings(settings);
    return renderer;
}

// @p count particles of @p color and width @p size at @p position, alive for a long time and not moving.
Entity particlesAt(World& world, ParticleWorld& particles, Vec3 position, Vec4 color, f32 size, u32 count,
                   ParticleBlend blend)
{
    ParticleEmitter emitter;
    emitter.rate = 0.0f;
    emitter.burst = count;
    emitter.speedMin = 0.0f;
    emitter.speedMax = 0.0f;
    emitter.lifetimeMin = 100.0f;
    emitter.lifetimeMax = 100.0f;
    emitter.sizeStart = size;
    emitter.sizeEnd = size;
    emitter.colorStart = color;
    emitter.colorEnd = color;
    emitter.blend = blend;
    Transform transform;
    transform.position = position;
    const Entity entity = world.create(transform, emitter);
    particles.update(1.0f / 60.0f);
    return entity;
}

} // namespace

TEST_CASE("particles are drawn as camera-facing quads with a soft round edge and counted")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        auto renderer = plainRenderer(*device, resources);
        World world;
        ParticleWorld particles(world);
        particlesAt(world, particles, Vec3(0.0f), Vec4(4.0f, 0.0f, 0.0f, 1.0f), 2.0f, 1,
                    ParticleBlend::Additive);
        const std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, 32, 32).r > 150); // the middle of the dot
        CHECK(pixelAt(pixels, 32, 32).g == 0);
        CHECK(pixelAt(pixels, 2, 2).r == 0); // far outside it
        CHECK(renderer->stats().particles == 1);
        // The dot fades towards the edge of its quad.
        CHECK(pixelAt(pixels, 40, 32).r + 20 < pixelAt(pixels, 32, 32).r);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("particles behind a surface are hidden and alpha particles cover what is behind them")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        auto renderer = plainRenderer(*device, resources);
        MaterialDesc black;
        black.parameters.baseColorFactor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        const MeshHandle cube = resources.createMesh(makeCube(), "Cube");
        World world;
        ParticleWorld particles(world);
        // A black wall between the camera and red particles.
        Transform wall;
        wall.position = Vec3(0.0f, 0.0f, 1.0f);
        wall.scale = Vec3(4.0f, 4.0f, 0.1f);
        const Entity blocker = world.create(wall, RenderMesh{cube, 0, resources.createMaterial(black)});
        particlesAt(world, particles, Vec3(0.0f), Vec4(8.0f, 0.0f, 0.0f, 1.0f), 4.0f, 1,
                    ParticleBlend::Additive);
        CHECK(pixelAt(renderScene(*device, *renderer, world, nullptr), 32, 32).r == 0);

        // Without the wall, an opaque black alpha particle in front darkens the red ones behind.
        world.destroy(blocker);
        particlesAt(world, particles, Vec3(0.0f, 0.0f, 2.0f), Vec4(0.0f, 0.0f, 0.0f, 1.0f), 0.5f, 1,
                    ParticleBlend::Alpha);
        const std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, 32, 32).r < 40);
        CHECK(pixelAt(pixels, 32, 24).r > 100); // beside the small black one, the red shows
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("a sprite texture colours the particles that use it")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        auto renderer = plainRenderer(*device, resources);
        World world;
        ParticleWorld particles(world);
        const Entity entity = particlesAt(world, particles, Vec3(0.0f), Vec4(8.0f, 8.0f, 8.0f, 1.0f), 2.0f, 1,
                                          ParticleBlend::Additive);
        const TextureHandle blue = resources.createTexture(
            makeSolidImage(4, 4, Vec4(0.0f, 0.0f, 1.0f, 1.0f), ImageFormat::RGBA8Srgb));
        world.emplace<RenderParticles>(entity, RenderParticles{blue, 0});
        const std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, 32, 32).b > 200);
        CHECK(pixelAt(pixels, 32, 32).r == 0);
        // The sprite covers the whole quad: no round falloff.
        CHECK(pixelAt(pixels, 40, 32).b > 200);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("GPU emitters simulate in compute shaders, draw indirectly and report their live count")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        auto renderer = plainRenderer(*device, resources);
        World world;
        ParticleWorld particles(world);
        ParticleEmitter emitter;
        emitter.simulation = ParticleSimulation::Gpu;
        emitter.rate = 0.0f;
        emitter.burst = 200;
        emitter.maxParticles = 50; // the burst does not fit
        emitter.speedMin = 0.0f;
        emitter.speedMax = 0.0f;
        emitter.lifetimeMin = 100.0f;
        emitter.lifetimeMax = 100.0f;
        emitter.sizeStart = 2.0f;
        emitter.sizeEnd = 2.0f;
        emitter.colorStart = Vec4(0.0f, 0.05f, 0.0f, 1.0f); // 50 additive layers add up
        emitter.colorEnd = emitter.colorStart;
        const Entity entity = world.create(Transform{}, emitter);
        particles.update(1.0f / 60.0f);
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, 32, 32).g > 150);
        CHECK(pixelAt(pixels, 32, 32).r == 0);
        CHECK(pixelAt(pixels, 2, 2).g == 0);

        // The live count comes back a few frames later; the particles stay where they are.
        for (int frame = 0; frame < 4; ++frame)
        {
            particles.update(1.0f / 60.0f);
            pixels = renderScene(*device, *renderer, world, nullptr);
        }
        CHECK(particles.aliveCount(entity) == 50);
        CHECK(pixelAt(pixels, 32, 32).g > 150);

        // clear() starts the GPU particles afresh.
        CHECK(particles.clear(entity));
        for (int frame = 0; frame < 4; ++frame)
        {
            particles.update(1.0f / 60.0f);
            pixels = renderScene(*device, *renderer, world, nullptr);
        }
        CHECK(pixelAt(pixels, 32, 32).g == 0);
        CHECK(particles.aliveCount(entity) == 0);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

namespace
{

// Fog without patches or height falloff, so its effect is predictable.
VolumetricFog evenFog(f32 density)
{
    return VolumetricFog{.density = density, .heightFalloff = 0.0f, .noiseAmount = 0.0f};
}

int brightness(Rgb pixel)
{
    return pixel.r + pixel.g + pixel.b;
}

SceneRendererDesc fogTarget(Vec3 ambient)
{
    SceneRendererDesc desc = unormTarget();
    desc.ambient = ambient;
    desc.shadows.resolution = 512;
    desc.post.bloom.enabled = false;
    desc.post.temporalAntiAliasing.enabled = false;
    desc.post.ambientOcclusion.enabled = false;
    return desc;
}

} // namespace

TEST_CASE("volumetric fog hides distant surfaces in its colour, and nothing without an active VolumetricFog")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        auto renderer = SceneRenderer::create(*device, resources, fogTarget(Vec3(1.0f)));
        REQUIRE(renderer != nullptr);

        // Glowing walls facing the camera: one 3 m away over the left half of the view, one 60 m away behind
        // everything.
        World world;
        ParticleWorld particles(world);
        MaterialDesc glow;
        glow.parameters.baseColorFactor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        glow.parameters.emissiveFactor = Vec3(0.2f);
        const MaterialHandle material = resources.createMaterial(glow);
        const Quat facing = glm::angleAxis(std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        Transform near;
        near.position = Vec3(-2.0f, 0.0f, 2.0f);
        near.rotation = facing;
        world.create(near, RenderMesh{resources.createMesh(makePlane(4.0f, 1), "Near"), 0, material});
        Transform far;
        far.position = Vec3(0.0f, 0.0f, -55.0f);
        far.rotation = facing;
        world.create(far, RenderMesh{resources.createMesh(makePlane(120.0f, 1), "Far"), 0, material});
        // A bright red additive particle 40 m away in the lower right.
        particlesAt(world, particles, Vec3(8.0f, -8.0f, -35.0f), Vec4(8.0f, 0.0f, 0.0f, 1.0f), 6.0f, 1,
                    ParticleBlend::Additive);

        constexpr u32 kNearX = 8;
        constexpr u32 kFarX = 56;
        constexpr u32 kParticleX = 40;
        constexpr u32 kParticleY = 40;
        const std::vector<u8> clear = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().fogFroxels == 0);
        const Rgb clearNear = pixelAt(clear, kNearX, 32);
        const Rgb clearFar = pixelAt(clear, kFarX, 32);
        const Rgb clearParticle = pixelAt(clear, kParticleX, kParticleY);
        REQUIRE(clearFar.r > 100);
        REQUIRE(clearParticle.r > clearFar.r + 20);

        // Fog that only absorbs: the far wall and the particle sink into darkness, the near wall barely
        // changes.
        VolumetricFog absorbing = evenFog(0.05f);
        absorbing.ambientIntensity = 0.0f;
        const Entity fog = world.create(absorbing);
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().fogFroxels > 0);
        CHECK(pixelAt(pixels, kFarX, 32).r < clearFar.r / 3);
        CHECK(pixelAt(pixels, kNearX, 32).r > clearNear.r * 8 / 10);
        CHECK(pixelAt(pixels, kParticleX, kParticleY).r < clearParticle.r * 2 / 3);

        // Fog lit by the sky takes on its albedo in the distance.
        world.get<VolumetricFog>(fog).ambientIntensity = 1.0f;
        world.get<VolumetricFog>(fog).albedo = Vec3(1.0f, 0.5f, 0.2f);
        pixels = renderScene(*device, *renderer, world, nullptr);
        const Rgb tinted = pixelAt(pixels, kFarX, 32);
        CHECK(tinted.r > tinted.g + 20);
        CHECK(tinted.g > tinted.b + 10);
        // The fog ends at maxDistance: a short fog hides less of the far wall.
        world.get<VolumetricFog>(fog).ambientIntensity = 0.0f;
        world.get<VolumetricFog>(fog).maxDistance = 10.0f;
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, kFarX, 32).r > clearFar.r / 2);

        // An inactive or removed VolumetricFog does nothing.
        world.emplace<Inactive>(fog);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().fogFroxels == 0);
        CHECK(pixels == clear);
        world.remove<Inactive>(fog);
        world.remove<VolumetricFog>(fog);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixels == clear);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("volumetric fog glows in sunlight but not in shadow, and around point lights")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        auto renderer = SceneRenderer::create(*device, resources, fogTarget(Vec3(0.0f)));
        REQUIRE(renderer != nullptr);

        // A sun straight down and a roof high above the view that shades the air where x < 0: the left half
        // of the view looks through shadowed fog, the right half through sunlit fog.
        World world;
        Transform roof;
        roof.position = Vec3(-100.0f, 10.0f, 0.0f);
        world.create(roof,
                     RenderMesh{resources.createMesh(makePlane(200.0f, 1), "Roof"), 0, MaterialHandle{}});
        Transform sun;
        sun.rotation = glm::angleAxis(-std::numbers::pi_v<f32> / 2.0f, Vec3(1.0f, 0.0f, 0.0f));
        const Entity light = world.create(sun, DirectionalLight{Vec3(1.0f), 10.0f});
        VolumetricFog shafts = evenFog(0.08f);
        shafts.maxDistance = 30.0f;
        shafts.anisotropy = 0.0f;
        const Entity fog = world.create(shafts);

        constexpr u32 kShadowX = 12;
        constexpr u32 kLitX = 52;
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->shadowCascades().count > 0);
        const int shadowed = brightness(pixelAt(pixels, kShadowX, 32));
        const int lit = brightness(pixelAt(pixels, kLitX, 32));
        CHECK(lit > 60);
        CHECK(shadowed < lit / 3);
        // Frames with the temporal history keep the result.
        for (u32 frame = 0; frame < 4; ++frame)
        {
            pixels = renderScene(*device, *renderer, world, nullptr);
        }
        CHECK(std::abs(brightness(pixelAt(pixels, kLitX, 32)) - lit) <= lit / 5);
        CHECK(brightness(pixelAt(pixels, kShadowX, 32)) < lit / 3);

        // Without shadows the whole view glows. The history follows changes over a few frames; a cut drops
        // it.
        world.get<DirectionalLight>(light).castShadows = false;
        renderer->resetTemporalHistory();
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(brightness(pixelAt(pixels, kShadowX, 32)) > lit * 2 / 3);

        // A point light in the fog: a glow around it, darkness far from it.
        world.destroy(light);
        Transform lamp;
        world.create(lamp, PointLight{Vec3(1.0f, 0.6f, 0.3f), 40.0f, 4.0f});
        renderer->resetTemporalHistory();
        pixels = renderScene(*device, *renderer, world, nullptr);
        const Rgb glow = pixelAt(pixels, 32, 32);
        CHECK(glow.r > 60);
        CHECK(glow.r > glow.b);
        CHECK(brightness(pixelAt(pixels, 2, 2)) < brightness(glow) / 4);
        // Without the fog the air is clear: nothing is drawn.
        world.remove<VolumetricFog>(fog);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(brightness(pixelAt(pixels, 32, 32)) == 0);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

namespace
{

// A point light that casts shadows, bright enough to light the test scenes.
PointLight shadowedLamp(f32 range = 10.0f)
{
    PointLight light{Vec3(1.0f), 60.0f, range};
    light.castShadows = true;
    return light;
}

} // namespace

TEST_CASE("a point light casts soft shadows of casters in its range in every direction")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = fogTarget(Vec3(0.02f));
        desc.shadows.pointResolution = 256;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        // A floor at y = -1, a lamp 3 m above it and a 1 m plate halfway: the plate shades the floor for
        // |x|, |z| < 1 (seen from below, the plate is culled, so the camera looks past it).
        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(40.0f, 1), "Ground"), 0, MaterialHandle{}});
        Transform plate;
        plate.position = Vec3(0.0f, 0.5f, 0.0f);
        const Entity caster = world.create(
            plate, RenderMesh{resources.createMesh(makePlane(1.0f, 1), "Plate"), 0, MaterialHandle{}});
        Transform lampTransform;
        lampTransform.position = Vec3(0.0f, 2.0f, 0.0f);
        const Entity lamp = world.create(lampTransform, shadowedLamp());

        // Ground points (0, -1, 0) and (1.8, -1, 0) seen from the test camera.
        constexpr u32 kShadowX = 32;
        constexpr u32 kLitX = 54;
        constexpr u32 kGroundY = 43;
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().shadowedPointLights == 1);
        CHECK(renderer->stats().pointShadowCasters >= 2); // the plate and the floor, in several faces
        CHECK(renderer->stats().pointShadowDrawCalls >= 1);
        CHECK(renderer->stats().shadowCasters == 0); // no directional light
        const int shadowed = pixelAt(pixels, kShadowX, kGroundY).r;
        const int lit = pixelAt(pixels, kLitX, kGroundY).r;

        // A larger light gives a wider penumbra: (0.875, -1, 0), just inside the shadow edge, brightens.
        constexpr u32 kEdgeX = 42;
        world.get<PointLight>(lamp).sourceRadius = 0.0f;
        pixels = renderScene(*device, *renderer, world, nullptr);
        const int hard = pixelAt(pixels, kEdgeX, kGroundY).r;
        world.get<PointLight>(lamp).sourceRadius = 1.0f;
        pixels = renderScene(*device, *renderer, world, nullptr);
        const int soft = pixelAt(pixels, kEdgeX, kGroundY).r;
        CHECK(soft > hard + 10);
        CHECK(soft < lit);

        // The same light without shadows lights the floor behind the plate.
        world.get<PointLight>(lamp).castShadows = false;
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().shadowedPointLights == 0);
        CHECK(renderer->stats().pointShadowDrawCalls == 0);
        const int open = pixelAt(pixels, kShadowX, kGroundY).r;
        CHECK(open > 100);
        CHECK(shadowed < open / 3);
        CHECK(std::abs(pixelAt(pixels, kLitX, kGroundY).r - lit) <= 3);

        // A light beside the plate shades the floor through a side face of its cube: a block on the line from
        // the lamp at (2.5, 0, 0) to (0, -1, 0).
        world.get<PointLight>(lamp).castShadows = true;
        world.get<Transform>(lamp).position = Vec3(2.5f, 0.0f, 0.0f);
        world.destroy(caster);
        Transform blockTransform;
        blockTransform.position = Vec3(1.25f, -0.5f, 0.0f);
        const Entity block = world.create(
            blockTransform, RenderMesh{resources.createMesh(makeCube(0.3f), "Block"), 0, MaterialHandle{}});
        pixels = renderScene(*device, *renderer, world, nullptr);
        const int side = pixelAt(pixels, kShadowX, kGroundY).r;
        world.get<RenderMesh>(block).flags &= ~RenderMesh::kCastShadows;
        pixels = renderScene(*device, *renderer, world, nullptr);
        const int sideOpen = pixelAt(pixels, kShadowX, kGroundY).r;
        CHECK(sideOpen > 60);
        CHECK(side < sideOpen / 3);

        // Casters closer to the light than its near plane (a lamp's housing) are ignored.
        world.get<RenderMesh>(block).flags |= RenderMesh::kCastShadows;
        world.get<PointLight>(lamp).shadowNearPlane = 1.6f;
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(std::abs(pixelAt(pixels, kShadowX, kGroundY).r - sideOpen) <= 3);

        // An inactive light neither lights nor casts.
        world.emplace<Inactive>(lamp);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().shadowedPointLights == 0);
        CHECK(renderer->stats().pointShadowCasters == 0);
        CHECK(pixelAt(pixels, kShadowX, kGroundY).r < sideOpen / 4);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("leaving out casters whose shadow is not seen does not change the image")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = fogTarget(Vec3(0.02f));
        desc.shadows.pointResolution = 128;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        // Blocks all around the camera at (0, 0, 5), which looks along -z, on a floor at y = -1, in thin fog.
        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(80.0f, 1), "Ground"), 0, MaterialHandle{}});
        const MeshHandle block = resources.createMesh(makeCube(0.7f), "Block");
        for (i32 x = -8; x <= 8; ++x)
        {
            for (i32 z = -8; z <= 8; ++z)
            {
                Transform place;
                place.position =
                    Vec3(static_cast<f32>(x) * 2.0f + 0.7f, static_cast<f32>((x * 5 + z * 3) & 3),
                         static_cast<f32>(z) * 2.0f + 0.3f);
                if (glm::length(place.position - Vec3(0.0f, 0.0f, 5.0f)) > 1.5f)
                {
                    world.create(place, RenderMesh{block, 0, MaterialHandle{}});
                }
            }
        }
        world.create(evenFog(0.02f));
        const Entity sun = world.create(Transform{}, DirectionalLight{Vec3(1.0f), 2.0f});
        const Entity lamp = world.create(Transform{}, shadowedLamp());
        // The lamp in the view (carried by the player), behind the camera and beside the view.
        const std::array<Vec3, 3> lamps{Vec3(0.3f, -0.3f, 4.2f), Vec3(0.5f, 1.5f, 8.0f),
                                        Vec3(-5.0f, 0.5f, 1.0f)};
        const std::array<Vec3, 3> suns{Vec3(0.3f, -1.0f, -0.4f), Vec3(-1.0f, -0.35f, 0.2f),
                                       Vec3(0.1f, -0.3f, 1.0f)};
        for (usize i = 0; i < lamps.size(); ++i)
        {
            CAPTURE(i);
            world.get<Transform>(lamp).position = lamps.at(i);
            world.get<Transform>(sun).rotation =
                glm::quatLookAt(glm::normalize(suns.at(i)), Vec3(0.0f, 1.0f, 0.0f));
            std::array<std::vector<u8>, 2> images;
            std::array<RenderStats, 2> stats;
            for (usize culled = 0; culled < 2; ++culled)
            {
                ShadowSettings shadows = renderer->shadowSettings();
                shadows.casterCulling = culled == 1;
                renderer->setShadowSettings(shadows);
                renderer->resetTemporalHistory();
                images.at(culled) = renderScene(*device, *renderer, world, nullptr);
                stats.at(culled) = renderer->stats();
            }
            CHECK(images[0] == images[1]);
            CHECK(stats[1].visible == stats[0].visible);
            CHECK(stats[1].shadowCasters > 0);
            CHECK(stats[1].shadowCasters < stats[0].shadowCasters * 3 / 4);
            CHECK(stats[1].pointShadowCasters > 0);
            CHECK(stats[1].pointShadowCasters < stats[0].pointShadowCasters * 3 / 4);
        }
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("casters of a point light draw a coarser level whose shadow looks the same")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = fogTarget(Vec3(0.02f));
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        // Finely divided balls between the lamp and the floor.
        MeshData ball = makeSphere(0.5f, 96, 48);
        generateLods(ball);
        REQUIRE(ball.submeshes[0].lodCount == 3);
        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(40.0f, 1), "Ground"), 0, MaterialHandle{}});
        const MeshHandle mesh = resources.createMesh(ball, "Ball");
        std::array<Entity, 3> balls{};
        for (usize i = 0; i < balls.size(); ++i)
        {
            Transform place;
            place.position = Vec3(static_cast<f32>(i) * 1.6f - 1.6f, -0.4f, -0.5f);
            balls.at(i) = world.create(place, RenderMesh{mesh, 0, MaterialHandle{}});
        }
        Transform lampTransform;
        lampTransform.position = Vec3(0.4f, 3.0f, 0.5f);
        const Entity lamp = world.create(lampTransform, shadowedLamp());

        const auto draw = [&](f32 texels, f32 cameraPixels) {
            ShadowSettings shadows = renderer->shadowSettings();
            shadows.pointLodTexels = texels;
            renderer->setShadowSettings(shadows);
            renderer->resetTemporalHistory();
            return renderScene(*device, *renderer, world, nullptr, {.lodPixelError = cameraPixels});
        };
        const std::vector<u8> full = draw(0.0f, 0.01f);
        const RenderStats before = renderer->stats();
        const std::vector<u8> coarse = draw(ShadowSettings{}.pointLodTexels, 0.01f);
        const RenderStats after = renderer->stats();
        CHECK(after.pointShadowCasters == before.pointShadowCasters);
        CHECK(after.pointShadowTriangles < before.pointShadowTriangles / 2);
        CHECK(after.lodInstances == before.lodInstances); // the camera's levels stay
        // The simpler outline may move a few pixels of the soft edge by a fraction of a texel.
        int largest = 0;
        u32 different = 0;
        for (usize i = 0; i < full.size(); ++i)
        {
            largest = std::max(largest, std::abs(int{full.at(i)} - int{coarse.at(i)}));
            different += std::abs(int{full.at(i)} - int{coarse.at(i)}) > 4 ? 1u : 0u;
        }
        CHECK(largest <= 40);
        CHECK(different <= 12); // channels, so at most four pixels

        // The camera cross-fades from full detail to its next level; the light, coarser than both, draws one
        // copy.
        const LodOptions fade{.lodPixelError = 0.1f, .lodFadeSeconds = 1.0f, .deltaSeconds = 0.25f};
        static_cast<void>(renderScene(*device, *renderer, world, nullptr, fade));
        CHECK(renderer->stats().lodFades > 0);
        CHECK(renderer->stats().pointShadowCasters == after.pointShadowCasters);
        CHECK(renderer->stats().pointShadowTriangles == after.pointShadowTriangles);

        // Where the camera already sees a coarser level, the light draws that one.
        static_cast<void>(draw(0.0f, 1000.0f));
        const u64 cameraLevels = renderer->stats().pointShadowTriangles;
        CHECK(cameraLevels <= after.pointShadowTriangles);
        static_cast<void>(draw(ShadowSettings{}.pointLodTexels, 1000.0f));
        CHECK(renderer->stats().pointShadowTriangles == cameraLevels);

        // Full detail when levels are off, for the view or for one renderer.
        static_cast<void>(draw(ShadowSettings{}.pointLodTexels, 0.0f));
        CHECK(renderer->stats().pointShadowTriangles == before.pointShadowTriangles);
        for (const Entity entity : balls)
        {
            world.get<RenderMesh>(entity).lodBias = 0.0f;
        }
        static_cast<void>(draw(ShadowSettings{}.pointLodTexels, 1.0f));
        CHECK(renderer->stats().pointShadowTriangles == before.pointShadowTriangles);
        world.destroy(lamp);
        static_cast<void>(draw(ShadowSettings{}.pointLodTexels, 1.0f));
        CHECK(renderer->stats().pointShadowTriangles == 0);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("a large caster around a point light is drawn in parts with the same shadow")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = fogTarget(Vec3(0.02f));
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        // A ring of finely divided balls around the lamp in one mesh, like a tree over a lantern: whole, and
        // cut into submeshes that are too small to be split.
        MeshData ring;
        for (u32 i = 0; i < 8; ++i)
        {
            const f32 angle = static_cast<f32>(i) * 0.7853982f + 0.2f;
            const MeshData ball = makeSphere(0.35f, 48, 24);
            const auto first = static_cast<u32>(ring.vertices.size());
            for (Vertex vertex : ball.vertices)
            {
                vertex.position += Vec3(std::cos(angle), 0.4f, std::sin(angle)) * 1.5f;
                ring.vertices.push_back(vertex);
            }
            for (const u32 index : ball.indices)
            {
                ring.indices.push_back(first + index);
            }
        }
        const auto indices = static_cast<u32>(ring.indices.size());
        ring.submeshes.resize(1);
        ring.submeshes[0].indexCount = indices;
        ring.computeBounds();
        MeshData cut = ring;
        cut.submeshes.clear();
        for (u32 first = 0; first < indices; first += 768)
        {
            Submesh& piece = cut.submeshes.emplace_back();
            piece.indexOffset = first;
            piece.indexCount = std::min(indices - first, 768u);
        }
        cut.computeBounds();

        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(40.0f, 1), "Ground"), 0, MaterialHandle{}});
        world.query<RenderMesh>().each([](RenderMesh& mesh) { mesh.flags = RenderMesh::kVisible; });
        Transform place;
        place.position = Vec3(0.0f, -0.2f, 0.0f);
        place.rotation = glm::angleAxis(0.3f, Vec3(0.0f, 1.0f, 0.0f));
        place.scale = Vec3(1.1f, 0.9f, 1.2f);
        const Entity whole =
            world.create(place, RenderMesh{resources.createMesh(ring, "Ring"), 0, MaterialHandle{}});
        const Entity lamp = world.create(Transform{}, shadowedLamp());
        const MeshHandle parts = resources.createMesh(cut, "Cut ring");

        for (const Vec3 at : {Vec3(0.1f, 0.6f, 0.2f), Vec3(0.4f, 1.6f, 3.5f), Vec3(-2.5f, 0.8f, 0.3f)})
        {
            CAPTURE(at.x);
            world.get<Transform>(lamp).position = at;
            const std::vector<u8> split = renderScene(*device, *renderer, world, nullptr);
            const RenderStats stats = renderer->stats();
            // Drawn whole, the ring, the only caster, would cost all its triangles in every face it touches.
            CHECK(stats.pointShadowTriangles > 0);
            CHECK(stats.pointShadowTriangles < u64{stats.pointShadowCasters} * (indices / 3) / 2);

            std::vector<Entity> pieces;
            for (u32 i = 0; i < cut.submeshes.size(); ++i)
            {
                pieces.push_back(world.create(place, RenderMesh{parts, i, MaterialHandle{}}));
            }
            world.get<RenderMesh>(whole).flags = 0;
            CHECK(split == renderScene(*device, *renderer, world, nullptr));
            world.get<RenderMesh>(whole).flags = RenderMesh{}.flags;
            for (const Entity piece : pieces)
            {
                world.destroy(piece);
            }
        }
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("instances of a middle-sized mesh share the draw calls of a point light's faces")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = fogTarget(Vec3(0.02f));
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(40.0f, 1), "Ground"), 0, MaterialHandle{}});
        world.query<RenderMesh>().each([](RenderMesh& mesh) { mesh.flags = RenderMesh::kVisible; });
        const MeshHandle rock = resources.createMesh(makeSphere(0.2f, 28, 14), "Rock"); // 784 triangles
        for (u32 i = 0; i < 36; ++i)
        {
            Transform place;
            place.position = Vec3(static_cast<f32>(i % 6) - 2.5f, -0.8f, static_cast<f32>(i / 6) - 4.5f);
            world.create(place, RenderMesh{rock, 0, MaterialHandle{}});
        }
        Transform lamp;
        lamp.position = Vec3(0.0f, 1.0f, -1.5f);
        world.create(lamp, shadowedLamp());
        static_cast<void>(renderScene(*device, *renderer, world, nullptr));
        const RenderStats& stats = renderer->stats();
        CHECK(stats.pointShadowCasters >= 36);
        // Only a rock at the edge of a face, most of which the face does not need, leaves its batch.
        CHECK(stats.pointShadowTriangles <= u64{stats.pointShadowCasters} * 784);
        CHECK(stats.pointShadowDrawCalls * 4 <= stats.pointShadowCasters);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("cached cascades draw what changed and show the shadows of an uncached renderer")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = fogTarget(Vec3(0.02f));
        desc.shadows.maxDistance = 40.0f;
        auto cached = SceneRenderer::create(*device, resources, desc);
        desc.shadows.caching = false;
        auto plain = SceneRenderer::create(*device, resources, desc);
        REQUIRE(cached != nullptr);
        REQUIRE(plain != nullptr);

        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(80.0f, 1), "Ground"), 0, MaterialHandle{}});
        const MeshHandle cube = resources.createMesh(makeCube(0.7f), "Block");
        std::vector<Entity> blocks;
        for (i32 x = -8; x <= 8; ++x)
        {
            for (i32 z = -8; z <= 8; ++z)
            {
                Transform place;
                place.position =
                    Vec3(static_cast<f32>(x) * 2.0f + 0.7f, static_cast<f32>((x * 5 + z * 3) & 3),
                         static_cast<f32>(z) * 2.0f + 0.3f);
                blocks.push_back(world.create(place, RenderMesh{cube, 0, MaterialHandle{}}));
            }
        }
        const Entity mover = blocks.at(17 * 6 + 8);
        Transform sunTransform;
        sunTransform.rotation =
            glm::quatLookAt(glm::normalize(Vec3(-0.6f, -0.8f, -0.3f)), Vec3(0.0f, 1.0f, 0.0f));
        const Entity sun = world.create(sunTransform, DirectionalLight{Vec3(1.0f), 2.0f});

        LodOptions view;
        // Renders a frame with both and returns how many pixels differ visibly. The caches rasterize with
        // other matrices, so single pixels on shadow edges may differ.
        const auto differences = [&] {
            const std::vector<u8> a = renderScene(*device, *cached, world, nullptr, view);
            const std::vector<u8> b = renderScene(*device, *plain, world, nullptr, view);
            u32 count = 0;
            for (usize i = 0; i < a.size(); i += 4)
            {
                count += std::abs(static_cast<int>(a[i]) - static_cast<int>(b[i])) > 12 ? 1u : 0u;
            }
            return count;
        };
        constexpr u32 kFewPixels = kSize * kSize / 200;

        // Everything is still after a few frames; then the cascades cost nothing while nothing changes.
        for (u32 i = 0; i < 12; ++i)
        {
            CHECK(differences() <= kFewPixels);
        }
        CHECK(cached->stats().cachedShadowCasters == blocks.size() + 1);
        CHECK(cached->stats().shadowCasters == 0);
        CHECK(cached->stats().shadowDrawCalls == 0);
        CHECK(plain->stats().cachedShadowCasters == 0);
        CHECK(plain->stats().shadowCasters > 100);

        // A walk with turns draws a part of the casters.
        u32 cachedCasters = 0;
        u32 plainCasters = 0;
        for (u32 i = 0; i < 40; ++i)
        {
            view.camera += Vec3(0.09f, 0.0f, -0.07f);
            view.yaw += i < 20 ? 0.02f : -0.03f;
            CAPTURE(i);
            CHECK(differences() <= kFewPixels);
            cachedCasters += cached->stats().shadowCasters;
            plainCasters += plain->stats().shadowCasters;
        }
        CHECK(cachedCasters < plainCasters / 2);

        // A block that moves leaves the caches, is drawn every frame and comes back when it stops; hiding and
        // destroying blocks removes their shadows.
        view = LodOptions{};
        static_cast<void>(differences());
        for (u32 i = 0; i < 6; ++i)
        {
            world.get<Transform>(mover).position += Vec3(0.13f, 0.05f, 0.0f);
            CHECK(differences() <= kFewPixels);
            CHECK(cached->stats().cachedShadowCasters == blocks.size());
            CHECK(cached->stats().shadowCasters >= 1);
        }
        for (u32 i = 0; i < 12; ++i)
        {
            CHECK(differences() <= kFewPixels);
        }
        CHECK(cached->stats().cachedShadowCasters == blocks.size() + 1);
        CHECK(cached->stats().shadowCasters == 0);
        world.get<RenderMesh>(blocks.at(17 * 7 + 8)).flags &= ~RenderMesh::kCastShadows;
        world.destroy(blocks.at(17 * 8 + 7));
        world.emplace<Inactive>(blocks.at(17 * 9 + 6));
        CHECK(differences() <= kFewPixels);
        CHECK(cached->stats().cachedShadowCasters == blocks.size() - 2);
        CHECK(cached->stats().shadowCacheCasters > 0);
        CHECK(cached->stats().shadowCacheCasters < plain->stats().shadowCasters);

        // ShadowMobility::Moving is never cached.
        world.get<RenderMesh>(mover).flags |= RenderMesh::kShadowMoving;
        for (u32 i = 0; i < 12; ++i)
        {
            static_cast<void>(differences());
        }
        CHECK(cached->stats().cachedShadowCasters == blocks.size() - 3);
        CHECK(cached->stats().shadowCasters >= 1);

        // The shadows are those of the material a block has now, not of the one it was cached with.
        MaterialDesc first;
        const MaterialHandle replaced = resources.createMaterial(first);
        const auto paint = [&](MaterialHandle material, bool castShadows) {
            world.query<RenderMesh>().each([&](RenderMesh& renderer) {
                if (renderer.mesh == cube)
                {
                    renderer.material = material;
                    renderer.flags = castShadows ? renderer.flags | RenderMesh::kCastShadows
                                                 : renderer.flags & ~RenderMesh::kCastShadows;
                }
            });
        };
        paint(replaced, false);
        static_cast<void>(differences());
        paint(replaced, true);
        for (u32 i = 0; i < 12; ++i)
        {
            static_cast<void>(differences());
        }
        const u64 all = cached->stats().cachedShadowCasters;
        paint(MaterialHandle{}, true);
        CHECK(differences() <= kFewPixels);
        CHECK(cached->stats().cachedShadowCasters == all);
        first.parameters.alphaMode = AlphaMode::Mask;
        first.parameters.baseColorFactor.a = 0.0f;
        resources.updateMaterial(replaced, first);
        view.camera += Vec3(30.0f, 0.0f, 0.0f); // fills the caches again
        static_cast<void>(differences());
        view.camera -= Vec3(30.0f, 0.0f, 0.0f);
        CHECK(differences() <= kFewPixels);
        CHECK(cached->stats().cachedShadowCasters == all);

        // The sun moves on in small steps and stops: the shadows follow and end up exact.
        for (u32 i = 0; i < 30; ++i)
        {
            world.get<Transform>(sun).rotation =
                glm::angleAxis(0.0005f, Vec3(0.0f, 0.0f, 1.0f)) * world.get<Transform>(sun).rotation;
            static_cast<void>(differences());
        }
        for (u32 i = 0; i < 5; ++i)
        {
            static_cast<void>(differences());
        }
        CHECK(differences() <= kFewPixels);
        CHECK(cached->stats().shadowCacheCasters == 0);

        // During a zoom nothing is cached, since each frame has cascades of another size.
        for (u32 i = 0; i < 4; ++i)
        {
            view.fovY -= 0.04f;
            CHECK(differences() <= kFewPixels);
            CHECK(cached->stats().cachedShadowCasters == 0);
            CHECK(cached->stats().shadowCasters == plain->stats().shadowCasters);
        }
        CHECK(differences() <= kFewPixels);
        CHECK(cached->stats().cachedShadowCasters == all);

        // Without shadows, and with them again.
        world.get<DirectionalLight>(sun).castShadows = false;
        CHECK(differences() <= kFewPixels);
        CHECK(cached->stats().shadowCasters == 0);
        world.get<DirectionalLight>(sun).castShadows = true;
        for (u32 i = 0; i < 12; ++i)
        {
            CHECK(differences() <= kFewPixels);
        }
        CHECK(cached->stats().cachedShadowCasters == all);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("point light shadows go to the lights nearest the view, up to the budget of the settings")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = fogTarget(Vec3(0.02f));
        desc.shadows.pointResolution = 64;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(40.0f, 1), "Ground"), 0, MaterialHandle{}});
        // Six shadowed lights in view and one whose range lies behind the camera.
        for (u32 i = 0; i < 6; ++i)
        {
            Transform t;
            t.position = Vec3(-5.0f + 2.0f * static_cast<f32>(i), 1.0f, -2.0f - static_cast<f32>(i));
            world.create(t, shadowedLamp(4.0f));
        }
        Transform behind;
        behind.position = Vec3(0.0f, 0.0f, 30.0f);
        world.create(behind, shadowedLamp(4.0f));

        renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().shadowedPointLights == kMaxShadowedPointLights);
        CHECK(renderer->stats().lightsDropped == 0);

        ShadowSettings settings = renderer->shadowSettings();
        settings.pointLightCount = 2;
        renderer->setShadowSettings(settings);
        renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().shadowedPointLights == 2);

        settings.pointLightCount = 99; // clamped to kMaxShadowedPointLights
        renderer->setShadowSettings(settings);
        renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().shadowedPointLights == kMaxShadowedPointLights);

        settings.pointLightCount = 0;
        renderer->setShadowSettings(settings);
        renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().shadowedPointLights == 0);
        CHECK(renderer->stats().pointShadowDrawCalls == 0);

        settings.pointLightCount = kMaxShadowedPointLights;
        settings.enabled = false; // turns every shadow off
        renderer->setShadowSettings(settings);
        renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().shadowedPointLights == 0);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

namespace
{

// The pixel of world point @p point seen by the camera of renderScene().
UVec2 pixelOf(Vec3 point)
{
    const f32 depth = 5.0f - point.z;
    const f32 focal = 1.0f / std::tan(1.0471976f * 0.5f);
    const f32 x = (point.x * focal / depth * 0.5f + 0.5f) * static_cast<f32>(kSize);
    const f32 y = (0.5f - point.y * focal / depth * 0.5f) * static_cast<f32>(kSize);
    return UVec2(static_cast<u32>(x), static_cast<u32>(y));
}

} // namespace

TEST_CASE("hundreds of point lights each light their own surfaces through the light clusters")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        auto renderer = SceneRenderer::create(*device, resources, fogTarget(Vec3(0.0f)));
        REQUIRE(renderer != nullptr);

        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(40.0f, 1), "Ground"), 0, MaterialHandle{}});
        // A grid of small lamps just above the floor, far more than the old limit of 16: red and green
        // columns.
        struct Lamp
        {
            Vec3 floor;
            bool red;
        };
        std::vector<Lamp> lamps;
        for (i32 row = 0; row < 6; ++row)
        {
            for (i32 column = -2; column <= 2; ++column)
            {
                const Vec3 floor(static_cast<f32>(column) * 0.5f, -1.0f, 2.5f - static_cast<f32>(row) * 0.5f);
                const bool red = (column & 1) == 0;
                Transform at;
                at.position = floor + Vec3(0.0f, 0.15f, 0.0f);
                world.create(at,
                             PointLight{red ? Vec3(1.0f, 0.0f, 0.0f) : Vec3(0.0f, 1.0f, 0.0f), 0.5f, 0.45f});
                lamps.push_back({floor, red});
            }
        }
        // Hundreds more far down the floor and some behind the camera, which reach no pixel of the view.
        for (u32 i = 0; i < 400; ++i)
        {
            Transform at;
            at.position = Vec3(static_cast<f32>(i % 20) - 10.0f, -0.9f, -60.0f - static_cast<f32>(i / 20));
            world.create(at, PointLight{Vec3(0.0f, 0.0f, 1.0f), 0.5f, 0.3f});
            at.position.z = 40.0f + static_cast<f32>(i % 7);
            world.create(at, PointLight{Vec3(1.0f), 0.5f, 0.3f});
        }

        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().localLights == lamps.size() + 400);
        CHECK(renderer->stats().lightsDropped == 0);
        CHECK(renderer->stats().clusterLightsDropped == 0);
        for (const Lamp& lamp : lamps)
        {
            const UVec2 pixel = pixelOf(lamp.floor);
            const Rgb color = pixelAt(pixels, pixel.x, pixel.y);
            INFO("lamp at ", lamp.floor.x, ", ", lamp.floor.z, ": ", color.r, " ", color.g, " ", color.b);
            if (lamp.red)
            {
                CHECK(color.r > 60);
                CHECK(color.g < color.r / 3);
            }
            else
            {
                CHECK(color.g > 60);
                CHECK(color.r < color.g / 3);
            }
        }
        const UVec2 empty = pixelOf(Vec3(0.0f, -1.0f, -10.0f));
        CHECK(brightness(pixelAt(pixels, empty.x, empty.y)) < 10);

        // The light complexity view shows the lamps' clusters in colour and the unlit floor in black.
        renderer->setDebugView(RenderDebugView::LightComplexity);
        pixels = renderScene(*device, *renderer, world, nullptr);
        const UVec2 lit = pixelOf(lamps[10].floor);
        CHECK(brightness(pixelAt(pixels, lit.x, lit.y)) > 60);
        CHECK(brightness(pixelAt(pixels, empty.x, empty.y)) == 0);
        renderer->setDebugView(RenderDebugView::Lit);

        // Beyond kMaxLocalLights visible lights the first ones found are kept and the rest counted.
        for (u32 i = 0; i < SceneRenderer::kMaxLocalLights; ++i)
        {
            Transform at;
            at.position = Vec3(static_cast<f32>(i % 32) - 16.0f, -0.9f, -80.0f - static_cast<f32>(i / 32));
            world.create(at, PointLight{Vec3(0.0f, 0.0f, 1.0f), 0.5f, 0.3f});
        }
        renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().localLights == SceneRenderer::kMaxLocalLights);
        CHECK(renderer->stats().lightsDropped == lamps.size() + 400);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("a spot light lights a cone along its -z axis that fades between its inner and outer angles")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        auto renderer = SceneRenderer::create(*device, resources, fogTarget(Vec3(0.0f)));
        REQUIRE(renderer != nullptr);

        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        world.create(ground,
                     RenderMesh{resources.createMesh(makePlane(40.0f, 1), "Ground"), 0, MaterialHandle{}});
        // Pointing straight down from 2 m above the floor: the cone of 0.3 rad reaches 0.62 m from its
        // centre.
        Transform lampTransform;
        lampTransform.position = Vec3(0.0f, 1.0f, 0.0f);
        lampTransform.rotation = glm::angleAxis(-std::numbers::pi_v<f32> * 0.5f, Vec3(1.0f, 0.0f, 0.0f));
        const Entity lamp = world.create(lampTransform, SpotLight{Vec3(1.0f), 20.0f, 6.0f, 0.2f, 0.3f});

        const UVec2 centre = pixelOf(Vec3(0.0f, -1.0f, 0.0f));
        const UVec2 edge = pixelOf(Vec3(0.5f, -1.0f, 0.0f)); // between the inner (0.41 m) and outer angles
        const UVec2 outside = pixelOf(Vec3(1.2f, -1.0f, 0.0f));
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().localLights == 1);
        const int full = pixelAt(pixels, centre.x, centre.y).r;
        const int fading = pixelAt(pixels, edge.x, edge.y).r;
        CHECK(full > 100);
        CHECK(fading > 5);
        CHECK(fading < full);
        CHECK(pixelAt(pixels, outside.x, outside.y).r == 0);

        // Turned towards the sky, it lights nothing of the floor; a point light there lights it all around.
        world.get<Transform>(lamp).rotation =
            glm::angleAxis(std::numbers::pi_v<f32> * 0.5f, Vec3(1.0f, 0.0f, 0.0f));
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, centre.x, centre.y).r == 0);
        world.remove<SpotLight>(lamp);
        world.emplace<PointLight>(lamp, PointLight{Vec3(1.0f), 20.0f, 6.0f});
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, outside.x, outside.y).r > 20);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("glossy surfaces reflect what the camera saw on screen and keep the environment elsewhere")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        auto renderer = SceneRenderer::create(*device, resources, fogTarget(Vec3(0.0f)));
        REQUIRE(renderer != nullptr);

        // A mirror-like floor and a glowing red block above it; the camera sees the block's reflection at the
        // floor point (0, -1, 1).
        World world;
        Transform ground;
        ground.position = Vec3(0.0f, -1.0f, 0.0f);
        MaterialDesc mirror;
        mirror.parameters.baseColorFactor = Vec4(1.0f);
        mirror.parameters.metallicFactor = 1.0f;
        mirror.parameters.roughnessFactor = 0.05f;
        const Entity floor =
            world.create(ground, RenderMesh{resources.createMesh(makePlane(40.0f, 1), "Ground"), 0,
                                            resources.createMaterial(mirror)});
        MaterialDesc glow;
        glow.parameters.baseColorFactor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        glow.parameters.emissiveFactor = Vec3(4.0f, 0.0f, 0.0f);
        Transform block;
        block.position = Vec3(0.0f, 0.0f, -3.0f);
        world.create(block, RenderMesh{resources.createMesh(makeCube(1.0f), "Block"), 0,
                                       resources.createMaterial(glow)});

        const UVec2 reflection = pixelOf(Vec3(0.0f, -1.0f, 1.0f));
        const UVec2 aside = pixelOf(Vec3(1.5f, -1.0f, 1.0f));
        // The first frame has no previous colour to reflect; the second reflects the block.
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, reflection.x, reflection.y).r < 10);
        pixels = renderScene(*device, *renderer, world, nullptr);
        const Rgb reflected = pixelAt(pixels, reflection.x, reflection.y);
        INFO("reflection ", reflected.r, " ", reflected.g, " ", reflected.b);
        CHECK(reflected.r > 80);
        CHECK(reflected.g < 20);
        CHECK(brightness(pixelAt(pixels, aside.x, aside.y)) < 10);

        // Rough surfaces keep the environment's reflection only.
        MaterialDesc rough = mirror;
        rough.parameters.roughnessFactor = 0.8f;
        world.get<RenderMesh>(floor).material = resources.createMaterial(rough);
        renderScene(*device, *renderer, world, nullptr);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, reflection.x, reflection.y).r < 10);

        // Turned off, the mirror reflects the (black) environment.
        world.get<RenderMesh>(floor).material = resources.createMaterial(mirror);
        PostProcessSettings post = renderer->postProcessSettings();
        post.reflections.enabled = false;
        renderer->setPostProcessSettings(post);
        renderScene(*device, *renderer, world, nullptr);
        pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(pixelAt(pixels, reflection.x, reflection.y).r < 10);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}

TEST_CASE("volumetric fog around a shadowed point light stays dark where casters block the light")
{
    auto device = RenderDevice::create(headless());
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc = fogTarget(Vec3(0.0f));
        desc.shadows.pointResolution = 256;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        // A lamp in fog under a wide roof at y = 0.5 (culled from below): the air above the roof gets no
        // light.
        World world;
        Transform roof;
        roof.position = Vec3(0.0f, 0.5f, 0.0f);
        world.create(roof,
                     RenderMesh{resources.createMesh(makePlane(200.0f, 1), "Roof"), 0, MaterialHandle{}});
        const Entity lamp = world.create(Transform{}, shadowedLamp(8.0f));
        VolumetricFog fog = evenFog(0.08f);
        fog.maxDistance = 30.0f;
        fog.anisotropy = 0.0f;
        world.create(fog);

        constexpr u32 kAboveY = 6;
        constexpr u32 kCenterY = 32;
        renderer->resetTemporalHistory();
        std::vector<u8> pixels = renderScene(*device, *renderer, world, nullptr);
        CHECK(renderer->stats().shadowedPointLights == 1);
        const int above = brightness(pixelAt(pixels, 32, kAboveY));
        const int center = brightness(pixelAt(pixels, 32, kCenterY));

        world.get<PointLight>(lamp).castShadows = false;
        renderer->resetTemporalHistory();
        pixels = renderScene(*device, *renderer, world, nullptr);
        const int aboveOpen = brightness(pixelAt(pixels, 32, kAboveY));
        const int centerOpen = brightness(pixelAt(pixels, 32, kCenterY));
        CHECK(aboveOpen > 30);
        CHECK(above < aboveOpen / 2);
        CHECK(center > centerOpen * 3 / 4); // the air around the lamp, below the roof, stays lit
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}
