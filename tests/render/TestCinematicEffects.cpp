// The lens math, quality levels and saved data of the cinematic post effects
// (docs/adr/0067-cinematic-post-effects.md). Expected values are computed by hand from the thin-lens
// equation: the circle of confusion's diameter on the sensor is c = f^2 / (N (S - f)) * |d - S| / d.

#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/CinematicEffects.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <doctest/doctest.h>

#include <cmath>
#include <limits>
#include <numbers>
#include <string>

using namespace illusion;

namespace
{

// The vertical field of view of a lens of @p focalLength on a full-frame sensor (24 mm high).
f32 fullFrameFov(f32 focalLength)
{
    return 2.0f * std::atan(0.012f / focalLength);
}

// A 50 mm f/1.8 on full frame, focused at 2 m.
ThinLens fiftyMillimetre()
{
    Camera camera;
    camera.fovY = fullFrameFov(0.05f);
    camera.fStop = 1.8f;
    camera.focusDistance = 2.0f;
    return thinLensOf(camera);
}

} // namespace

TEST_CASE("the focal length follows from the field of view and the sensor height")
{
    CHECK(focalLengthOf(1.0471976f, 0.024f) == doctest::Approx(0.0207846f));
    CHECK(focalLengthOf(fullFrameFov(0.05f), 0.024f) == doctest::Approx(0.05f));
    CHECK(focalLengthOf(fullFrameFov(0.05f), 0.012f) == doctest::Approx(0.025f)); // half the sensor
    CHECK(ThinLens{}.focalLength == doctest::Approx(focalLengthOf(Camera{}.fovY, Camera{}.sensorHeight)));
    const ThinLens lens = thinLensOf(Camera{});
    CHECK(lens.focalLength == doctest::Approx(0.0207846f));
    CHECK(lens.fStop == 5.6f);
    CHECK(lens.focusDistance == 10.0f);
    CHECK(lens.sensorHeight == 0.024f);
}

TEST_CASE("the circle of confusion matches the thin-lens equation and is signed by the side of the focus")
{
    const ThinLens lens = fiftyMillimetre();
    REQUIRE(lens.focalLength == doctest::Approx(0.05f));
    // Behind: 0.0025 / (1.8 * 1.95) * 2 / 4 = 0.00035613 m across the sensor, a radius of 0.0074192 heights.
    CHECK(circleOfConfusion(lens, 4.0f) == doctest::Approx(0.0074192f).epsilon(1e-4));
    // In front: 0.0025 / (1.8 * 1.95) * 1 / 1 = 0.00071225 m, a radius of 0.0148384 heights.
    CHECK(circleOfConfusion(lens, 1.0f) == doctest::Approx(-0.0148384f).epsilon(1e-4));
    CHECK(circleOfConfusion(lens, 2.0f) == doctest::Approx(0.0f).epsilon(1e-6));
    // At infinity the blur is that of d -> infinity: 0.0025 / (1.8 * 1.95) / 0.048.
    CHECK(circleOfConfusion(lens, std::numeric_limits<f32>::infinity()) ==
          doctest::Approx(0.0148384f).epsilon(1e-4));
    CHECK(circleOfConfusion(lens, 0.0f) < -1.0f);
    CHECK(std::isfinite(circleOfConfusion(lens, 0.0f)));
    // Blur grows away from the focus on both sides.
    CHECK(circleOfConfusion(lens, 0.5f) < circleOfConfusion(lens, 1.0f));
    CHECK(circleOfConfusion(lens, 8.0f) > circleOfConfusion(lens, 4.0f));
    // Closing the aperture by two stops halves the blur.
    ThinLens closed = lens;
    closed.fStop = 3.6f;
    CHECK(circleOfConfusion(closed, 4.0f) == doctest::Approx(circleOfConfusion(lens, 4.0f) * 0.5f));
}

TEST_CASE("the focus of a lens is kept beyond its focal length and invalid lens values are clamped")
{
    Camera camera;
    camera.focusDistance = 0.001f;
    camera.fStop = 0.1f;
    camera.sensorHeight = -1.0f;
    const ThinLens lens = thinLensOf(camera);
    CHECK(lens.focusDistance > lens.focalLength);
    CHECK(lens.fStop == 0.7f);
    CHECK(lens.sensorHeight > 0.0f);
    CHECK(std::isfinite(circleOfConfusion(lens, 1.0f)));
    camera.fStop = 1000.0f;
    camera.focusDistance = std::numeric_limits<f32>::quiet_NaN();
    const ThinLens clamped = thinLensOf(camera);
    CHECK(clamped.fStop == 64.0f);
    CHECK(clamped.focusDistance == 10.0f);
    ThinLens tooClose = thinLensOf(Camera{});
    tooClose.focusDistance = tooClose.focalLength * 0.5f;
    CHECK(std::isfinite(circleOfConfusion(tooClose, 2.0f)));
}

