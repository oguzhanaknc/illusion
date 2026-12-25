# illusion::render — GPU device (Vulkan through NVRHI), swapchains, GPU resources, scene rendering.

add_library(illusion_render STATIC
    src/CinematicEffects.cpp
    src/Components.cpp
    src/SkyAtmosphere.cpp
    src/DebugDraw.cpp
    src/DebugTriangle.cpp
    src/DecalPool.cpp
    src/DecalPoolService.cpp
    src/EnvironmentBaker.cpp
    src/FrameCapture.cpp
    src/FramePacer.cpp
    src/GpuCulling.cpp
    src/IrradianceBaker.cpp
    src/IrradianceRelighter.cpp
    src/IrradianceVolumes.cpp
    src/LightAnimation.cpp
    src/LightClusters.cpp
    src/ParticleRenderer.cpp
    src/PostProcessor.cpp
    src/ProbeBake.cpp
    src/ProbeRefreshService.cpp
    src/ReadbackRing.cpp
    src/ReflectionProbes.cpp
    src/RenderAssets.cpp
    src/RenderDevice.cpp
    src/RenderResources.cpp
    src/SceneRenderer.cpp
    src/ShadowCache.cpp
    src/GrassPlacement.cpp
    src/GrassRenderer.cpp
    src/Shadows.cpp
    src/Swapchain.cpp
    src/TextureStreamingPolicy.cpp
    src/UiRenderAssets.cpp
    src/UiRenderer.cpp
    src/UploadQueue.cpp
    src/VolumetricFogRenderer.cpp
    src/VulkanDispatch.cpp)
add_library(illusion::render ALIAS illusion_render)

target_include_directories(illusion_render PUBLIC
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>)

illusion_require_dependency(nvrhi)
illusion_require_dependency(glfw)
target_link_libraries(illusion_render
    PUBLIC illusion::core illusion::platform illusion::assets illusion::animation illusion::particles illusion::ui illusion::terrain nvrhi
    PRIVATE nvrhi_vk Vulkan::Headers glfw)

if(UNIX AND NOT APPLE)
    target_link_libraries(illusion_render PRIVATE ${CMAKE_DL_LIBS})
endif()

