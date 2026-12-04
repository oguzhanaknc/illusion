// FramePacer: rendering without a Swapchain keeps the GPU work in flight bounded.

#include <illusion/assets/Mesh.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/FramePacer.hpp>
#include <illusion/render/RenderDevice.hpp>
#include <illusion/render/RenderResources.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <doctest/doctest.h>

#include <numbers>

using namespace illusion;

TEST_CASE("a paced loop renders many frames without a swapchain and runs out of no constant buffer versions")
{
    RenderDeviceDesc deviceDesc;
    deviceDesc.headless = true;
    deviceDesc.validation = ValidationMode::Enabled;
    auto device = RenderDevice::create(deviceDesc);
    REQUIRE(device != nullptr);
    {
        RenderResources resources(*device);
        SceneRendererDesc desc;
        desc.colorFormat = nvrhi::Format::RGBA8_UNORM;
        auto renderer = SceneRenderer::create(*device, resources, desc);
        REQUIRE(renderer != nullptr);

        World world;
        world.create(Transform{},
                     RenderMesh{resources.createMesh(makePlane(4.0f, 1), "Ground"), 0, MaterialHandle{}});
        Transform sun;
        sun.rotation = glm::angleAxis(-std::numbers::pi_v<f32> / 3.0f, Vec3(1.0f, 0.0f, 0.0f));
        world.create(sun, DirectionalLight{Vec3(1.0f), 3.0f});

        nvrhi::IDevice* gpu = device->device();
        nvrhi::TextureDesc targetDesc;
        targetDesc.width = 64;
        targetDesc.height = 64;
        targetDesc.format = nvrhi::Format::RGBA8_UNORM;
        targetDesc.isRenderTarget = true;
        targetDesc.debugName = "Paced target";
        targetDesc.enableAutomaticStateTracking(nvrhi::ResourceStates::RenderTarget);
        nvrhi::TextureHandle target = gpu->createTexture(targetDesc);
        Transform camera;
        camera.position = Vec3(0.0f, 2.0f, 5.0f);
        const RenderView view = RenderView::fromCamera(camera, Camera{}, 1.0f);

        FramePacer pacer(*device, 2);
        nvrhi::CommandListHandle commands = gpu->createCommandList();
        // More frames than NVRHI keeps versions of a volatile constant buffer (16).
        for (u32 frame = 0; frame < 64; ++frame)
        {
            pacer.beginFrame();
            CHECK(pacer.pending() < 2);
            commands->open();
            renderer->render(commands, target, world, view, nullptr);
            commands->close();
            gpu->executeCommandList(commands);
            pacer.endFrame();
            CHECK(pacer.pending() <= 2);
        }
        CHECK(renderer->stats().visible == 1);
    }
    device->waitIdle();
    CHECK(device->validationErrorCount() == 0);
}
