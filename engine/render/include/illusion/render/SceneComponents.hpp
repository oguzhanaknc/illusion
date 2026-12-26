#pragma once

/// @file
/// The render Components that scenes save: what to draw and how to light it, described by asset references
/// and plain values. This header needs no GPU headers, so tools and game code can author scenes without the
/// renderer.
///
/// The renderer itself draws the runtime Components RenderMesh and RenderSky (Components.hpp). A
/// RenderAssetResolver turns MeshRenderer and SkyLight into them every frame, loading the assets as needed;
/// code that builds geometry at run time writes RenderMesh directly.
///
/// @code
/// world.create(illusion::Transform{}, illusion::MeshRenderer{
///     .mesh = illusion::AssetRef("game:/models/ship.glb#mesh/0"),
///     .material = illusion::AssetRef("game:/materials/hull.material")});
/// world.create(illusion::Transform{}, illusion::SkyLight{.environment =
/// illusion::AssetRef("game:/sky.hdr")});
/// @endcode

#include <illusion/assets/Environment.hpp>
#include <illusion/core/AssetRef.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/render/DecalComponents.hpp>
#include <illusion/render/ProbeComponents.hpp>

#include <array>
#include <cmath>
#include <numbers>

namespace illusion
{

/// Whether the renderer may keep the shadow of a MeshRenderer between frames (ShadowSettings::caching).
enum class ShadowMobility : u8
{
    /// Kept while the renderer does not change, when its material cannot move or cut its shape by itself:
    /// every material without wind or worldOffset() that is opaque or masked by the standard shader.
    Auto,
    Still,  ///< Kept while the renderer does not change: its custom shader neither moves nor cuts its shape
            ///< over time.
    Moving, ///< Drawn every frame.
};

/// Draws one submesh of a mesh asset with a material asset (reflected as "illusion.MeshRenderer").
struct MeshRenderer
{
    /// The mesh: `model.glb#mesh/N`, `model.glb#node/<name>` or `builtin:/mesh/...`. A model path without a
    /// fragment means its first mesh.
    AssetRef mesh{};
    u32 submesh = 0; ///< Submesh index.
    /// The material: a `.material` file, `model.glb#material/N` or `builtin:/material/default`. Empty uses
    /// the material the model assigns to the submesh (the default material for built-in meshes).
    AssetRef material{};
    u32 layers = 1;          ///< Render layer bits, for cameras and passes that select layers.
    bool castShadows = true; ///< Drawn into shadow maps.
    bool visible = true;     ///< Drawn at all; hidden renderers keep their assets loaded.
    /// Multiplies the level-of-detail error the view allows (RenderView::lodPixelError) for this renderer:
    /// above 1 it switches to coarser levels nearer the camera, below 1 it keeps detail further away, and 0
    /// always draws full detail.
    f32 lodBias = 1.0f;
    /// Decal layers it receives on (bits 0 to 7, Decal::receiverLayers); 0 receives no decals. Skinned meshes
    /// spawned from models start at 0, since box projections slide on them.
    u32 decalLayers = kDefaultDecalLayers;
    ShadowMobility shadowMobility = ShadowMobility::Auto; ///< Whether its shadow may be kept between frames.
};

/// Projection used by a Camera.
enum class CameraProjection : u8
{
    Perspective,  ///< Perspective with an infinite reversed-Z far plane.
    Orthographic, ///< Parallel rays with a finite reversed-Z far plane.
};

/// Camera (reflected as "illusion.Camera" v4), looking through the Transform's -z axis. Its lens (focus
/// distance, f-number and sensor height with the field of view) sets the blur of a DepthOfField, its shutter
/// angle the blur of a MotionBlur.
struct Camera
{
    f32 fovY = 1.0471976f; ///< Vertical field of view in radians (60 degrees).
    f32 nearPlane = 0.1f;  ///< Positive near clip distance; perspective projection has an infinite far plane.
    f32 exposure = 1.0f;   ///< Linear exposure multiplier applied before tonemapping.
    CameraProjection projection = CameraProjection::Perspective; ///< Projection mode.
    f32 orthoHeight = 10.0f;   ///< Vertical extent in world units for orthographic projection.
    f32 farPlane = 1000.0f;    ///< Orthographic far distance; must exceed nearPlane.
    i32 priority = 0;          ///< Higher priorities win findMainCamera(); ties use the lowest Entity index.
    f32 focusDistance = 10.0f; ///< Distance in metres along the view axis that is in focus (DepthOfField).
    /// Focal length over the aperture's diameter, 0.7 to 64: lower blurs more. It does not change exposure.
    f32 fStop = 5.6f;
    /// Height of the image on the sensor in metres (0.024: full frame); with fovY it gives the focal length.
    f32 sensorHeight = 0.024f;
    /// Part of each frame the shutter is open, in radians from 0 to 2 pi (pi: half the frame; MotionBlur).
    f32 shutterAngle = 3.1415927f;
};

/// Sun-like light (reflected as "illusion.DirectionalLight"). It shines along the Transform's -z axis.
struct DirectionalLight
{
    Vec3 color{1.0f};        ///< Linear colour.
    f32 intensity = 3.0f;    ///< Illuminance multiplier.
    bool castShadows = true; ///< The first DirectionalLight with this set casts shadows.
    f32 angularDiameter =
        0.0093f; ///< Apparent size in radians (the sun: 0.0093); larger gives softer shadows.
    /// The shadowed light marches contact shadows (ContactShadowSettings) for small shadows its map misses.
    bool contactShadows = true;
};

/// Omnidirectional light at the Transform's position (reflected as "illusion.PointLight").
struct PointLight
{
    Vec3 color{1.0f};      ///< Linear colour.
    f32 intensity = 10.0f; ///< Luminous intensity multiplier.
    f32 range = 10.0f;     ///< Distance at which the light fades to zero.
    /// Cast shadows in every direction (ADR 0051). Up to ShadowSettings::pointLightCount such lights get
    /// a shadow map each frame, the ones nearest the camera first; the others light without shadows.
    bool castShadows = false;
    f32 sourceRadius = 0.05f;   ///< Size of the glowing body in metres; larger gives softer shadows.
    f32 shadowBias = 0.03f;     ///< Receiver depth bias in metres; raise it if surfaces shadow themselves.
    f32 shadowNearPlane = 0.1f; ///< Casters closer to the light than this (a lamp's housing) are ignored.
    /// March contact shadows (ContactShadowSettings): small shadows, also without a shadow map.
    bool contactShadows = false;
};

/// Cone of light from the Transform's position along its -z axis (reflected as "illusion.SpotLight"): lamps,
/// floodlights and torches. It lights like a PointLight inside the cone and fades to nothing between the
/// inner and outer angles; it casts no shadow map, only contact shadows.
struct SpotLight
{
    Vec3 color{1.0f};       ///< Linear colour.
    f32 intensity = 10.0f;  ///< Luminous intensity multiplier.
    f32 range = 10.0f;      ///< Distance at which the light fades to zero.
    f32 innerAngle = 0.35f; ///< Angle in radians from the axis within which the light is at full strength.
    f32 outerAngle = 0.6f;  ///< Angle in radians from the axis beyond which there is no light (below pi / 2).
    bool contactShadows = false; ///< March contact shadows (ContactShadowSettings), its only shadows.
};

/// Image-based lighting and background from an environment (reflected as "illusion.SkyLight"). The
/// renderer uses the first SkyLight whose environment is loaded; the Transform's rotation turns the
/// environment (position and scale are ignored).
struct SkyLight
{
    /// An equirectangular image (usually `.hdr`), or `builtin:/sky/procedural` for the ProceduralSky of the
    /// same Entity (its defaults if it has none). Empty leaves the Entity's RenderSky to code.
    AssetRef environment{};
    f32 intensity = 1.0f;   ///< Multiplier for the environment's radiance.
    bool background = true; ///< Draw the environment behind the scene instead of the clear colour.
};

/// Parameters of `builtin:/sky/procedural` for the SkyLight of the same Entity (reflected as
/// "illusion.ProceduralSky"); the fields are those of SkyDesc.
struct ProceduralSky
{
    Vec3 zenith{0.25f, 0.45f, 0.9f};       ///< Linear radiance straight up.
    Vec3 horizon{0.9f, 0.95f, 1.0f};       ///< Linear radiance at the horizon.
    Vec3 ground{0.25f, 0.22f, 0.2f};       ///< Linear radiance below the horizon.
    Vec3 sunDirection{0.3f, 0.6f, -0.75f}; ///< Direction towards the sun (normalized internally).
    Vec3 sunRadiance{0.0f};                ///< Sun disc radiance; zero for no disc (use a DirectionalLight).
    f32 sunAngularRadius = 0.02f;          ///< Sun disc radius in radians.
    u32 resolution = 512;                  ///< Width of the generated equirectangular image in pixels.

