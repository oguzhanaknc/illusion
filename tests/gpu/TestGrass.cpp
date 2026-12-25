// Grass placed by the GPU (ADR 0076): where the tufts stand, how they thin out, and that the image does not
// depend on how they are culled and drawn.

#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/RenderAssets.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <doctest/doctest.h>

#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

using namespace illusion;

namespace
{

constexpr u32 kSize = 128;

// A renderer without effects that would blur or light the image: green tufts over a red ground, seen with
// RenderDebugView::Albedo.
struct Fixture
{
    explicit Fixture(SceneRendererDesc desc = {})
    {
        RenderDeviceDesc deviceDesc;
        deviceDesc.headless = true;
        deviceDesc.validation = ValidationMode::Enabled;
        device = RenderDevice::create(deviceDesc);
        REQUIRE(device != nullptr);
        resources = std::make_unique<RenderResources>(*device);
        desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
        desc.clearColor = Vec4(0.0f, 0.0f, 0.0f, 1.0f);
        desc.post.bloom.enabled = false;
        desc.post.ambientOcclusion.enabled = false;
        desc.post.temporalAntiAliasing.enabled = false;
        desc.entityIds = true;
        renderer = SceneRenderer::create(*device, *resources, desc);
        REQUIRE(renderer != nullptr);
        renderer->setDebugView(RenderDebugView::Albedo);
        // A post of 10 x 40 x 10 cm that stands on its origin.
        MeshData post = makeCube(1.0f);
        for (Vertex& vertex : post.vertices)
        {
            vertex.position =
                Vec3(vertex.position.x * 0.1f, (vertex.position.y + 0.5f) * 0.4f, vertex.position.z * 0.1f);
        }
        post.computeBounds();
        tuft = resources->createMesh(post, "Tuft");
        green = material(Vec4(0.0f, 1.0f, 0.0f, 1.0f));
        red = material(Vec4(1.0f, 0.0f, 0.0f, 1.0f));
        blue = material(Vec4(0.0f, 0.0f, 1.0f, 1.0f));
    }

    ~Fixture() { CHECK(device->validationErrorCount() == 0); }

    MaterialHandle material(Vec4 color)
    {
        MaterialDesc desc;
        desc.parameters.baseColorFactor = color;
        return resources->createMaterial(desc);
    }

    // A ground of @p size metres around the origin.
    Entity ground(f32 size, const Transform& transform = {})
    {
        return world.create(transform,
                            RenderMesh{resources->createMesh(makePlane(size, 8), "Ground"), 0, red});
    }

    Entity grass(Entity on, const Grass& settings)
    {
        Grass placed = settings;
        placed.ground = on;
        return world.create(placed, RenderGrass{tuft, green});
    }

    // Looks down on @p size metres around @p center, or from @p center with a perspective camera.
    std::vector<u8> look(Vec3 center, f32 size)
    {
        Transform transform;
        transform.position = center + Vec3(0.0f, 20.0f, 0.0f);
        transform.rotation = glm::angleAxis(-1.5707963f, Vec3(1.0f, 0.0f, 0.0f));
        Camera camera;
        camera.projection = CameraProjection::Orthographic;
        camera.orthoHeight = size;
        camera.farPlane = 100.0f;
        return render(transform, camera);
    }
    std::vector<u8> walk(Vec3 eye, f32 pitch = -0.15f)
    {
        Transform transform;
        transform.position = eye;
        transform.rotation = glm::angleAxis(pitch, Vec3(1.0f, 0.0f, 0.0f));
        return render(transform, Camera{});
    }

    std::vector<u8> render(const Transform& transform, const Camera& camera)
    {
        nvrhi::IDevice* gpu = device->device();
        nvrhi::TextureDesc targetDesc;
        targetDesc.width = kSize;
        targetDesc.height = kSize;
        targetDesc.format = nvrhi::Format::RGBA8_UNORM;
        targetDesc.isRenderTarget = true;
        targetDesc.debugName = "Grass test target";
        targetDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
        const nvrhi::TextureHandle target = gpu->createTexture(targetDesc);
        targetDesc.isRenderTarget = false;
        const nvrhi::StagingTextureHandle readback =
            gpu->createStagingTexture(targetDesc, nvrhi::CpuAccessMode::Read);
        const RenderView view = RenderView::fromCamera(transform, camera, 1.0f);
        const nvrhi::CommandListHandle commands = gpu->createCommandList();
        commands->open();
        renderer->render(commands, target, world, view, nullptr);
        commands->copyTexture(readback, nvrhi::TextureSlice(), target, nvrhi::TextureSlice());
        nvrhi::ITexture* idTarget = renderer->viewTargets().ids;
        const nvrhi::StagingTextureHandle idReadback =
            gpu->createStagingTexture(idTarget->getDesc(), nvrhi::CpuAccessMode::Read);
        commands->copyTexture(idReadback, nvrhi::TextureSlice(), idTarget, nvrhi::TextureSlice());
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
        const auto* idBytes = static_cast<const u8*>(
            gpu->mapStagingTexture(idReadback, nvrhi::TextureSlice(), nvrhi::CpuAccessMode::Read, &rowPitch));
        ids.resize(static_cast<usize>(kSize) * kSize);
        for (u32 y = 0; y < kSize; ++y)
        {
            std::memcpy(ids.data() + static_cast<usize>(y) * kSize, idBytes + y * rowPitch,
                        kSize * sizeof(UVec2));
        }
        gpu->unmapStagingTexture(idReadback);
        return pixels;
    }