illusion_add_shaders(illusion_render
    NAMESPACE illusion::shaders
    HEADER illusion/render/BuiltinShaders.hpp
    SHADERS
        debugDrawVertex shaders/DebugDraw.slang vertexMain vertex
        debugDrawFragment shaders/DebugDraw.slang fragmentMain fragment
        debugTriangleVertex shaders/DebugTriangle.slang vertexMain vertex
        debugTriangleFragment shaders/DebugTriangle.slang fragmentMain fragment
        prepassFragment shaders/MaterialPrepass.slang prepassMain fragment
        prepassIdsFragment shaders/MaterialPrepass.slang prepassIdsMain fragment
        prepassMaskFragment shaders/MaterialPrepass.slang prepassMaskMain fragment
        prepassIdsMaskFragment shaders/MaterialPrepass.slang prepassIdsMaskMain fragment
        wireframeFragment shaders/MaterialPrepass.slang wireframeMain fragment
        occlusionCull shaders/OcclusionCull.slang cullMain compute
        grassPlace shaders/Grass.slang placeMain compute
        grassGroundVertex shaders/GrassGround.slang vertexMain vertex
        grassGroundFragment shaders/GrassGround.slang fragmentMain fragment
        hizReduce shaders/HiZ.slang hizReduceMain compute
        skinning shaders/Skinning.slang skinMain compute
        gtao shaders/Gtao.slang gtaoMain compute
        gtaoBlur shaders/GtaoBlur.slang gtaoBlurMain compute
        taa shaders/Taa.slang taaMain compute
        bloomDownsample shaders/BloomDownsample.slang downsampleMain compute
        bloomUpsample shaders/BloomUpsample.slang upsampleMain compute
        exposure shaders/Exposure.slang exposureMain compute
        dofFocus shaders/DofFocus.slang focusMain compute
        dofCoc shaders/DofCoc.slang cocMain compute
        dofTiles shaders/DofTiles.slang tilesMain compute
        dofDilate shaders/DofTiles.slang dilateMain compute
        dofPrefilter shaders/DofGather.slang prefilterMain compute
        dofGather shaders/DofGather.slang gatherMain compute
        dofMedian shaders/DofGather.slang medianMain compute
        dofComposite shaders/DofGather.slang compositeMain compute
        motionVelocity shaders/MotionBlur.slang velocityMain compute
        motionTiles shaders/MotionBlurTiles.slang tilesMain compute
        motionReduce shaders/MotionBlurTiles.slang reduceMain compute
        motionNeighbour shaders/MotionBlurTiles.slang neighbourMain compute
        motionGather shaders/MotionBlur.slang gatherMain compute
        lensFlare shaders/LensFlare.slang flareMain compute
        fogInject shaders/VolumetricFog.slang injectMain compute
        fogIntegrate shaders/VolumetricFog.slang integrateMain compute
        fogApply shaders/VolumetricFog.slang applyMain compute
        tonemapVertex shaders/Tonemap.slang vertexMain vertex
        tonemapFragment shaders/Tonemap.slang fragmentMain fragment
        particlesVertex shaders/Particles.slang vertexMain vertex
        particlesFragment shaders/Particles.slang fragmentMain fragment
        particlesGpuVertex shaders/ParticlesGpu.slang vertexMain vertex
        particlesGpuFragment shaders/ParticlesGpu.slang fragmentMain fragment
        particleReset shaders/ParticleSimulate.slang resetMain compute
        particleSimulate shaders/ParticleSimulate.slang simulateMain compute
        particleSpawn shaders/ParticleSimulate.slang spawnMain compute
        particleFinish shaders/ParticleSimulate.slang finishMain compute
        shadowClearVertex shaders/ShadowClear.slang vertexMain vertex
        skyboxVertex shaders/Skybox.slang vertexMain vertex
        skyboxFragment shaders/Skybox.slang fragmentMain fragment
        iblEquirectToCube shaders/IblEquirectToCube.slang equirectToCube compute
        iblDownsample shaders/IblDownsample.slang downsampleCube compute
        iblPrefilter shaders/IblPrefilter.slang prefilterSpecular compute
        iblBrdfLut shaders/IblBrdfLut.slang integrateBrdf compute
        iblCaptureFace shaders/IblCaptureFace.slang captureFace compute
        iblCopyProbe shaders/IblCopyProbe.slang copyProbe compute
        irradianceCaptureFace shaders/IrradianceCaptureFace.slang captureFaceMain compute
        irradianceProjectSh shaders/IrradianceProjectSh.slang projectShMain compute
        irradianceDistanceMap shaders/IrradianceDistanceMap.slang distanceMapMain compute
        irradianceSurfaceMap shaders/IrradianceSurfaceMap.slang surfaceMapMain compute
        irradianceRelight shaders/IrradianceRelight.slang relightMain compute
        irradianceResolve shaders/IrradianceRelight.slang resolveMain compute
        irradianceSwitch shaders/IrradianceRelight.slang switchMain compute
        atmosphereCube shaders/AtmosphereCube.slang atmosphereCube compute
        uiVertex shaders/Ui.slang vertexMain vertex
        uiFragment shaders/Ui.slang fragmentMain fragment)

# The built-in material shaders (ADR 0063), compiled like a game's shaders and embedded as cooked ShaderAssets.
illusion_add_material_shaders(illusion_render
    NAMESPACE illusion::shaders
    SHADERS
        standardShader shaders/illusion/Standard.shader builtin:/shader/standard
        errorShader shaders/illusion/Error.shader builtin:/shader/error
        foliageShader shaders/illusion/Foliage.shader builtin:/shader/foliage
        decalShader shaders/illusion/Decal.shader builtin:/shader/decal
        terrainShader shaders/illusion/Terrain.shader builtin:/shader/terrain)

illusion_configure_target(illusion_render)

# illusion::render_api — headers of the saved, GPU-free render Components (SceneComponents.hpp) and of
# DecalService and ProbeService, for game modules: no code, so a shared module gets no copy of the library
# (illusion_add_module(... USES render), ADR 0041).
add_library(illusion_render_api INTERFACE)
add_library(illusion::render_api ALIAS illusion_render_api)
target_include_directories(illusion_render_api INTERFACE
    $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
    $<BUILD_INTERFACE:${PROJECT_SOURCE_DIR}/engine/assets/include>)
target_link_libraries(illusion_render_api INTERFACE illusion::core)
