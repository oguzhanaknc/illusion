#include <illusion/core/Json.hpp>
#include <illusion/core/VirtualPath.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/StructRegistry.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/CinematicEffects.hpp>
#include <illusion/render/Components.hpp>
#include <illusion/render/LightAnimation.hpp>
#include <illusion/render/PostProcess.hpp>
#include <illusion/render/Shadows.hpp>
#include <illusion/terrain/TerrainComponents.hpp>

#include <format>
#include <optional>
#include <string>

namespace illusion
{
namespace
{

constexpr std::string_view kRequiresTransform[] = {"illusion.Transform"};

} // namespace

void reflectRenderComponents(ComponentRegistry& registry)
{
    StructRegistry& structs = registry.structs();
    reflectStruct<ShadowSettings>("illusion.ShadowSettings", 1, structs)
        .meta(
            {.displayName = "Shadows",
             .description = "Soft shadows of the first shadow-casting directional light and of point lights.",
             .docsAnchor = "manual/rendering.md#shadows"})
        .field("enabled", &ShadowSettings::enabled)
        .field("cascadeCount", &ShadowSettings::cascadeCount,
               {.min = 1.0, .max = static_cast<f64>(kMaxShadowCascades), .hint = FieldHint::Slider})
        .field("resolution", &ShadowSettings::resolution, {.min = 16.0, .max = 16384.0})
        .field("maxDistance", &ShadowSettings::maxDistance, {.unit = Unit::Meters, .min = 0.0})
        .field("splitLambda", &ShadowSettings::splitLambda,
               {.min = 0.0, .max = 1.0, .hint = FieldHint::Slider})
        .field("casterDistance", &ShadowSettings::casterDistance, {.unit = Unit::Meters, .min = 0.0})
        .field("depthBias", &ShadowSettings::depthBias, {.unit = Unit::Meters, .min = 0.0, .advanced = true})
        .field("normalBias", &ShadowSettings::normalBias,
               {.description = "Receiver offset along its normal, in shadow-map texels.",
                .min = 0.0,
                .advanced = true})
        .field("slopeBias", &ShadowSettings::slopeBias, {.min = 0.0, .advanced = true})
        .field("pointLightCount", &ShadowSettings::pointLightCount,
               {.min = 0.0, .max = static_cast<f64>(kMaxShadowedPointLights), .hint = FieldHint::Slider})
        .field("pointResolution", &ShadowSettings::pointResolution, {.min = 16.0, .max = 4096.0});
    reflectStruct<AmbientOcclusionSettings>("illusion.AmbientOcclusionSettings", 1, structs)
        .meta({.displayName = "Ambient occlusion"})
        .field("enabled", &AmbientOcclusionSettings::enabled)
        .field("radius", &AmbientOcclusionSettings::radius, {.unit = Unit::Meters, .min = 0.0})
        .field("intensity", &AmbientOcclusionSettings::intensity, {.min = 0.0, .softMax = 4.0});
    reflectStruct<BloomSettings>("illusion.BloomSettings", 1, structs)
        .meta({.displayName = "Bloom"})
        .field("enabled", &BloomSettings::enabled)
        .field("intensity", &BloomSettings::intensity, {.min = 0.0, .max = 1.0, .hint = FieldHint::Slider})
        .field("maxLevels", &BloomSettings::maxLevels, {.min = 1.0, .max = 16.0});
    reflectStruct<TemporalAntiAliasingSettings>("illusion.TemporalAntiAliasingSettings", 1, structs)
        .meta({.displayName = "Temporal anti-aliasing"})
        .field("enabled", &TemporalAntiAliasingSettings::enabled)
        .field("currentFrameWeight", &TemporalAntiAliasingSettings::currentFrameWeight,
               {.min = 0.0, .max = 1.0, .hint = FieldHint::Slider});
    reflectStruct<PostQualitySettings>("illusion.PostQualitySettings", 1, structs)
        .meta({.displayName = "Post quality", .docsAnchor = "manual/rendering.md#depth-of-field"})
        .field("depthOfFieldRings", &PostQualitySettings::depthOfFieldRings,
               {.description = "Rings of the depth of field gather.", .min = 1.0, .max = 6.0})
        .field("depthOfFieldMedian", &PostQualitySettings::depthOfFieldMedian,
               {.description = "Filter the depth of field blur with a 3x3 median."})
        .field("motionBlurSamples", &PostQualitySettings::motionBlurSamples,
               {.description = "Taps per pixel along the motion.", .min = 4.0, .max = 32.0})
        .field("lensFlares", &PostQualitySettings::lensFlares);
    reflectStruct<PostProcessSettings>("illusion.PostProcessSettings", 1, structs)
        .meta({.displayName = "Post-processing", .docsAnchor = "manual/rendering.md#hdr-and-post-processing"})
        .field("ambientOcclusion", &PostProcessSettings::ambientOcclusion)
        .field("bloom", &PostProcessSettings::bloom)
        .field("temporalAntiAliasing", &PostProcessSettings::temporalAntiAliasing)
        .field("depthOfField", &PostProcessSettings::depthOfField,
               {.description = "Draw the scene's DepthOfField."})
        .field("motionBlur", &PostProcessSettings::motionBlur,
               {.description = "Draw the scene's MotionBlur."})
        .field("quality", &PostProcessSettings::quality);
    reflectStruct<EnvironmentDesc>("illusion.EnvironmentDesc", 1, structs)
        .meta({.displayName = "Environment baking", .docsAnchor = "manual/rendering.md#image-based-lighting"})
        .field("cubeSize", &EnvironmentDesc::cubeSize, {.min = 1.0, .max = 8192.0})
        .field("specularSize", &EnvironmentDesc::specularSize, {.min = 1.0, .max = 8192.0})
        .field("sampleCount", &EnvironmentDesc::sampleCount, {.min = 1.0, .max = 65536.0});

    reflect<MeshRenderer>("illusion.MeshRenderer", 1, registry)
        .meta({.displayName = "Mesh renderer",
               .category = "Rendering",
               .icon = "deployed_code",
               .description = "Draws a submesh of a mesh asset with a material asset.",
               .docsAnchor = "manual/rendering.md#meshrenderer-and-rendermesh",
               .requiredComponents = kRequiresTransform})
        .field("mesh", &MeshRenderer::mesh, {.assetKind = AssetKind::Mesh})
        .field("submesh", &MeshRenderer::submesh)
        .field("material", &MeshRenderer::material,
               {.description = "Empty uses the material the model assigns to the submesh.",
                .assetKind = AssetKind::Material})
        .field("layers", &MeshRenderer::layers, {.advanced = true})
        .field("castShadows", &MeshRenderer::castShadows)
        .field("visible", &MeshRenderer::visible)
        .field("lodBias", &MeshRenderer::lodBias,
               {.displayName = "LOD bias",
                .description = "Multiplies the level-of-detail error the view allows: above 1 switches to "
                               "coarser levels nearer, 0 always draws full detail.",
                .min = 0.0,
                .softMax = 8.0,
                .step = 0.05})
        .field("decalLayers", &MeshRenderer::decalLayers,
               {.description = "Decal layers it receives on (bits 0 to 7); 0 receives no decals.",
                .min = 0.0,
                .max = static_cast<f64>(kAllDecalLayers),
                .hint = FieldHint::LayerMask,
                .advanced = true})
        .field("shadowMobility", &MeshRenderer::shadowMobility,
               {.description =
                    "Whether its shadow may be kept between frames. Auto keeps it while the renderer does "
                    "not change and its material cannot move or cut its shape by itself; Still says that "
                    "a custom shader does neither; Moving draws it every frame.",
                .advanced = true});
    reflect<Decal>("illusion.Decal", 1, registry)
        .meta({.displayName = "Decal",
               .category = "Rendering",
               .icon = "texture",
               .description = "Projects a decal material onto the opaque surfaces inside a box.",
               .docsAnchor = "manual/decals.md",
               .requiredComponents = kRequiresTransform})
        .field("material", &Decal::material,
               {.description = "A .material file whose shader is a decal shader.",
                .assetKind = AssetKind::Material})
        .field("size", &Decal::size,
               {.description = "Box extents along local x, y and z (the projection depth).",
                .unit = Unit::Meters,
                .min = 0.0001})
        .field("color", &Decal::color, {.min = 0.0, .hint = FieldHint::HdrColor})
        .field("opacity", &Decal::opacity, {.min = 0.0, .max = 1.0, .hint = FieldHint::Slider})
        .field("sortOrder", &Decal::sortOrder,
               {.description = "Decals with a higher order are drawn over lower ones."})
        .field("receiverLayers", &Decal::receiverLayers,
               {.description = "Decal layers of the surfaces it lands on (bits 0 to 7).",
                .min = 0.0,
                .max = static_cast<f64>(kAllDecalLayers),
                .hint = FieldHint::LayerMask})
        .field("angleFadeStart", &Decal::angleFadeStart,
               {.description =
                    "Angle between the surface and the box's +z axis up to which it is fully applied.",
                .category = "Fading",
                .unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .min = 0.0,
                .max = 3.1415927,
                .hint = FieldHint::Angle})
        .field("angleFadeEnd", &Decal::angleFadeEnd,
               {.description = "Angle from which it is not applied at all.",
                .category = "Fading",
                .unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .min = 0.0,
                .max = 3.1415927,
                .hint = FieldHint::Angle})
        .field("depthFade", &Decal::depthFade,
               {.description = "Fraction of the half depth near the z faces over which it fades out.",
                .category = "Fading",
                .min = 0.0,
                .max = 1.0,
                .hint = FieldHint::Slider})
        .field("drawDistance", &Decal::drawDistance,
               {.description = "Distance beyond which it is not drawn, fading over the last 10 %; 0: always.",
                .category = "Fading",
                .unit = Unit::Meters,
                .min = 0.0})
        .field("variant", &Decal::variant,
               {.description = "Atlas frame or other variation the decal shader reads."})
        .field("visible", &Decal::visible);
    reflect<ReflectionProbe>("illusion.ReflectionProbe", 1, registry)
        .meta({.displayName = "Reflection probe",
               .category = "Rendering/Lights",
               .icon = "panorama_photosphere",
               .description = "Reflections of the surroundings for the surfaces inside a box.",
               .docsAnchor = "manual/reflection-probes.md",
               .requiredComponents = kRequiresTransform})
        .field("size", &ReflectionProbe::size,
               {.description = "Box size along local x, y and z, times the Transform's scale.",
                .unit = Unit::Meters,
                .min = 0.01})
        .field("blendDistance", &ReflectionProbe::blendDistance,
               {.description = "Distance inside the box over which its weight fades to zero at the faces.",
                .unit = Unit::Meters,
                .min = 0.0})
        .field("boxProjection", &ReflectionProbe::boxProjection,
               {.description = "Correct the reflection's parallax against the box."})
        .field("intensity", &ReflectionProbe::intensity, {.min = 0.0, .softMax = 4.0})
        .field("priority", &ReflectionProbe::priority,
               {.description = "Probes with a higher priority are blended over lower ones."})
        .field("mode", &ReflectionProbe::mode,
               {.description = "Baked: captured once and on request. Realtime: captured again continuously."})
        .field("nearPlane", &ReflectionProbe::nearPlane,
               {.category = "Capture", .unit = Unit::Meters, .min = 0.001, .advanced = true})
        .field("captureLayers", &ReflectionProbe::captureLayers,
               {.description = "Mesh layers its capture draws.",
                .category = "Capture",
                .hint = FieldHint::LayerMask,
                .advanced = true})
        .field(
            "data", &ReflectionProbe::data,
            {.description = "Baked .probes file uploaded in place of a capture; empty: captured at run time.",
             .assetKind = AssetKind::Probes});
    reflect<IrradianceVolume>("illusion.IrradianceVolume", 1, registry)
        .meta({.displayName = "Irradiance volume",
               .category = "Rendering/Lights",
               .icon = "grid_on",
               .description = "A grid of baked light probes: diffuse light for the surfaces inside a box.",
               .docsAnchor = "manual/irradiance-volumes.md",
               .requiredComponents = kRequiresTransform})
        .field("size", &IrradianceVolume::size,
               {.description = "Box size along local x, y and z, times the Transform's scale.",
                .unit = Unit::Meters,
                .min = 0.01})
        .field("probeCounts", &IrradianceVolume::probeCounts,
               {.description = "Probes along local x, y and z, each 2 to 32, at most 8192 in all.",
                .min = 2.0,
                .max = 32.0})
        .field("blendDistance", &IrradianceVolume::blendDistance,
               {.description = "Distance inside the box over which its weight fades to zero at the faces.",
                .unit = Unit::Meters,
                .min = 0.0})
        .field("intensity", &IrradianceVolume::intensity, {.min = 0.0, .softMax = 4.0})
        .field("priority", &IrradianceVolume::priority,
               {.description = "Volumes with a higher priority are blended over lower ones."})
        .field("normalBias", &IrradianceVolume::normalBias,
               {.description = "Distance the lookup moves along the surface normal: less light leaks.",
                .category = "Sampling",
                .unit = Unit::Meters,
                .min = 0.0,
                .softMax = 1.0,
                .advanced = true})
        .field("viewBias", &IrradianceVolume::viewBias,
               {.description = "Distance the lookup moves towards the camera.",
                .category = "Sampling",
                .unit = Unit::Meters,
                .min = 0.0,
                .softMax = 1.0,
                .advanced = true})
        .field("data", &IrradianceVolume::data,
               {.description = "Baked .probes file of the volume; empty: it lights nothing.",
                .assetKind = AssetKind::Probes})
        .field("live", &IrradianceVolume::live,
               {.description = "Light what the probes see again while the scene runs, so that the indirect "
                               "light follows the sun, the lamps and the sky. Set it before the bake."})
        .field("alternateData", &IrradianceVolume::alternateData,
               {.description = "Baked .probes file of a second state of the place, which a live volume shows "
                               "inside the scene's Alternate light region.",
                .assetKind = AssetKind::Probes});
    reflect<AlternateLightRegion>("illusion.AlternateLightRegion", 1, registry)
        .meta(
            {.displayName = "Alternate light region",
             .category = "Rendering/Lights",
             .icon = "contrast",
             .description = "A sphere in which live irradiance volumes light the second state of the place.",
             .docsAnchor = "manual/irradiance-volumes.md",
             .requiredComponents = kRequiresTransform})
        .field("radius", &AlternateLightRegion::radius,
               {.description = "Radius around the Entity; 0: nothing shows the second state.",
                .unit = Unit::Meters,
                .min = 0.0});
    reflect<Camera>("illusion.Camera", 4, registry)
        .meta({.displayName = "Camera",
               .category = "Rendering",
               .icon = "videocam",
               .description = "Perspective or orthographic camera looking along the Transform's -z axis.",
               .docsAnchor = "manual/rendering.md#drawing-a-scene",
               .requiredComponents = kRequiresTransform})
        .field("fovY", &Camera::fovY,
               {.displayName = "Field of view",
                .unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .min = 0.001,
                .max = 3.14,
                .hint = FieldHint::Angle})
        .field("nearPlane", &Camera::nearPlane, {.unit = Unit::Meters, .min = 0.0001})
        .field("exposure", &Camera::exposure, {.min = 0.0, .hint = FieldHint::LogSlider})
        .field("projection", &Camera::projection)
        .field("orthoHeight", &Camera::orthoHeight, {.unit = Unit::Meters, .min = 0.0001})
        .field("farPlane", &Camera::farPlane, {.unit = Unit::Meters, .min = 0.0002})
        .field("priority", &Camera::priority)
        .field("focusDistance", &Camera::focusDistance,
               {.description = "Distance along the view axis that is in focus.",
                .category = "Lens",
                .unit = Unit::Meters,
                .min = 0.01,
                .softMax = 100.0,
                .hint = FieldHint::LogSlider})
        .field("fStop", &Camera::fStop,
               {.displayName = "f-number",
                .description = "Focal length over the aperture's diameter: lower blurs more.",
                .category = "Lens",
                .min = 0.7,
                .max = 64.0,
                .hint = FieldHint::LogSlider})
        .field("sensorHeight", &Camera::sensorHeight,
               {.description = "Height of the image on the sensor (24 mm: full frame).",
                .category = "Lens",
                .unit = Unit::Meters,
                .displayUnit = Unit::Millimeters,
                .min = 0.001,
                .softMax = 0.1,
                .advanced = true})
        .field("shutterAngle", &Camera::shutterAngle,
               {.description =
                    "Part of each frame the shutter is open (180 degrees: half): the length of the "
                    "motion blur.",
                .category = "Lens",
                .unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .min = 0.0,
                .max = 6.2831853,
                .hint = FieldHint::Angle})
        // v1 cameras retain their perspective projection, v2 cameras get the default lens and v3 cameras the
        // default shutter: new fields take their defaults.
        .migrate(1, [](JsonMutDocument&, JsonMutValue) {});
    reflect<DirectionalLight>("illusion.DirectionalLight", 1, registry)
        .meta({.displayName = "Directional light",
               .category = "Rendering/Lights",
               .icon = "light_mode",
               .description = "Sun-like light shining along the Transform's -z axis.",
               .docsAnchor = "manual/rendering.md#materials-and-shading",
               .requiredComponents = kRequiresTransform})
        .field("color", &DirectionalLight::color, {.min = 0.0, .hint = FieldHint::HdrColor})
        .field("intensity", &DirectionalLight::intensity, {.min = 0.0})
        .field("castShadows", &DirectionalLight::castShadows)
        .field("angularDiameter", &DirectionalLight::angularDiameter,
               {.unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .min = 0.0,
                .max = 0.5,
                .hint = FieldHint::Angle})
        .field("contactShadows", &DirectionalLight::contactShadows,
               {.description = "Small shadows its shadow map misses, when it casts shadows."});
    reflect<PointLight>("illusion.PointLight", 1, registry)
        .meta({.displayName = "Point light",
               .category = "Rendering/Lights",
               .icon = "lightbulb",
               .description = "Omnidirectional light at the Transform's position.",
               .docsAnchor = "manual/rendering.md#materials-and-shading",
               .requiredComponents = kRequiresTransform})
        .field("color", &PointLight::color, {.min = 0.0, .hint = FieldHint::HdrColor})
        .field("intensity", &PointLight::intensity, {.min = 0.0})
        .field("range", &PointLight::range, {.unit = Unit::Meters, .min = 0.0})
        .field("castShadows", &PointLight::castShadows)
        .field("sourceRadius", &PointLight::sourceRadius,
               {.description = "Size of the glowing body; larger gives softer shadows.",
                .unit = Unit::Meters,
                .min = 0.0,
                .softMax = 1.0})
        .field("shadowBias", &PointLight::shadowBias, {.unit = Unit::Meters, .min = 0.0, .advanced = true})
        .field("shadowNearPlane", &PointLight::shadowNearPlane,
               {.description = "Casters closer to the light than this are ignored.",
                .unit = Unit::Meters,
                .min = 0.001,
                .advanced = true})
        .field("contactShadows", &PointLight::contactShadows,
               {.description = "Small shadows traced through the depth buffer, also without a shadow map."});
    reflect<SpotLight>("illusion.SpotLight", 1, registry)
        .meta({.displayName = "Spot light",
               .category = "Rendering/Lights",
               .icon = "flashlight_on",
               .description = "Cone of light along the Transform's -z axis.",
               .docsAnchor = "manual/rendering.md#materials-and-shading",
               .requiredComponents = kRequiresTransform})
        .field("color", &SpotLight::color, {.min = 0.0, .hint = FieldHint::HdrColor})
        .field("intensity", &SpotLight::intensity, {.min = 0.0})
        .field("range", &SpotLight::range, {.unit = Unit::Meters, .min = 0.0})
        .field("innerAngle", &SpotLight::innerAngle,
               {.description = "Angle from the axis within which the light is at full strength.",
                .unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .min = 0.0,
                .max = 1.5533430,
                .hint = FieldHint::Angle})
        .field("outerAngle", &SpotLight::outerAngle,
               {.description = "Angle from the axis beyond which there is no light.",
                .unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .min = 0.001,
                .max = 1.5533430,
                .hint = FieldHint::Angle})
        .field("contactShadows", &SpotLight::contactShadows,
               {.description = "Small shadows traced through the depth buffer."});
    reflect<SkyLight>("illusion.SkyLight", 1, registry)
        .meta({.displayName = "Sky light",
               .category = "Rendering/Lights",
               .icon = "wb_twilight",
               .description = "Image-based lighting and background from an environment.",
               .docsAnchor = "manual/rendering.md#image-based-lighting",
               .requiredComponents = kRequiresTransform})
        .field("environment", &SkyLight::environment, {.assetKind = AssetKind::Environment})
        .field("intensity", &SkyLight::intensity, {.min = 0.0, .hint = FieldHint::LogSlider})
        .field("background", &SkyLight::background);
    reflect<ProceduralSky>("illusion.ProceduralSky", 1, registry)
        .meta({.displayName = "Procedural sky",
               .category = "Rendering/Lights",
               .icon = "partly_cloudy_day",
               .description = "Gradient sky for a SkyLight whose environment is builtin:/sky/procedural.",
               .docsAnchor = "manual/rendering.md#image-based-lighting"})
        .field("zenith", &ProceduralSky::zenith, {.min = 0.0, .hint = FieldHint::HdrColor})
        .field("horizon", &ProceduralSky::horizon, {.min = 0.0, .hint = FieldHint::HdrColor})
        .field("ground", &ProceduralSky::ground, {.min = 0.0, .hint = FieldHint::HdrColor})
        .field("sunDirection", &ProceduralSky::sunDirection)
        .field("sunRadiance", &ProceduralSky::sunRadiance, {.min = 0.0, .hint = FieldHint::HdrColor})
        .field("sunAngularRadius", &ProceduralSky::sunAngularRadius,
               {.unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .min = 0.0,
                .max = 0.5,
                .hint = FieldHint::Angle})
        .field("resolution", &ProceduralSky::resolution, {.min = 8.0, .max = 8192.0, .advanced = true});
    reflect<PostEffects>("illusion.PostEffects", 2, registry)
        .meta(
            {.displayName = "Post effects",
             .category = "Rendering",
             .icon = "camera",
             .description = "Automatic exposure, tonemapping, colour grading and lens effects of the scene.",
             .docsAnchor = "manual/rendering.md#exposure-and-colour-grading",
             .singleton = true})
        .field("autoExposure", &PostEffects::autoExposure, {.category = "Exposure"})
        .field("exposureCompensation", &PostEffects::exposureCompensation,
               {.description = "Stops added to the exposure.",
                .category = "Exposure",
                .softMin = -4.0,
                .softMax = 4.0})
        .field("minExposure", &PostEffects::minExposure,
               {.description = "Darkest automatic exposure, in stops.",
                .category = "Exposure",
                .softMin = -8.0,
                .softMax = 8.0})
        .field("maxExposure", &PostEffects::maxExposure,
               {.description = "Brightest automatic exposure, in stops.",
                .category = "Exposure",
                .softMin = -8.0,
                .softMax = 8.0})
        .field("adaptationSpeed", &PostEffects::adaptationSpeed,
               {.description = "How fast the exposure follows the light, per second.",
                .category = "Exposure",
                .min = 0.0,
                .softMax = 10.0})
        .field("tonemapper", &PostEffects::tonemapper, {.category = "Colour"})
        .field("contrast", &PostEffects::contrast,
               {.category = "Colour", .min = 0.0, .softMax = 2.0, .hint = FieldHint::Slider})
        .field("saturation", &PostEffects::saturation,
               {.category = "Colour", .min = 0.0, .softMax = 2.0, .hint = FieldHint::Slider})
        .field("temperature", &PostEffects::temperature,
               {.description = "Negative cooler, positive warmer.",
                .category = "Colour",
                .min = -1.0,
                .max = 1.0,
                .hint = FieldHint::Slider})
        .field("tint", &PostEffects::tint,
               {.description = "Negative greener, positive more magenta.",
                .category = "Colour",
                .min = -1.0,
                .max = 1.0,
                .hint = FieldHint::Slider})
        .field("vignette", &PostEffects::vignette,
               {.category = "Lens", .min = 0.0, .max = 1.0, .hint = FieldHint::Slider})
        .field("grain", &PostEffects::grain,
               {.category = "Lens", .min = 0.0, .max = 1.0, .hint = FieldHint::Slider})
        .field("chromaticAberration", &PostEffects::chromaticAberration,
               {.description = "Colour fringes at the corners, in pixels.",
                .category = "Lens",
                .min = 0.0,
                .softMax = 8.0})
        .field("lensDirt", &PostEffects::lensDirt,
               {.description = "Texture of dust on the lens, lit by bloom and flares.",
                .category = "Lens",
                .assetKind = AssetKind::Texture})
        .field("lensDirtIntensity", &PostEffects::lensDirtIntensity,
               {.description = "Brightness of the lit lens dirt (0: none).",
                .category = "Lens",
                .min = 0.0,
                .softMax = 4.0})
        .field("flareIntensity", &PostEffects::flareIntensity,
               {.description = "Brightness of the lens flare ghosts and halo (0: no flares).",
                .category = "Lens",
                .min = 0.0,
                .softMax = 4.0})
        .field("flareThreshold", &PostEffects::flareThreshold,
               {.description = "Brightness after exposure above which light flares.",
                .category = "Lens",
                .min = 0.0,
                .softMax = 16.0})
        .field("flareGhosts", &PostEffects::flareGhosts,
               {.description = "Ghost images mirrored through the image centre.",
                .category = "Lens",
                .min = 0.0,
                .max = 8.0,
                .hint = FieldHint::Slider})
        .field("flareGhostSpacing", &PostEffects::flareGhostSpacing,
               {.description = "Step between ghosts as a fraction of their distance to the centre.",
                .category = "Lens",
                .min = 0.0,
                .max = 1.0,
                .hint = FieldHint::Slider})
        .field("flareHalo", &PostEffects::flareHalo,
               {.description = "Radius of the halo ring as a fraction of the half diagonal (0: none).",
                .category = "Lens",
                .min = 0.0,
                .max = 1.0,
                .hint = FieldHint::Slider})
        .field("flareChromaticShift", &PostEffects::flareChromaticShift,
               {.description = "Red and blue offset of the flares as a fraction of the image width.",
                .category = "Lens",
                .min = 0.0,
                .max = 0.1,
                .hint = FieldHint::Slider})
        .field("lift", &PostEffects::lift,
               {.description = "Raises or crushes the shadows per channel.",
                .category = "Colour",
                .min = -1.0,
                .max = 1.0})
        .field("gamma", &PostEffects::gamma,
               {.description = "Mid-tones per channel: above 1 brightens them.",
                .category = "Colour",
                .min = 0.1,
                .softMax = 3.0})
        .field("gain", &PostEffects::gain,
               {.description = "Multiplies the highlights per channel.",
                .category = "Colour",
                .min = 0.0,
                .softMax = 3.0})
        .field(
            "ambientOcclusionIntensity", &PostEffects::ambientOcclusionIntensity,
            {.description = "Strength of the screen-space ambient occlusion: 0 none, above 1 darker creases.",
             .category = "Lighting",
             .min = 0.0,
             .softMax = 4.0})
        .field("reflectionIntensity", &PostEffects::reflectionIntensity,
               {.description = "Strength of the screen-space reflections: 0 keeps the environment's only.",
                .category = "Lighting",
                .min = 0.0,
                .max = 1.0,
                .hint = FieldHint::Slider})
        // v1 post effects get the default lens: no dirt, no flares.
        .migrate(1, [](JsonMutDocument&, JsonMutValue) {});
    reflect<DepthOfField>("illusion.DepthOfField", 1, registry)
        .meta(
            {.displayName = "Depth of field",
             .category = "Rendering",
             .icon = "lens_blur",
             .description = "Blurs what lies in front of and behind the focus distance of the camera's lens.",
             .docsAnchor = "manual/rendering.md#depth-of-field",
             .singleton = true})
        .field("focusMode", &DepthOfField::focusMode,
               {.description = "Manual: the Camera's focus distance; ScreenPoint: the depth at focusPoint.",
                .category = "Focus"})
        .field("focusPoint", &DepthOfField::focusPoint,
               {.description = "Image point the ScreenPoint mode focuses on: (0, 0) top left, (1, 1) bottom "
                               "right.",
                .category = "Focus",
                .min = 0.0,
                .max = 1.0})
        .field("focusSpeed", &DepthOfField::focusSpeed,
               {.description = "How fast the ScreenPoint focus follows the depth, per second.",
                .category = "Focus",
                .min = 0.0,
                .softMax = 20.0})
        .field("maxBlur", &DepthOfField::maxBlur,
               {.description = "Largest blur radius as a fraction of the image height.",
                .category = "Blur",
                .unit = Unit::Ratio,
                .min = 0.002,
                .max = 0.05,
                .hint = FieldHint::Slider})
        .field("nearScale", &DepthOfField::nearScale,
               {.description = "Multiplies the blur in front of the focus distance.",
                .category = "Blur",
                .min = 0.0,
                .softMax = 2.0,
                .hint = FieldHint::Slider})
        .field("farScale", &DepthOfField::farScale,
               {.description = "Multiplies the blur behind the focus distance.",
                .category = "Blur",
                .min = 0.0,
                .softMax = 2.0,
                .hint = FieldHint::Slider})
        .field("bladeCount", &DepthOfField::bladeCount,
               {.description = "Aperture blades: 0 for round bokeh, 3 to 9 for a polygon.",
                .category = "Bokeh",
                .min = 0.0,
                .max = 9.0})
        .field("bladeRotation", &DepthOfField::bladeRotation,
               {.description = "Turn of the bokeh polygon.",
                .category = "Bokeh",
                .unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .hint = FieldHint::Angle})
        .field("bokehAspect", &DepthOfField::bokehAspect,
               {.description = "Width over height of the bokeh: below 1 gives anamorphic ovals.",
                .category = "Bokeh",
                .min = 0.25,
                .max = 4.0,
                .hint = FieldHint::LogSlider});
    reflect<MotionBlur>("illusion.MotionBlur", 1, registry)
        .meta({.displayName = "Motion blur",
               .category = "Rendering",
               .icon = "motion_blur",
               .description = "Blurs moving objects and the camera's motion while the shutter is open.",
               .docsAnchor = "manual/rendering.md#motion-blur",
               .singleton = true})
        .field("intensity", &MotionBlur::intensity,
               {.description = "Multiplies the blur of the camera's shutter.",
                .min = 0.0,
                .softMax = 2.0,
                .hint = FieldHint::Slider})
        .field("cameraBlur", &MotionBlur::cameraBlur,
               {.description = "Share of the blur from the camera's own motion: 0 only moving objects blur.",
                .min = 0.0,
                .max = 1.0,
                .hint = FieldHint::Slider})
        .field("maxBlur", &MotionBlur::maxBlur,
               {.description = "Longest blur radius as a fraction of the image height.",
                .unit = Unit::Ratio,
                .min = 0.005,
                .max = 0.1,
                .hint = FieldHint::Slider});
    reflect<VolumetricFog>("illusion.VolumetricFog", 1, registry)
        .meta({.displayName = "Volumetric fog",
               .category = "Rendering",
               .icon = "foggy",
               .description = "Height fog that scatters the sun, moon and point lights into light shafts.",
               .docsAnchor = "manual/rendering.md#volumetric-fog",
               .singleton = true})
        .field("density", &VolumetricFog::density,
               {.description = "Extinction per metre at the base height.",
                .category = "Medium",
                .min = 0.0,
                .softMax = 0.2,
                .hint = FieldHint::LogSlider})
        .field("heightFalloff", &VolumetricFog::heightFalloff,
               {.description = "How fast the fog thins above the base height, per metre.",
                .category = "Medium",
                .min = 0.0,
                .softMax = 2.0})
        .field("baseHeight", &VolumetricFog::baseHeight,
               {.description = "Height below which the fog has its full density.",
                .category = "Medium",
                .unit = Unit::Meters})
        .field("albedo", &VolumetricFog::albedo,
               {.description = "Colour of the scattered light.",
                .category = "Medium",
                .min = 0.0,
                .max = 1.0,
                .hint = FieldHint::Color})
        .field("anisotropy", &VolumetricFog::anisotropy,
               {.description = "Positive values glow towards the lights, negative away from them.",
                .category = "Lighting",
                .min = -0.9,
                .max = 0.9,
                .hint = FieldHint::Slider})
        .field("lightIntensity", &VolumetricFog::lightIntensity,
               {.description = "Multiplies the sun, moon and point light the fog scatters.",
                .category = "Lighting",
                .min = 0.0,
                .softMax = 4.0})
        .field("ambientIntensity", &VolumetricFog::ambientIntensity,
               {.description = "Multiplies the sky light the fog scatters.",
                .category = "Lighting",
                .min = 0.0,
                .softMax = 4.0})
        .field("maxDistance", &VolumetricFog::maxDistance,
               {.description = "Distance from the camera the fog reaches.",
                .unit = Unit::Meters,
                .min = 1.0,
                .softMax = 500.0})
        .field("noiseAmount", &VolumetricFog::noiseAmount,
               {.description = "How patchy the fog is.",
                .category = "Noise",
                .min = 0.0,
                .max = 1.0,
                .hint = FieldHint::Slider})
        .field("noiseSize", &VolumetricFog::noiseSize,
               {.description = "Size of the patches.", .category = "Noise", .unit = Unit::Meters, .min = 0.1})
        .field("windFactor", &VolumetricFog::windFactor,
               {.description = "How fast the Wind carries the patches.",
                .category = "Noise",
                .min = 0.0,
                .softMax = 4.0});
    reflect<Grass>("illusion.Grass", 1, registry)
        .meta({.displayName = "Grass",
               .category = "Rendering",
               .icon = "grass",
               .description = "Small plants the GPU scatters over a ground mesh around the camera.",
               .docsAnchor = "manual/rendering.md#grass"})
        .field("mesh", &Grass::mesh,
               {.description = "The tuft, standing on its origin.", .assetKind = AssetKind::Mesh})
        .field("material", &Grass::material,
               {.description = "Opaque or masked material; empty uses the mesh's own.",
                .assetKind = AssetKind::Material})
        .field("ground", &Grass::ground,
               {.description = "Entity whose mesh and descendants are the ground; empty is this one."})
        .field("density", &Grass::density,
               {.description = "Tufts per square metre near the camera.",
                .category = "Placement",
                .min = 0.0,
                .max = 400.0,
                .softMax = 40.0})
        .field("densitySource", &Grass::densitySource,
               {.description = "Vertex colour of the ground that thins the grass.", .category = "Placement"})
        .field("minScale", &Grass::minScale,
               {.description = "Smallest size relative to the mesh.",
                .category = "Placement",
                .min = 0.01,
                .softMax = 4.0})
        .field("maxScale", &Grass::maxScale,
               {.description = "Largest size relative to the mesh.",
                .category = "Placement",
                .min = 0.01,
                .softMax = 4.0})
        .field("slopeLimit", &Grass::slopeLimit,
               {.description = "Steepest ground that carries grass.",
                .category = "Placement",
                .unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .min = 0.0,
                .max = 1.5707963,
                .hint = FieldHint::Angle})
        .field("alignToGround", &Grass::alignToGround,
               {.description = "0 stands upright, 1 leans along the ground's normal.",
                .category = "Placement",
                .min = 0.0,
                .max = 1.0,
                .hint = FieldHint::Slider})
        .field("seed", &Grass::seed, {.category = "Placement"})
        .field("distance", &Grass::distance,
               {.description = "Distance from the camera the grass reaches.",
                .category = "Visibility",
                .unit = Unit::Meters,
                .min = 1.0,
                .softMax = 200.0})
        .field("fullDistance", &Grass::fullDistance,
               {.description = "Every tuft is drawn up to here; beyond, fewer and wider ones.",
                .category = "Visibility",
                .unit = Unit::Meters,
                .min = 0.1,
                .softMax = 100.0})
        .field("layers", &Grass::layers, {.category = "Visibility", .advanced = true})
        .field("lodBias", &Grass::lodBias,
               {.description = "Multiplies the allowed level-of-detail error; 0 draws full detail.",
                .category = "Visibility",
                .min = 0.0,
                .softMax = 4.0})
        .field("visible", &Grass::visible, {.category = "Visibility"});
    reflect<SkyAtmosphere>("illusion.SkyAtmosphere", 1, registry)
        .meta({.displayName = "Sky atmosphere",
               .category = "Rendering/Lights",
               .icon = "routine",
               .description =
                   "A sky that follows the time of day, with its sun, moon and stars as the main light.",
               .docsAnchor = "manual/rendering.md#day-and-night",
               .singleton = true})
        .field("timeOfDay", &SkyAtmosphere::timeOfDay,
               {.description = "Hours since midnight: the sun rises at 6 and sets at 18.",
                .category = "Sun and moon",
                .min = 0.0,
                .max = 24.0,
                .hint = FieldHint::Slider})
        .field("sunAzimuth", &SkyAtmosphere::sunAzimuth,
               {.description = "Turn of the sun's path about the up axis.",
                .category = "Sun and moon",
                .unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .hint = FieldHint::Angle})
        .field("sunTilt", &SkyAtmosphere::sunTilt,
               {.description = "Angle of the noon sun from straight up.",
                .category = "Sun and moon",
                .unit = Unit::Radians,
                .displayUnit = Unit::Degrees,
                .min = 0.0,
                .max = 1.5,
                .hint = FieldHint::Angle})
        .field("moonOffset", &SkyAtmosphere::moonOffset,
               {.description = "Hours the moon trails the point opposite the sun: 0 full moon, 12 new moon.",
                .category = "Sun and moon",
                .min = -12.0,
                .max = 12.0})
        .field("turbidity", &SkyAtmosphere::turbidity,
               {.description = "Haze: 1 clear mountain air, 10 thick haze.",
                .category = "Sky",
                .min = 1.0,
                .max = 10.0,
                .hint = FieldHint::Slider})
        .field("skyIntensity", &SkyAtmosphere::skyIntensity,
               {.category = "Sky", .min = 0.0, .hint = FieldHint::LogSlider})
        .field("sunIntensity", &SkyAtmosphere::sunIntensity,
               {.description = "Illuminance of the noon sunlight.", .category = "Sun and moon", .min = 0.0})
        .field("moonIntensity", &SkyAtmosphere::moonIntensity,
               {.description = "Illuminance of a full moon's light.", .category = "Sun and moon", .min = 0.0})
        .field("starIntensity", &SkyAtmosphere::starIntensity,
               {.category = "Sky", .min = 0.0, .softMax = 4.0})
        .field("groundAlbedo", &SkyAtmosphere::groundAlbedo,
               {.category = "Sky", .min = 0.0, .max = 1.0, .hint = FieldHint::Color})
        .field("castShadows", &SkyAtmosphere::castShadows, {.category = "Sun and moon"})
        .field("contactShadows", &SkyAtmosphere::contactShadows,
               {.description = "Small shadows its shadow map misses, when it casts shadows.",
                .category = "Sun and moon"})
        .field("lightingResolution", &SkyAtmosphere::lightingResolution,
               {.description = "Face size of the reflection cube map.",
                .min = 16.0,
                .max = 256.0,
                .advanced = true})
        .field("lighting", &SkyAtmosphere::lighting,
               {.description = "Image-based light from the sky, or from the scene's SkyLight (an HDRI).",
                .category = "Sky"});
    reflectRuntime<RenderMesh>(
        "illusion.RenderMesh",
        {.displayName = "Render mesh",
         .description = "GPU mesh and material drawn by the renderer (runtime state)."},
        registry);
    reflectRuntime<RenderSky>(
        "illusion.RenderSky",
        {.displayName = "Render sky", .description = "GPU environment of a SkyLight (runtime state)."},
        registry);
    reflectRuntime<RenderParticles>("illusion.RenderParticles",
                                    {.displayName = "Render particles",
                                     .description = "GPU sprite of a ParticleEmitter (runtime state)."},
                                    registry);
    reflectRuntime<RenderLensDirt>("illusion.RenderLensDirt",
                                   {.displayName = "Render lens dirt",
                                    .description = "GPU lens dirt texture of PostEffects (runtime state)."},
                                   registry);
    reflectRuntime<RenderDecal>(
        "illusion.RenderDecal",
        {.displayName = "Render decal", .description = "GPU material of a Decal (runtime state)."}, registry);
    reflectRuntime<RenderGrass>(
        "illusion.RenderGrass",
        {.displayName = "Render grass", .description = "GPU mesh and material of a Grass (runtime state)."},
        registry);
    reflectRuntime<RenderReflectionProbe>(
        "illusion.RenderReflectionProbe",
        {.displayName = "Render reflection probe",
         .description = "Loaded baked data of a ReflectionProbe (runtime state)."},
        registry);
    reflectRuntime<RenderIrradianceVolume>(
        "illusion.RenderIrradianceVolume",
        {.displayName = "Render irradiance volume",
         .description = "Loaded baked data of an IrradianceVolume (runtime state)."},
        registry);
    reflectRuntime<RenderTerrainTile>(
        "illusion.RenderTerrainTile",
        {.displayName = "Render terrain tile",
         .description = "Loaded heights, height texture and material of a TerrainTile (runtime state)."},
        registry);
    reflectRuntime<RenderTerrainOverview>(
        "illusion.RenderTerrainOverview",
        {.displayName = "Render terrain overview",
         .description = "Overview heights and material a streamed Terrain draws where tiles are not loaded."},
        registry);
    registerTerrainComponents(registry);
    registerLightAnimationComponents(registry);
}

namespace
{

// Skinned meshes receive no decals unless asked to: box projections do not follow the skin (ADR 0066).
u32 decalLayersOf(const MeshData& mesh) noexcept
{
    return mesh.skin.empty() ? kDefaultDecalLayers : 0u;
}

// Creates the entities of spawnModel(); @p addRenderer gives a mesh entity its renderer for (mesh, submesh).
template <class AddRenderer>
std::vector<Entity> spawnNodes(World& world, const ModelData& model, const Mat4& root,
                               AddRenderer addRenderer)
{
    // The model's roots go after the World's existing roots.
    u32 rootOrder = 0;
    world.query<const Hierarchy>().each([&](const Hierarchy& hierarchy) {
        if (hierarchy.parent.isNull() || !world.isAlive(hierarchy.parent))
        {
            ++rootOrder;
        }
    });

    const std::vector<Mat4> matrices = model.worldMatrices();
    std::vector<Entity> nodeEntities(model.nodes.size());
    std::vector<u32> childCounts(model.nodes.size(), 0);
    std::vector<Entity> entities;
    entities.reserve(model.nodes.size());
    for (usize n = 0; n < model.nodes.size(); ++n)
    {
        const ModelNode& node = model.nodes[n];
        const bool hasParent = node.parent >= 0 && static_cast<usize>(node.parent) < n; // parents come first
        const auto parent = static_cast<usize>(hasParent ? node.parent : 0);
        const Hierarchy hierarchy{hasParent ? nodeEntities[parent] : Entity{},
                                  hasParent ? childCounts[parent]++ : rootOrder++};
        const Transform transform = Transform::fromMatrix(root * matrices[n]);
        const LocalTransform local =
            LocalTransform::from(hasParent ? Transform::fromMatrix(node.localMatrix) : transform);
        const std::string name = makeValidEntityName(node.name);
        const Entity entity = world.create(Name{name}, hierarchy, local, transform);
        nodeEntities[n] = entity;
        entities.push_back(entity);

        const i32 meshIndex = node.mesh;
        if (meshIndex < 0 || static_cast<usize>(meshIndex) >= model.meshes.size())
        {
            continue;
        }
        const auto mesh = static_cast<u32>(meshIndex);
        const MeshData& data = model.meshes[mesh];
        if (data.submeshes.size() == 1)
        {
            addRenderer(entity, mesh, 0u);
            continue;
        }
        // Several submeshes: one child per submesh, at the node's origin.
        for (u32 s = 0; s < data.submeshes.size(); ++s)
        {
            const Entity child = world.create(Name{makeValidEntityName(std::format("{} ({})", name, s))},
                                              Hierarchy{entity, s}, LocalTransform{}, transform);
            entities.push_back(child);
            addRenderer(child, mesh, s);
        }
    }
    return entities;
}

} // namespace

std::vector<Entity> spawnModel(World& world, const ModelData& model, std::string_view modelPath,
                               const Mat4& root)
{
    const std::optional<std::string> path = normalizeVirtualPath(modelPath);
    ILL_ASSERT(path.has_value(), "spawnModel: '{}' is not a valid virtual path", modelPath);
    std::vector<AssetRef> meshes(model.meshes.size());
    for (usize m = 0; m < meshes.size(); ++m)
    {
        meshes[m] = AssetRef(std::format("{}#mesh/{}", path.value_or(""), m));
    }
    return spawnNodes(world, model, root, [&](Entity entity, u32 mesh, u32 submesh) {
        MeshRenderer renderer{.mesh = meshes[mesh], .submesh = submesh};
        renderer.decalLayers = decalLayersOf(model.meshes[mesh]);
        world.emplace<MeshRenderer>(entity, renderer);
    });
}

std::vector<Entity> spawnModel(World& world, const ModelData& model, const ModelHandles& handles,
                               const Mat4& root)
{
    return spawnNodes(world, model, root, [&](Entity entity, u32 mesh, u32 submesh) {
        if (mesh >= handles.meshes.size() || handles.meshes[mesh].index == 0)
        {
            return;
        }
        const i32 material = model.meshes[mesh].submeshes[submesh].material;
        RenderMesh renderer;
        renderer.mesh = handles.meshes[mesh];
        renderer.submesh = submesh;
        renderer.material = material >= 0 && static_cast<usize>(material) < handles.materials.size()
                                ? handles.materials[static_cast<usize>(material)]
                                : MaterialHandle{};
        renderer.decalLayers = decalLayersOf(model.meshes[mesh]);
        world.emplace<RenderMesh>(entity, renderer);
    });
}

} // namespace illusion