    std::unique_ptr<RenderDevice> device;
    std::unique_ptr<RenderResources> resources;
    std::unique_ptr<SceneRenderer> renderer;
    World world;
    std::vector<UVec2> ids; // of the last image: Entity index and generation
    MeshHandle tuft;
    MaterialHandle green;
    MaterialHandle red;
    MaterialHandle blue;
};

bool isGreen(const std::vector<u8>& pixels, u32 x, u32 y)
{
    const u8* p = pixels.data() + (static_cast<usize>(y) * kSize + x) * 4;
    return p[1] > 100 && p[0] < 50;
}

// Green pixels with x in [left, right).
u32 greenPixels(const std::vector<u8>& pixels, u32 left = 0, u32 right = kSize)
{
    u32 count = 0;
    for (u32 y = 0; y < kSize; ++y)
    {
        for (u32 x = left; x < right; ++x)
        {
            count += isGreen(pixels, x, y) ? 1u : 0u;
        }
    }
    return count;
}

u32 differentPixels(const std::vector<u8>& a, const std::vector<u8>& b)
{
    u32 count = 0;
    for (usize i = 0; i < a.size(); i += 4)
    {
        count += std::abs(a[i] - b[i]) + std::abs(a[i + 1] - b[i + 1]) + std::abs(a[i + 2] - b[i + 2]) > 6
                     ? 1u
                     : 0u;
    }
    return count;
}

// Everything drawn, at one size and upright.
Grass plain(f32 density)
{
    Grass grass;
    grass.density = density;
    grass.distance = 200.0f;
    grass.fullDistance = 200.0f;
    grass.minScale = 1.0f;
    grass.maxScale = 1.0f;
    grass.alignToGround = 0.0f;
    return grass;
}

} // namespace

TEST_CASE("grass covers its ground at the asked density and stands still under a moving camera")
{
    Fixture fixture;
    const Entity ground = fixture.ground(8.0f);
    const Entity meadow = fixture.grass(ground, plain(4.0f));
    const std::vector<u8> above = fixture.look(Vec3(0.0f), 16.0f);
    CHECK(fixture.renderer->stats().grassFields == 1);
    // Half a texel of the ground's maps is lost at its edge.
    CHECK(fixture.renderer->readGrassInstances() > 235);
    CHECK(fixture.renderer->readGrassInstances() <= 256);
    CHECK(greenPixels(above) > 80);
    // Nothing grows beside the ground, which covers the middle half of the image.
    CHECK(greenPixels(above, 0, kSize / 4 - 1) == 0);
    CHECK(greenPixels(above, kSize * 3 / 4 + 1, kSize) == 0);
    // One metre is eight pixels: the same tufts, moved.
    const std::vector<u8> moved = fixture.look(Vec3(2.0f, 0.0f, 0.0f), 16.0f);
    u32 different = 0;
    for (u32 y = 0; y < kSize; ++y)
    {
        for (u32 x = 0; x + 16 < kSize; ++x)
        {
            different += isGreen(moved, x, y) != isGreen(above, x + 16, y) ? 1u : 0u;
        }
    }
    CHECK(different == 0);

    // Another seed is another arrangement; hidden grass is none.
    fixture.world.get<Grass>(meadow).seed = 7;
    CHECK(differentPixels(fixture.look(Vec3(0.0f), 16.0f), above) > 100);
    fixture.world.get<Grass>(meadow).seed = 0;
    CHECK(differentPixels(fixture.look(Vec3(0.0f), 16.0f), above) == 0);
    fixture.world.get<Grass>(meadow).visible = false;
    CHECK(greenPixels(fixture.look(Vec3(0.0f), 16.0f)) == 0);
    CHECK(fixture.renderer->readGrassInstances() == 0);
    CHECK(fixture.renderer->stats().grassFields == 0);
}