TEST_CASE("the focus range ends where the blur reaches the sharp radius, and at infinity from the hyperfocal "
          "distance")
{
    ThinLens lens = fiftyMillimetre();
    const f32 sharp = 0.5f / 1080.0f; // half a pixel at 1080p
    const FocusRange range = focusRange(lens, sharp);
    CHECK(range.nearDistance < lens.focusDistance);
    CHECK(range.farDistance > lens.focusDistance);
    CHECK(std::isfinite(range.farDistance));
    CHECK(circleOfConfusion(lens, range.nearDistance) == doctest::Approx(-sharp).epsilon(1e-3));
    CHECK(circleOfConfusion(lens, range.farDistance) == doctest::Approx(sharp).epsilon(1e-3));
    // Hyperfocal distance H = f^2 / (N c) + f for a blur diameter c on the sensor: focused there, everything
    // from H / 2 to infinity is sharp.
    const f32 diameter = 2.0f * sharp * lens.sensorHeight;
    const f32 hyperfocal = lens.focalLength * lens.focalLength / (lens.fStop * diameter) + lens.focalLength;
    lens.focusDistance = hyperfocal * 1.001f;
    const FocusRange beyond = focusRange(lens, sharp);
    CHECK(std::isinf(beyond.farDistance));
    CHECK(beyond.nearDistance == doctest::Approx(hyperfocal * 0.5f).epsilon(1e-2));
    lens.focusDistance = hyperfocal * 0.9f;
    CHECK(std::isfinite(focusRange(lens, sharp).farDistance));
    const FocusRange none = focusRange(lens, 0.0f);
    CHECK(none.nearDistance == doctest::Approx(lens.focusDistance));
    CHECK(none.farDistance == doctest::Approx(lens.focusDistance));
}

TEST_CASE("the quality levels give the sample counts of ADR 0067")
{
    const PostQualitySettings low = postQualityOf(RenderQuality::Low);
    const PostQualitySettings medium = postQualityOf(RenderQuality::Medium);
    const PostQualitySettings high = postQualityOf(RenderQuality::High);
    const PostQualitySettings ultra = postQualityOf(RenderQuality::Ultra);
    CHECK(low.depthOfFieldRings == 2);
    CHECK(medium.depthOfFieldRings == 3);
    CHECK(high.depthOfFieldRings == 4);
    CHECK(ultra.depthOfFieldRings == 5);
    CHECK(depthOfFieldSamples(low.depthOfFieldRings) == 25);
    CHECK(depthOfFieldSamples(medium.depthOfFieldRings) == 49);
    CHECK(depthOfFieldSamples(high.depthOfFieldRings) == 81);
    CHECK(depthOfFieldSamples(ultra.depthOfFieldRings) == 121);
    CHECK_FALSE(low.depthOfFieldMedian);
    CHECK(medium.depthOfFieldMedian);
    CHECK(high.depthOfFieldMedian);
    CHECK(ultra.depthOfFieldMedian);
    CHECK(low.motionBlurSamples == 6);
    CHECK(medium.motionBlurSamples == 8);
    CHECK(high.motionBlurSamples == 12);
    CHECK(ultra.motionBlurSamples == 16);
    CHECK_FALSE(low.lensFlares);
    CHECK(medium.lensFlares);
    CHECK(ultra.lensFlares);
    // The defaults are High.
    const PostQualitySettings defaults;
    CHECK(defaults.depthOfFieldRings == high.depthOfFieldRings);
    CHECK(defaults.depthOfFieldMedian == high.depthOfFieldMedian);
    CHECK(defaults.motionBlurSamples == high.motionBlurSamples);
    CHECK(defaults.lensFlares == high.lensFlares);
}