    /// The sky as a SkyDesc for makeSkyImage().
    [[nodiscard]] SkyDesc desc() const noexcept
    {
        return SkyDesc{zenith, horizon, ground, sunDirection, sunRadiance, sunAngularRadius};
    }
};

/// Curve that maps HDR colours to the display (PostEffects::tonemapper).
enum class Tonemapper : u8
{
    Aces, ///< ACES filmic fit: punchy contrast; very bright saturated colours shift towards yellow and white.
    AgX,  ///< AgX: keeps hues of bright saturated light (neon, fire) and fades them to white gracefully.
};

/// How the camera turns light into the image (reflected as "illusion.PostEffects", one per scene): automatic
/// exposure that adapts like an eye, the tonemapping curve, colour grading and lens effects. Without it the
/// renderer uses Camera::exposure and ACES with no grading.
struct PostEffects
{
    bool autoExposure = true;        ///< Meter the image and adapt the exposure to it.
    f32 exposureCompensation = 0.0f; ///< Stops (EV) added to the exposure: +1 doubles the brightness.
    f32 minExposure = -2.0f;    ///< Darkest automatic exposure in stops: a bright scene is not darkened more.
    f32 maxExposure = 2.5f;     ///< Brightest automatic exposure in stops: a dark night stays dark.
    f32 adaptationSpeed = 1.5f; ///< How fast the exposure follows the light, per second.
    Tonemapper tonemapper = Tonemapper::AgX; ///< Curve from HDR to the display.
    f32 contrast = 1.0f;    ///< Contrast around middle grey: above 1 deepens shadows and lifts lights.
    f32 saturation = 1.0f;  ///< Colourfulness: 0 grey, 1 unchanged, above 1 more vivid.
    f32 temperature = 0.0f; ///< White balance: negative cooler (blue), positive warmer (orange), -1 to 1.
    f32 tint = 0.0f;        ///< White balance: negative greener, positive more magenta, -1 to 1.
    f32 vignette = 0.0f;    ///< Darkening of the corners, 0 to 1.
    f32 grain = 0.0f;       ///< Strength of animated film grain, 0 to 1.
    f32 chromaticAberration = 0.0f; ///< Colour fringes at the corners, in pixels.
    /// Texture of dust and smudges on the lens, lit by bloom and flares and stretched over the image (empty
    /// for none).
    AssetRef lensDirt{};
    f32 lensDirtIntensity = 0.0f; ///< Brightness of the lit lens dirt (0: none).
    f32 flareIntensity = 0.0f;    ///< Brightness of the lens flare ghosts and halo (0: no flares).
    f32 flareThreshold = 1.0f;    ///< Brightness after exposure above which light flares.
    u32 flareGhosts = 4;          ///< Ghost images mirrored through the image centre, 0 to 8.
    f32 flareGhostSpacing = 0.3f; ///< Step between ghosts as a fraction of their distance to the centre.
    f32 flareHalo = 0.6f; ///< Radius of the halo ring as a fraction of the half diagonal (0: no halo).
    f32 flareChromaticShift = 0.01f; ///< Red and blue offset of the flares as a fraction of the image width.
    /// Colour grading: raises (positive) or crushes (negative) the shadows per channel, -1 to 1.
    Vec3 lift{0.0f};
    Vec3 gamma{1.0f}; ///< Colour grading: mid-tones per channel; above 1 brightens them.
    Vec3 gain{1.0f};  ///< Colour grading: multiplies the highlights per channel.
    /// Strength of the screen-space ambient occlusion: 0 none, 1 as computed, above 1 darker creases.
    f32 ambientOcclusionIntensity = 1.0f;
    /// Strength of the screen-space reflections: 0 keeps the environment's reflection only.
    f32 reflectionIntensity = 1.0f;
};

/// Light-scattering fog in the air (reflected as "illusion.VolumetricFog", one per scene, ADR 0050): thick
/// near the ground and thinning with height, it glows where the sun, the moon or a point light shines
/// through it and stays dark in their shadows, so light shafts appear behind trees and around lamps. Fog
/// covers opaque surfaces, the sky, blended surfaces and particles up to `maxDistance`; the Wind carries its
/// drifting noise.
struct VolumetricFog
{
    f32 density = 0.02f; ///< Extinction per metre at the base height: 0.02 hides half the light in 35 m.
    f32 heightFalloff = 0.15f;     ///< How fast the fog thins above the base height, per metre (0: uniform).
    f32 baseHeight = 0.0f;         ///< Height in metres below which the fog has its full density.
    Vec3 albedo{0.9f, 0.9f, 0.9f}; ///< Colour of the light the fog scatters (1: none absorbed).
    f32 anisotropy = 0.5f;         ///< Henyey-Greenstein g, -0.9 to 0.9: positive glows towards the lights.
    f32 lightIntensity = 1.0f;     ///< Multiplies the sun, moon and point light scattered by the fog.
    f32 ambientIntensity = 1.0f;   ///< Multiplies the sky light scattered by the fog.
    f32 maxDistance = 96.0f; ///< Metres from the camera the fog volume reaches; beyond it the fog stops.
    f32 noiseAmount = 0.5f;  ///< How patchy the fog is, 0 (even) to 1 (clear gaps between wisps).
    f32 noiseSize = 12.0f;   ///< Size in metres of the patches.
    f32 windFactor = 1.0f;   ///< How fast the Wind carries the patches (1: at the wind speed).
};

/// Where Grass takes its density from, on top of Grass::density.
enum class GrassDensity : u8
{
    Uniform,     ///< Full density everywhere on the ground.
    VertexRed,   ///< Multiplied by the red vertex colour of the ground's mesh (0: no grass, 1: full density).
    VertexGreen, ///< Multiplied by the green vertex colour.
    VertexBlue,  ///< Multiplied by the blue vertex colour.
    VertexAlpha, ///< Multiplied by the alpha of the vertex colour.
};

/// Tufts of grass, flowers or other small plants that the GPU scatters over a ground mesh around the camera
/// in every frame (reflected as "illusion.Grass", ADR 0076). Nothing is stored per tuft, so a meadow costs
/// what is seen of it. Tufts are instances of an ordinary mesh with an ordinary material; they receive
/// shadows but cast none.
struct Grass
{
    AssetRef mesh{};     ///< The tuft, standing on its origin with +y up (its first submesh is drawn).
    AssetRef material{}; ///< An opaque or masked material; empty uses the mesh's own.
    /// The Entity whose mesh, with those of its descendants, is the ground; empty is this Entity. The tufts
    /// stand on its uppermost surface.
    Entity ground;
    f32 density = 8.0f;   ///< Tufts per square metre near the camera.
    f32 distance = 60.0f; ///< Metres from the camera the grass reaches, shrinking into the ground at its end.
    /// Metres up to which every tuft is drawn. Beyond, fewer and wider ones cover the same ground.
    f32 fullDistance = 15.0f;
    f32 minScale = 0.8f;      ///< Smallest size of a tuft relative to its mesh.
    f32 maxScale = 1.2f;      ///< Largest size.
    f32 slopeLimit = 0.7f;    ///< Steepest ground that carries grass, in radians from level.
    f32 alignToGround = 0.5f; ///< How far tufts lean with the ground: 0 upright, 1 along its normal.
    GrassDensity densitySource = GrassDensity::Uniform; ///< What thins the grass over the ground.
    u32 seed = 0;                                       ///< Another seed gives another arrangement.
    u32 layers = 1;                                     ///< Render layer bits, as MeshRenderer::layers.
    f32 lodBias = 1.0f;  ///< Level-of-detail error multiplier, as MeshRenderer::lodBias.
    bool visible = true; ///< Drawn at all.
};

/// Where a SkyAtmosphere's scene takes its image-based light from (SkyAtmosphere::lighting).
enum class SkyAtmosphereLighting : u8
{
    Sky,      ///< The atmosphere itself: a cube map of the sky redrawn when it changes.
    SkyLight, ///< The scene's first SkyLight with a loaded environment (an HDRI), the sky until it loads.
};

/// A sky that follows the time of day (reflected as "illusion.SkyAtmosphere", ADR 0049): air and haze
/// scattering for any sun height, a sun disc, a moon with its phase, and stars at night. Its sun or moon is
/// the scene's main light: the renderer adds it as a shadowed directional light, and lights the scene with
/// the sky, or with the scene's SkyLight (`lighting`, ADR 0072). Change `timeOfDay` to move the sun; nothing
/// is baked.
struct SkyAtmosphere
{
    f32 timeOfDay = 10.0f; ///< Hours since midnight, 0 to 24: the sun rises at 6 and sets at 18.
    f32 sunAzimuth = 0.0f; ///< Turn of the sun's path about +y in radians (0: it rises at +x and sets at -x).
    f32 sunTilt = 0.6f;    ///< Angle in radians of the noon sun from straight up, towards -z.
    f32 moonOffset = 0.0f; ///< Hours the moon trails the point opposite the sun: 0 full moon, 12 new moon.
    f32 turbidity = 2.5f;  ///< Haze: 1 clear mountain air, 10 thick haze.
    f32 skyIntensity = 1.0f;   ///< Multiplies the sky's radiance and its image-based lighting.
    f32 sunIntensity = 4.0f;   ///< Illuminance of the sunlight at noon (as DirectionalLight::intensity).
    f32 moonIntensity = 0.15f; ///< Illuminance of a full moon's light.
    f32 starIntensity = 1.0f;  ///< Brightness of the stars at night (0: none).
    Vec3 groundAlbedo{0.2f, 0.18f, 0.15f}; ///< Colour of the ground seen below the horizon.
    bool castShadows = true;               ///< The sun or moon light casts shadows.
    /// The sun or moon marches contact shadows (ContactShadowSettings) for small shadows its map misses, when
    /// it casts shadows.
    bool contactShadows = true;
    u32 lightingResolution = 64; ///< Face size of the reflection cube map (a power of two, 16 to 256).
    /// Image-based light from the sky or from the scene's SkyLight; with SkyLight, a SkyLight whose
    /// `background` is set is also drawn behind the scene instead of the atmosphere.
    SkyAtmosphereLighting lighting = SkyAtmosphereLighting::Sky;