TEST_CASE("grass follows the height, the slope and the vertex colours of its ground")
{
    Fixture fixture;
    SUBCASE("height, of the ground and its children")
    {
        const Entity ground = fixture.world.create(Transform{});
        Transform terrace;
        terrace.position = Vec3(-2.0f, 1.0f, 0.0f);
        const Entity high = fixture.ground(4.0f, terrace);
        terrace.position = Vec3(2.0f, -1.0f, 0.0f);
        const Entity low = fixture.ground(4.0f, terrace);
        REQUIRE(setParent(fixture.world, high, ground).hasValue());
        REQUIRE(setParent(fixture.world, low, ground).hasValue());
        static_cast<void>(fixture.grass(ground, plain(16.0f)));
        // From the side, 8 pixels per metre.
        Transform side;
        side.position = Vec3(0.0f, 0.0f, 20.0f);
        Camera camera;
        camera.projection = CameraProjection::Orthographic;
        camera.orthoHeight = 16.0f;
        const std::vector<u8> pixels = fixture.render(side, camera);
        const auto rows = [&](u32 left, u32 right) {
            UVec2 range(kSize, 0);
            for (u32 y = 0; y < kSize; ++y)
            {
                for (u32 x = left; x < right; ++x)
                {
                    if (isGreen(pixels, x, y))
                    {
                        range = UVec2(std::min(range.x, y), std::max(range.y, y));
                    }
                }
            }
            return range;
        };
        // Tufts 0.4 m high from +1 m and from -1 m: rows 64 - 11.2 to 64 - 8 and 64 + 4.8 to 64 + 8.
        const UVec2 upper = rows(0, 64);
        const UVec2 lower = rows(64, 128);
        CHECK(upper.x == 53);
        CHECK(upper.y == 55);
        CHECK(lower.x == 69);
        CHECK(lower.y == 71);
        // A ground that moves takes its grass along.
        fixture.world.get<Transform>(high).position.y = 2.0f;
        const std::vector<u8> raised = fixture.render(side, camera);
        CHECK(isGreen(raised, 40, 46));
        CHECK_FALSE(isGreen(raised, 40, 54));
    }
    SUBCASE("slope")
    {
        Transform slope;
        slope.rotation = glm::angleAxis(0.6f, Vec3(0.0f, 0.0f, 1.0f));
        const Entity ground = fixture.ground(8.0f, slope);
        const Entity meadow = fixture.grass(ground, plain(4.0f));
        CHECK(greenPixels(fixture.look(Vec3(0.0f), 16.0f)) > 50);
        fixture.world.get<Grass>(meadow).slopeLimit = 0.55f;
        CHECK(greenPixels(fixture.look(Vec3(0.0f), 16.0f)) == 0);
        CHECK(fixture.renderer->readGrassInstances() == 0);
    }
    SUBCASE("vertex colours")
    {
        // Two quads: green 0 on the left, green 1 on the right.
        MeshData mesh = makePlane(8.0f, 2);
        mesh.colors.assign(mesh.vertices.size(), 0xFF0000FFu);
        for (usize i = 0; i < mesh.vertices.size(); ++i)
        {
            mesh.colors[i] = mesh.vertices[i].position.x > -0.1f ? 0xFF00FF00u : 0xFF0000FFu;
        }
        const Entity ground = fixture.world.create(
            Transform{}, RenderMesh{fixture.resources->createMesh(mesh, "Painted"), 0, fixture.red});
        Grass settings = plain(8.0f);
        settings.densitySource = GrassDensity::VertexGreen;
        const Entity meadow = fixture.grass(ground, settings);
        const std::vector<u8> pixels = fixture.look(Vec3(0.0f), 16.0f);
        CHECK(greenPixels(pixels, 0, 36) <= 6);
        const u32 right = greenPixels(pixels, 64, 96);
        CHECK(right > 100);
        // The density rises across the left half.
        CHECK(greenPixels(pixels, 32, 64) < right * 7 / 10);
        CHECK(greenPixels(pixels, 32, 64) > right * 3 / 10);
        fixture.world.get<Grass>(meadow).densitySource = GrassDensity::VertexBlue;
        CHECK(greenPixels(fixture.look(Vec3(0.0f), 16.0f)) == 0);
    }
}