TEST_CASE("the shutter fraction and the motion blur tile size are clamped to their ranges")
{
    CHECK(shutterFraction(std::numbers::pi_v<f32>) == doctest::Approx(0.5f));
    CHECK(shutterFraction(0.0f) == 0.0f);
    CHECK(shutterFraction(-1.0f) == 0.0f);
    CHECK(shutterFraction(10.0f) == 1.0f);
    CHECK(motionBlurTileSize(0.04f, 1080) == 48); // 43.2 px rounded up to a multiple of 8
    CHECK(motionBlurTileSize(0.0f, 1080) == 8);
    CHECK(motionBlurTileSize(1.0f, 2160) == 128);
}

TEST_CASE("the shutter fraction is linear in the angle and ignores values that are not finite")
{
    constexpr f32 pi = std::numbers::pi_v<f32>;
    CHECK(shutterFraction(2.0f * pi) == doctest::Approx(1.0f));
    CHECK(shutterFraction(pi * 0.5f) == doctest::Approx(0.25f));
    CHECK(shutterFraction(pi * 1.5f) == doctest::Approx(0.75f));
    CHECK(shutterFraction(std::numeric_limits<f32>::quiet_NaN()) == 0.0f);
    CHECK(shutterFraction(std::numeric_limits<f32>::infinity()) == 0.0f);
    CHECK(shutterFraction(-std::numeric_limits<f32>::infinity()) == 0.0f);
}

TEST_CASE("the motion blur tile size covers the blur radius in multiples of 8 from 8 to 128")
{
    CHECK(motionBlurTileSize(0.04f, 720) == 32);    // 28.8 px
    CHECK(motionBlurTileSize(0.04f, 2160) == 88);   // 86.4 px
    CHECK(motionBlurTileSize(0.1f, 1080) == 112);   // 108 px
    CHECK(motionBlurTileSize(0.1f, 2160) == 128);   // 216 px, clamped
    CHECK(motionBlurTileSize(0.03125f, 512) == 16); // exactly 16 px
    CHECK(motionBlurTileSize(0.005f, 100) == 8);    // half a pixel
    CHECK(motionBlurTileSize(0.04f, 0) == 8);
    CHECK(motionBlurTileSize(-1.0f, 1080) == 8);
    CHECK(motionBlurTileSize(std::numeric_limits<f32>::quiet_NaN(), 1080) == 8);
    CHECK(motionBlurTileSize(std::numeric_limits<f32>::infinity(), 1080) == 8);
}

TEST_CASE("a perspective view carries the lens of its camera")
{
    Camera camera;
    camera.fStop = 2.8f;
    camera.focusDistance = 3.0f;
    const RenderView view = RenderView::fromCamera(Transform{}, camera, 16.0f / 9.0f);
    CHECK(view.lens.fStop == 2.8f);
    CHECK(view.lens.focusDistance == 3.0f);
    CHECK(view.lens.focalLength == doctest::Approx(thinLensOf(camera).focalLength));
    CHECK(view.shutterAngle == Camera{}.shutterAngle);
    camera.shutterAngle = 1.0f;
    CHECK(RenderView::fromCamera(Transform{}, camera, 1.0f).shutterAngle == 1.0f);
    CHECK_FALSE(view.cameraCut);
}