    /// Direction towards the sky body on the sun's path at @p hours (the sun at timeOfDay, the moon 12 hours
    /// and moonOffset later).
    [[nodiscard]] Vec3 pathDirection(f32 hours) const noexcept
    {
        const f32 angle = (hours - 12.0f) / 24.0f * 2.0f * std::numbers::pi_v<f32>;
        const Vec3 local(-std::sin(angle), std::cos(angle) * std::cos(sunTilt),
                         -std::cos(angle) * std::sin(sunTilt));
        const f32 c = std::cos(sunAzimuth);
        const f32 s = std::sin(sunAzimuth);
        return Vec3(local.x * c + local.z * s, local.y, -local.x * s + local.z * c);
    }
    /// Direction towards the sun.
    [[nodiscard]] Vec3 sunDirection() const noexcept { return pathDirection(timeOfDay); }
    /// Direction towards the moon.
    [[nodiscard]] Vec3 moonDirection() const noexcept
    {
        return pathDirection(timeOfDay + 12.0f + moonOffset);
    }
};

/// Values that every material shader of a scene can read with `shaderGlobal(index)` (runtime state, reflected
/// as "illusion.ShaderGlobals", ADR 0079): what a game changes from frame to frame for many materials at
/// once, such as the centre and the radius of a wave that runs over the ground. The meaning of each value is
/// the game's.
///
/// The renderer uses the first active one; without one every value is zero.
struct ShaderGlobals
{
    static constexpr usize kCount = 8; ///< Values, each of four floats.