TEST_CASE("distant grass thins out while it covers the ground as before")
{
    Fixture fixture;
    const Entity ground = fixture.ground(120.0f);
    Grass settings = plain(16.0f);
    settings.distance = 50.0f;
    settings.fullDistance = 50.0f;
    const Entity meadow = fixture.grass(ground, settings);
    const Vec3 eye(0.0f, 4.0f, 0.0f);
    const std::vector<u8> full = fixture.walk(eye);
    const u32 all = fixture.renderer->readGrassInstances();
    fixture.world.get<Grass>(meadow).fullDistance = 12.0f;
    const std::vector<u8> thinned = fixture.walk(eye);
    const u32 kept = fixture.renderer->readGrassInstances();
    CHECK(all > 5000);
    CHECK(kept < all * 6 / 10);
    CHECK(greenPixels(thinned) > greenPixels(full) * 8 / 10);
    CHECK(greenPixels(thinned) < greenPixels(full) * 11 / 10);
    // No tuft appears or vanishes at once: a small step changes few pixels.
    const u32 step = differentPixels(fixture.walk(eye + Vec3(0.0f, 0.0f, -0.02f)), thinned);
    fixture.world.get<Grass>(meadow).fullDistance = 50.0f;
    const u32 fullStep = differentPixels(fixture.walk(eye + Vec3(0.0f, 0.0f, -0.02f)), fixture.walk(eye));
    CHECK(step < fullStep * 3 / 2 + 20);
}

TEST_CASE("all grass is thinned evenly when there is no room for it")
{
    SceneRendererDesc desc;
    Grass settings = plain(16.0f);
    settings.distance = 50.0f;
    SUBCASE("little room")
    {
        desc.maxGrassInstances = 2000;
        Fixture fixture(desc);
        static_cast<void>(fixture.grass(fixture.ground(120.0f), settings));
        const std::vector<u8> first = fixture.walk(Vec3(0.0f, 4.0f, 0.0f));
        CHECK(fixture.renderer->readGrassInstances() < 2000);
        CHECK(fixture.renderer->readGrassInstances() > 300);
        CHECK(greenPixels(first) > 0);
        CHECK(differentPixels(fixture.walk(Vec3(0.0f, 4.0f, 0.0f)), first) == 0);
    }
    SUBCASE("seen as a whole from above")
    {
        desc.maxGrassInstances = 4000;
        Fixture fixture(desc);
        static_cast<void>(fixture.grass(fixture.ground(40.0f), plain(16.0f)));
        const std::vector<u8> first = fixture.look(Vec3(0.0f), 44.0f);
        // Room is left, so no tuft was refused by the order in which the GPU came to them.
        CHECK(fixture.renderer->readGrassInstances() < 4000);
        CHECK(fixture.renderer->readGrassInstances() > 3000);
        CHECK(differentPixels(fixture.look(Vec3(0.0f), 44.0f), first) == 0);
        static_cast<void>(fixture.walk(Vec3(0.0f, 15.0f, 0.0f), -1.5f));
        CHECK(fixture.renderer->readGrassInstances() < 4000);
    }
    SUBCASE("none")
    {
        desc.maxGrassInstances = 0;
        Fixture fixture(desc);
        static_cast<void>(fixture.grass(fixture.ground(120.0f), settings));
        CHECK(greenPixels(fixture.walk(Vec3(0.0f, 4.0f, 0.0f))) == 0);
    }
}

TEST_CASE("the nearest grass is drawn when a World has more of it than a frame holds")
{
    Fixture fixture;
    Grass settings = plain(4.0f);
    settings.distance = 30.0f;
    // Many meadows out of reach, then one around the camera.
    Transform away;
    for (u32 i = 0; i < 70; ++i)
    {
        away.position = Vec3(100.0f + 10.0f * static_cast<f32>(i), 0.0f, 0.0f);
        static_cast<void>(fixture.grass(fixture.ground(2.0f, away), settings));
    }
    const Entity near = fixture.ground(8.0f);
    static_cast<void>(fixture.grass(near, settings));
    CHECK(greenPixels(fixture.look(Vec3(0.0f, -15.0f, 0.0f), 16.0f)) > 80);
    CHECK(fixture.renderer->stats().grassFields == 1);
    // All of them in reach, still with the near one.
    fixture.world.query<Grass>().each([](Grass& grass) { grass.distance = 2000.0f; });
    CHECK(greenPixels(fixture.look(Vec3(0.0f, -15.0f, 0.0f), 16.0f)) > 80);
}