TEST_CASE("the lens of a Camera, a DepthOfField and a MotionBlur are saved and loaded with every field")
{
    reflectCoreComponents();
    reflectRenderComponents();
    const ComponentRegistry& registry = ComponentRegistry::instance();
    REQUIRE(registry.findByStableName("illusion.DepthOfField") == componentId<DepthOfField>());
    CHECK(registry.reflection(componentId<DepthOfField>())->meta.singleton);
    REQUIRE(registry.findByStableName("illusion.MotionBlur") == componentId<MotionBlur>());
    CHECK(registry.reflection(componentId<MotionBlur>())->meta.singleton);
    CHECK(registry.reflection(componentId<Camera>())->version == 4);
    CHECK(registry.reflection(componentId<Camera>())->field("sensorHeight")->meta.displayUnit ==
          Unit::Millimeters);
    CHECK(registry.reflection(componentId<Camera>())->field("shutterAngle")->meta.displayUnit ==
          Unit::Degrees);

    World world;
    Camera camera;
    camera.focusDistance = 3.5f;
    camera.fStop = 1.4f;
    camera.sensorHeight = 0.0156f;
    camera.shutterAngle = 1.5f;
    DepthOfField dof;
    dof.focusMode = FocusMode::ScreenPoint;
    dof.focusPoint = Vec2(0.25f, 0.75f);
    dof.focusSpeed = 2.0f;
    dof.maxBlur = 0.02f;
    dof.nearScale = 0.5f;
    dof.farScale = 1.5f;
    dof.bladeCount = 6;
    dof.bladeRotation = 0.3f;
    dof.bokehAspect = 0.5f;
    MotionBlur blur;
    blur.intensity = 0.75f;
    blur.cameraBlur = 0.25f;
    blur.maxBlur = 0.06f;
    world.create(Transform{}, camera);
    world.create(dof);
    world.create(blur);
    assignMissingGuids(world);
    const SceneSaveResult saved = saveScene(world, {.order = SceneOrder::AsGiven});
    REQUIRE(saved.ok());
    CHECK(saved.json.find("\"focusMode\": \"ScreenPoint\"") != std::string::npos);

    World loaded;
    const SceneLoadResult result = loadScene(loaded, saved.json);
    REQUIRE(result.ok());
    REQUIRE(result.entities.size() == 3);
    const Camera& lens = loaded.get<Camera>(result.entities[0]);
    CHECK(lens.focusDistance == 3.5f);
    CHECK(lens.fStop == 1.4f);
    CHECK(lens.sensorHeight == 0.0156f);
    CHECK(lens.shutterAngle == 1.5f);
    const MotionBlur& blurCopy = loaded.get<MotionBlur>(result.entities[2]);
    CHECK(blurCopy.intensity == 0.75f);
    CHECK(blurCopy.cameraBlur == 0.25f);
    CHECK(blurCopy.maxBlur == 0.06f);
    const DepthOfField& copy = loaded.get<DepthOfField>(result.entities[1]);
    CHECK(copy.focusMode == FocusMode::ScreenPoint);
    CHECK(copy.focusPoint == Vec2(0.25f, 0.75f));
    CHECK(copy.focusSpeed == 2.0f);
    CHECK(copy.maxBlur == 0.02f);
    CHECK(copy.nearScale == 0.5f);
    CHECK(copy.farScale == 1.5f);
    CHECK(copy.bladeCount == 6);
    CHECK(copy.bladeRotation == 0.3f);
    CHECK(copy.bokehAspect == 0.5f);
    const SceneSaveResult again = saveScene(loaded, {.order = SceneOrder::AsGiven});
    REQUIRE(again.ok());
    CHECK(again.json == saved.json);
}

TEST_CASE("a version 2 camera loads unchanged with the default lens")
{
    reflectCoreComponents();
    reflectRenderComponents();
    const std::string scene = R"({
  "format": "illusion.scene",
  "version": 2,
  "types": {"illusion.Camera": 2, "illusion.Transform": 1},
  "settings": {},
  "entities": [
    {"id": "51a7e2c0d4b93f01", "components": {"illusion.Camera": {"fovY": 0.9, "nearPlane": 0.05, "exposure": 1.2, "priority": 3}, "illusion.Transform": {}}}
  ]
})";
    World world;
    const SceneLoadResult result = loadScene(world, scene);
    REQUIRE(result.ok());
    REQUIRE(result.entities.size() == 1);
    const Camera& camera = world.get<Camera>(result.entities[0]);
    CHECK(camera.fovY == 0.9f);
    CHECK(camera.nearPlane == 0.05f);
    CHECK(camera.exposure == 1.2f);
    CHECK(camera.priority == 3);
    CHECK(camera.focusDistance == Camera{}.focusDistance);
    CHECK(camera.fStop == Camera{}.fStop);
    CHECK(camera.sensorHeight == Camera{}.sensorHeight);
    CHECK(camera.shutterAngle == Camera{}.shutterAngle);
}

TEST_CASE("a version 3 camera loads unchanged with the default shutter")
{
    reflectCoreComponents();
    reflectRenderComponents();
    const std::string scene = R"({
  "format": "illusion.scene",
  "version": 2,
  "types": {"illusion.Camera": 3, "illusion.Transform": 1},
  "settings": {},
  "entities": [
    {"id": "51a7e2c0d4b93f01", "components": {"illusion.Camera": {"fovY": 0.9, "focusDistance": 4.0, "fStop": 2.0}, "illusion.Transform": {}}}
  ]
})";
    World world;
    const SceneLoadResult result = loadScene(world, scene);
    REQUIRE(result.ok());
    const Camera& camera = world.get<Camera>(result.entities[0]);
    CHECK(camera.fovY == 0.9f);
    CHECK(camera.focusDistance == 4.0f);
    CHECK(camera.fStop == 2.0f);
    CHECK(camera.shutterAngle == Camera{}.shutterAngle);
}