    std::array<Vec4, kCount> values{}; ///< Zero until the game writes them.
};

} // namespace illusion

/// Stable scene-file names of shadow mobilities.
template <>
struct illusion::EnumReflection<illusion::ShadowMobility>
{
    /// Value names.
    static constexpr std::array kValues{illusion::EnumValue{"Auto", 0}, illusion::EnumValue{"Still", 1},
                                        illusion::EnumValue{"Moving", 2}};
};

/// Stable scene-file names of grass density sources.
template <>
struct illusion::EnumReflection<illusion::GrassDensity>
{
    /// Value names.
    static constexpr std::array kValues{
        illusion::EnumValue{"Uniform", 0}, illusion::EnumValue{"VertexRed", 1},
        illusion::EnumValue{"VertexGreen", 2}, illusion::EnumValue{"VertexBlue", 3},
        illusion::EnumValue{"VertexAlpha", 4}};
};

/// Stable scene-file names of tonemappers.
template <>
struct illusion::EnumReflection<illusion::Tonemapper>
{
    /// Value names.
    static constexpr std::array kValues{illusion::EnumValue{"Aces", 0}, illusion::EnumValue{"AgX", 1}};
};

/// Stable scene-file names of the image-based light sources of a SkyAtmosphere.
template <>
struct illusion::EnumReflection<illusion::SkyAtmosphereLighting>
{
    /// Value names.
    static constexpr std::array kValues{illusion::EnumValue{"Sky", 0}, illusion::EnumValue{"SkyLight", 1}};
};

/// Stable scene-file names of camera projection modes.
template <>
struct illusion::EnumReflection<illusion::CameraProjection>
{
    /// Value names.
    static constexpr std::array kValues{illusion::EnumValue{"Perspective", 0},
                                        illusion::EnumValue{"Orthographic", 1}};
};