TEST_CASE("grass looks the same however it is culled and drawn, and hides behind walls")
{
    const auto scene = [](Fixture& fixture) {
        Grass settings = plain(6.0f);
        settings.distance = 40.0f;
        settings.fullDistance = 15.0f;
        const Entity meadow = fixture.grass(fixture.ground(100.0f), settings);
        Transform wall;
        wall.position = Vec3(-3.0f, 0.0f, -6.0f);
        wall.scale = Vec3(6.0f, 10.0f, 0.5f);
        fixture.world.create(
            wall, RenderMesh{fixture.resources->createMesh(makeCube(1.0f), "Wall"), 0, fixture.blue});
        return meadow;
    };
    const Vec3 eye(0.0f, 1.7f, 0.0f);
    std::vector<u8> culled;
    u32 drawn = 0;
    {
        Fixture fixture;
        const Entity meadow = scene(fixture);
        culled = fixture.walk(eye);
        drawn = fixture.renderer->readGrassInstances();
        REQUIRE(greenPixels(culled) > 300);
        fixture.renderer->setOcclusionCulling(false);
        const std::vector<u8> open = fixture.walk(eye);
        CHECK(differentPixels(open, culled) == 0);
        CHECK(drawn < fixture.renderer->readGrassInstances() * 3 / 4);
        // The tufts carry the Entity of their Grass.
        u32 wrong = 0;
        for (u32 i = 0; i < kSize * kSize; ++i)
        {
            const bool tuft = isGreen(open, i % kSize, i / kSize);
            wrong += tuft != (fixture.ids[i] == UVec2(meadow.index, meadow.generation)) ? 1u : 0u;
        }
        CHECK(wrong == 0);
    }
    SceneRendererDesc desc;
    desc.bindless = false;
    Fixture bound(desc);
    static_cast<void>(scene(bound));
    CHECK(differentPixels(bound.walk(eye), culled) == 0);
    CHECK(bound.renderer->readGrassInstances() == drawn);
}

TEST_CASE("distant tufts draw their coarser levels of detail")
{
    Fixture fixture;
    MeshData ball = makeSphere(0.3f, 32, 24);
    generateLods(ball);
    REQUIRE(ball.submeshes[0].lodCount > 0);
    fixture.tuft = fixture.resources->createMesh(ball, "Ball");
    // The debug view tints its colours with the base colour.
    fixture.green = fixture.material(Vec4(1.0f));
    fixture.red = fixture.green;
    Grass settings = plain(4.0f);
    settings.distance = 60.0f;
    const Entity meadow = fixture.grass(fixture.ground(150.0f), settings);
    fixture.renderer->setDebugView(RenderDebugView::LevelOfDetail);
    const auto coarse = [](const std::vector<u8>& pixels) {
        u32 count = 0;
        for (usize i = 0; i < pixels.size(); i += 4)
        {
            // Yellow to red: a level after the first, which is green, as the ground is.
            count += pixels[i] > 120 && pixels[i + 2] < 120 ? 1u : 0u;
        }
        return count;
    };
    CHECK(coarse(fixture.walk(Vec3(0.0f, 2.0f, 0.0f))) > 300);
    fixture.world.get<Grass>(meadow).lodBias = 0.0f;
    CHECK(coarse(fixture.walk(Vec3(0.0f, 2.0f, 0.0f))) == 0);
}

TEST_CASE("the resolver loads the mesh and the material of Grass")
{
    Fixture fixture;
    JobSystem jobs;
    VirtualFileSystem files;
    AssetStreamer streamer(files, jobs);
    RenderAssetCache cache(*fixture.resources, streamer);
    RenderAssetResolver resolver(cache);
    Grass settings = plain(4.0f);
    settings.mesh = AssetRef("builtin:/mesh/cube");
    settings.ground = fixture.ground(8.0f);
    const Entity meadow = fixture.world.create(settings);
    resolver.waitIdle(fixture.world);
    REQUIRE(fixture.world.has<RenderGrass>(meadow));
    CHECK(fixture.world.get<RenderGrass>(meadow).mesh.index != 0);
    CHECK(fixture.world.get<RenderGrass>(meadow).sourceKey != 0);
    static_cast<void>(fixture.look(Vec3(0.0f), 16.0f));
    CHECK(fixture.renderer->readGrassInstances() > 200);
    // Clearing the mesh takes the runtime Component away; one written by code stays.
    fixture.world.get<Grass>(meadow).mesh = {};
    const Entity coded = fixture.grass(settings.ground, plain(4.0f));
    resolver.waitIdle(fixture.world);
    CHECK_FALSE(fixture.world.has<RenderGrass>(meadow));
    CHECK(fixture.world.get<RenderGrass>(coded).mesh == fixture.tuft);
}