TEST_CASE("the sensor height can be written in millimetres")
{
    reflectCoreComponents();
    reflectRenderComponents();
    const std::string scene = R"({
  "format": "illusion.scene",
  "version": 2,
  "types": {"illusion.Camera": 3, "illusion.Transform": 1},
  "settings": {},
  "entities": [
    {"id": "51a7e2c0d4b93f01", "components": {"illusion.Camera": {"sensorHeight": {"mm": 15.6}}, "illusion.Transform": {}}}
  ]
})";
    World world;
    const SceneLoadResult result = loadScene(world, scene);
    REQUIRE(result.ok());
    CHECK(world.get<Camera>(result.entities[0]).sensorHeight == doctest::Approx(0.0156f));
}

TEST_CASE("the lens dirt and flares of PostEffects are saved and loaded with every field")
{
    reflectCoreComponents();
    reflectRenderComponents();
    const ComponentRegistry& registry = ComponentRegistry::instance();
    const TypeReflection* reflection = registry.reflection(componentId<PostEffects>());
    REQUIRE(reflection != nullptr);
    CHECK(reflection->version == 2);
    CHECK(reflection->field("lensDirt")->meta.assetKind == AssetKind::Texture);
    REQUIRE(registry.findByStableName("illusion.RenderLensDirt") == componentId<RenderLensDirt>());

    World world;
    PostEffects effects;
    effects.lensDirt = AssetRef("game:/textures/dirt.png");
    effects.lensDirtIntensity = 0.5f;
    effects.flareIntensity = 1.5f;
    effects.flareThreshold = 2.0f;
    effects.flareGhosts = 6;
    effects.flareGhostSpacing = 0.4f;
    effects.flareHalo = 0.3f;
    effects.flareChromaticShift = 0.02f;
    world.create(effects);
    assignMissingGuids(world);
    const SceneSaveResult saved = saveScene(world, {.order = SceneOrder::AsGiven});
    REQUIRE(saved.ok());

    World loaded;
    const SceneLoadResult result = loadScene(loaded, saved.json);
    REQUIRE(result.ok());
    REQUIRE(result.entities.size() == 1);
    const PostEffects& copy = loaded.get<PostEffects>(result.entities[0]);
    CHECK(copy.lensDirt.path() == "game:/textures/dirt.png");
    CHECK(copy.lensDirtIntensity == 0.5f);
    CHECK(copy.flareIntensity == 1.5f);
    CHECK(copy.flareThreshold == 2.0f);
    CHECK(copy.flareGhosts == 6);
    CHECK(copy.flareGhostSpacing == 0.4f);
    CHECK(copy.flareHalo == 0.3f);
    CHECK(copy.flareChromaticShift == 0.02f);
    const SceneSaveResult again = saveScene(loaded, {.order = SceneOrder::AsGiven});
    REQUIRE(again.ok());
    CHECK(again.json == saved.json);
}

TEST_CASE("a version 1 PostEffects loads unchanged without lens dirt or flares")
{
    reflectCoreComponents();
    reflectRenderComponents();
    const std::string scene = R"({
  "format": "illusion.scene",
  "version": 2,
  "types": {"illusion.PostEffects": 1},
  "settings": {},
  "entities": [
    {"id": "51a7e2c0d4b93f02", "components": {"illusion.PostEffects": {"autoExposure": false, "vignette": 0.4, "chromaticAberration": 2.0}}}
  ]
})";
    World world;
    const SceneLoadResult result = loadScene(world, scene);
    REQUIRE(result.ok());
    REQUIRE(result.entities.size() == 1);
    const PostEffects& effects = world.get<PostEffects>(result.entities[0]);
    const PostEffects defaults;
    CHECK_FALSE(effects.autoExposure);
    CHECK(effects.vignette == 0.4f);
    CHECK(effects.chromaticAberration == 2.0f);
    CHECK_FALSE(effects.lensDirt);
    CHECK(effects.lensDirtIntensity == 0.0f);
    CHECK(effects.flareIntensity == 0.0f);
    CHECK(effects.flareThreshold == defaults.flareThreshold);
    CHECK(effects.flareGhosts == defaults.flareGhosts);
    CHECK(effects.flareGhostSpacing == defaults.flareGhostSpacing);
    CHECK(effects.flareHalo == defaults.flareHalo);
    CHECK(effects.flareChromaticShift == defaults.flareChromaticShift);
}
