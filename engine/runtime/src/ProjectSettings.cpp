#include <illusion/audio/AudioComponents.hpp>
#include <illusion/ecs/SettingsFile.hpp>
#include <illusion/ecs/StructRegistry.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/runtime/ProjectSettings.hpp>
#include <illusion/runtime/UserSettings.hpp>

#include <format>

namespace illusion
{

static_assert(kProjectPhysicsLayers == kMaxPhysicsLayers,
              "PhysicsSettings needs one entry per physics layer");
static_assert(kProjectAudioBuses == kAudioBusCount, "AudioSettings needs one volume per audio bus");

namespace
{

template <class T>
Expected<void, std::string> loadFile(const VirtualFileSystem& files, std::string_view path, T& value,
                                     std::string& text)
{
    if (!files.exists(path))
    {
        return {};
    }
    const StructReflection* type = ComponentRegistry::instance().structs().reflectionOf(typeHash<T>());
    if (type == nullptr)
    {
        return unexpected(
            std::format("{}: the settings type is not reflected (call reflectRuntimeStructs())", path));
    }
    if (const FileError error = files.readText(path, text); error != FileError::None)
    {
        return unexpected(std::format("{}: cannot read the file ({})", path, fileErrorName(error)));
    }
    if (Expected<void, std::string> read = readSettingsFile(*type, text, &value); !read)
    {
        return unexpected(std::format("{}: {}", path, read.error()));
    }
    return {};
}

} // namespace

void reflectRuntimeStructs(ComponentRegistry& registry)
{
    StructRegistry& structs = registry.structs();
    reflectStruct<PhysicsSettings>("illusion.PhysicsSettings", 1, structs)
        .meta({.displayName = "Physics", .docsAnchor = "manual/runtime.md#project-settings"})
        .field("gravity", &PhysicsSettings::gravity, {.description = "Gravity in m/s²."})
        .field("stepSeconds", &PhysicsSettings::stepSeconds,
               {.description = "Fixed simulation step.", .unit = Unit::Seconds, .min = 0.001, .max = 0.1})
        .field("maxStepsPerUpdate", &PhysicsSettings::maxStepsPerUpdate,
               {.description = "Steps per frame at most; longer frames slow the simulation down.",
                .min = 1.0,
                .max = 16.0})
        .field("layerNames", &PhysicsSettings::layerNames, {.description = "Names of the collision layers."})
        .field("collisionMatrix", &PhysicsSettings::collisionMatrix,
               {.description = "Per layer, the layers it collides with (both layers must agree).",
                .hint = FieldHint::LayerMask})
        .field("surfaceTypes", &PhysicsSettings::surfaceTypes,
               {.description = "Names of the surface types of colliders, materials and footsteps."});
    reflectStruct<AudioSettings>("illusion.AudioSettings", 1, structs)
        .meta({.displayName = "Audio", .docsAnchor = "manual/runtime.md#project-settings"})
        .field("masterVolume", &AudioSettings::masterVolume,
               {.min = 0.0, .softMax = 2.0, .hint = FieldHint::Slider})
        .field("busVolumes", &AudioSettings::busVolumes,
               {.description = "Per bus: Sfx, Music, Ambience, Dialogue, Ui.", .min = 0.0, .softMax = 2.0})
        .field(
            "pausableBuses", &AudioSettings::pausableBuses,
            {.description = "Per bus: Sfx, Music, Ambience, Dialogue, Ui; stops while the game is paused."})
        .field("maxVoices", &AudioSettings::maxVoices, {.min = 1.0, .max = 4096.0})
        .field("speedOfSound", &AudioSettings::speedOfSound, {.unit = Unit::MetersPerSecond, .min = 1.0});
    reflectStruct<InputSettings>("illusion.InputSettings", 1, structs)
        .meta({.displayName = "Input", .docsAnchor = "manual/runtime.md#project-settings"})
        .field("actions", &InputSettings::actions, {.description = "The input actions asset (.input)."})
        .field("gamepadsInBackground", &InputSettings::gamepadsInBackground,
               {.description = "Gamepads drive the game without the focus."});
    reflectStruct<RenderSettings>("illusion.RenderSettings", 1, structs)
        .meta({.displayName = "Rendering", .docsAnchor = "manual/runtime.md#project-settings"})
        .field("vsync", &RenderSettings::vsync)
        .field("maxFramesPerSecond", &RenderSettings::maxFramesPerSecond, {.description = "0 for no limit."})
        .field("renderScale", &RenderSettings::renderScale,
               {.min = 0.25, .max = 2.0, .hint = FieldHint::Slider})
        .field("quality", &RenderSettings::quality,
               {.description = "Sample counts of depth of field, motion blur and lens flares."})
        .field("depthOfField", &RenderSettings::depthOfField,
               {.description = "Draw the scene's depth of field."})
        .field("motionBlur", &RenderSettings::motionBlur, {.description = "Draw the scene's motion blur."})
        .field("temporalAntiAliasing", &RenderSettings::temporalAntiAliasing,
               {.description = "Smooth edges and noise over frames."})
        .field("reflections", &RenderSettings::reflections,
               {.description = "Screen-space reflections on glossy surfaces."})
        .field("contactShadows", &RenderSettings::contactShadows,
               {.description = "Small shadows of the lights that ask for them."});
    reflectStruct<WindowSettings>("illusion.WindowSettings", 1, structs)
        .meta({.displayName = "Window", .docsAnchor = "manual/runtime.md#project-settings"})
        .field("width", &WindowSettings::width,
               {.description = "Width of a Windowed or Fullscreen window in pixels.",
                .min = 1.0,
                .max = 16384.0})
        .field("height", &WindowSettings::height,
               {.description = "Height of a Windowed or Fullscreen window in pixels.",
                .min = 1.0,
                .max = 16384.0})
        .field("mode", &WindowSettings::mode,
               {.description = "Borderless covers the monitor; Fullscreen changes its video mode."})
        .field("resizable", &WindowSettings::resizable, {.description = "The player can resize the window."});
    reflectStruct<SaveSettings>("illusion.SaveSettings", 1, structs)
        .meta({.displayName = "Saved games", .docsAnchor = "manual/runtime.md#project-settings"})
        .field("cloud", &SaveSettings::cloud,
               {.description = "Mirror slot files to the store's cloud (Steam Cloud) when it has one."});
    reflectStruct<DecalSettings>("illusion.DecalSettings", 1, structs)
        .meta({.displayName = "Decals", .docsAnchor = "manual/runtime.md#project-settings"})
        .field(
            "capacity", &DecalSettings::capacity,
            {.description = "Live spawned decals before the oldest is replaced.", .min = 1.0, .max = 65536.0})
        .field("materialCapacity", &DecalSettings::materialCapacity,
               {.description = "Distinct decal materials game code may use.", .min = 1.0, .max = 1024.0});
    reflectStruct<LoadingSettings>("illusion.LoadingSettings", 1, structs)
        .meta({.displayName = "Scene loading", .docsAnchor = "manual/runtime.md#loading-and-scene-changes"})
        .field("holdUntilReady", &LoadingSettings::holdUntilReady,
               {.description = "Physics, AI and navigation wait until the scene's colliders, navmeshes, "
                               "behaviour trees and animation graphs are loaded."});
    reflectStruct<UserSettings>("illusion.UserSettings", 1, structs)
        .meta({.displayName = "Player settings", .docsAnchor = "manual/runtime.md#runtime-settings"})
        .field("windowMode", &UserSettings::windowMode)
        .field("width", &UserSettings::width, {.min = 1.0, .max = static_cast<f64>(kMaxResolutionSetting)})
        .field("height", &UserSettings::height, {.min = 1.0, .max = static_cast<f64>(kMaxResolutionSetting)})
        .field("vsync", &UserSettings::vsync)
        .field("maxFramesPerSecond", &UserSettings::maxFramesPerSecond,
               {.description = "0 for no limit.", .max = static_cast<f64>(kMaxFrameLimit)})
        .field("renderScale", &UserSettings::renderScale,
               {.min = static_cast<f64>(kMinRenderScale), .max = static_cast<f64>(kMaxRenderScale)})
        .field("quality", &UserSettings::quality)
        .field("depthOfField", &UserSettings::depthOfField)
        .field("motionBlur", &UserSettings::motionBlur)
        .field("masterVolume", &UserSettings::masterVolume,
               {.min = 0.0, .max = static_cast<f64>(kMaxVolumeSetting)})
        .field("busVolumes", &UserSettings::busVolumes,
               {.description = "Per bus: Sfx, Music, Ambience, Dialogue, Ui.",
                .min = 0.0,
                .max = static_cast<f64>(kMaxVolumeSetting)});
}

void reflectRuntimeStructs()
{
    reflectRuntimeStructs(ComponentRegistry::instance());
}

Expected<void, std::string> loadProjectSettings(const VirtualFileSystem& files, ProjectSettings& settings)
{
    std::string text;
    if (auto read = loadFile(files, kPhysicsSettingsFile, settings.physics, text); !read)
    {
        return read;
    }
    if (auto read = loadFile(files, kAudioSettingsFile, settings.audio, text); !read)
    {
        return read;
    }
    if (auto read = loadFile(files, kInputSettingsFile, settings.input, text); !read)
    {
        return read;
    }
    if (auto read = loadFile(files, kRenderSettingsFile, settings.render, text); !read)
    {
        return read;
    }
    if (auto read = loadFile(files, kWindowSettingsFile, settings.window, text); !read)
    {
        return read;
    }
    if (auto read = loadFile(files, kSaveSettingsFile, settings.save, text); !read)
    {
        return read;
    }
    if (auto read = loadFile(files, kDecalSettingsFile, settings.decals, text); !read)
    {
        return read;
    }
    return loadFile(files, kLoadingSettingsFile, settings.loading, text);
}

} // namespace illusion
