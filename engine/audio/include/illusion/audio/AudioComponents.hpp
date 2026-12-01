#pragma once

/// @file
/// ECS components played by AudioWorld: AudioSource (a sound emitted by an Entity) and AudioListener (the
/// ears, usually on the camera Entity).

#include <illusion/core/AssetRef.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Component.hpp>
#include <illusion/ecs/Reflection.hpp>

#include <array>
#include <string>
#include <vector>

namespace illusion
{

/// Cone angle in radians that covers every direction: a sound cone this wide has no effect.
inline constexpr f32 kAudioFullCone = 6.28318531f;

/// Mixer bus. Every sound plays through one bus; each bus has its own volume and can be paused (see
/// AudioWorld::setBusVolume()), for example for a settings menu or a pause screen.
enum class AudioBus : u8
{
    Sfx,      ///< Sound effects.
    Music,    ///< Music.
    Ambience, ///< Ambient loops (wind, rooms, crowds).
    Dialogue, ///< Voices.
    Ui,       ///< Menu and interface sounds (usually not paused with the game).
};

/// Number of mixer buses.
inline constexpr u32 kAudioBusCount = 5;

/// How the volume of a spatial sound falls off with its distance d from the listener. Distances are
/// clamped to [minDistance, maxDistance] first.
enum class AudioAttenuation : u8
{
    None,        ///< No attenuation.
    Inverse,     ///< minDistance / (minDistance + rolloff * (d - minDistance)); sounds natural.
    Linear,      ///< 1 - rolloff * (d - minDistance) / (maxDistance - minDistance); silent at maxDistance
                 ///< when rolloff is 1.
    Exponential, ///< (d / minDistance)^-rolloff.
};

/// Marks the Entity whose Transform hears spatial sounds (forward is -z, up is +y). Put it on the camera
/// Entity. If several Entities have one, the first one found is used; without any, the listener is at the
/// origin looking along -z.
struct AudioListener
{
};

/// Handle to a clip loaded or created by an AudioWorld.
struct AudioClipHandle
{
    u32 index = 0;      ///< Slot in the AudioWorld's clip table.
    u32 generation = 0; ///< 0 for the invalid handle; changes when the slot is reused.

    /// True unless this is the default (invalid) handle. Use AudioWorld::clipInfo() to check that the
    /// clip is still loaded.
    [[nodiscard]] constexpr bool valid() const noexcept { return generation != 0; }

    /// Handles are equal when index and generation match.
    friend constexpr bool operator==(const AudioClipHandle&, const AudioClipHandle&) noexcept = default;
};

/// A sound emitted by an Entity. Spatial sounds are positioned at the Entity's Transform; AudioWorld
/// derives their velocity (for the doppler effect) from how the Transform moves.
///
/// Changes to the fields take effect on the next AudioWorld::update(); a new clip takes effect on the next
/// AudioWorld::play().
struct AudioSource
{
    AssetRef clip{};              ///< The clip: a WAV, FLAC, MP3 or Ogg Vorbis file (saved as its path).
    AudioBus bus = AudioBus::Sfx; ///< Mixer bus.
    f32 volume = 1.0f;            ///< Linear gain (at least 0).
    f32 pitch = 1.0f;             ///< Playback speed, clamped to [1/16, 16].
    f32 pan = 0.0f;               ///< Stereo balance in [-1, 1] (left to right).
    bool loop = false;            ///< Restarts at the end instead of stopping.
    bool playOnStart = true;      ///< Starts when the AudioWorld first sees the Entity.
    bool spatial = true;          ///< 3D sound at the Transform; false plays it as is.
    bool stream = false;          ///< Decodes while playing instead of on load (music).
    AudioAttenuation attenuation = AudioAttenuation::Inverse; ///< Distance attenuation model.
    f32 minDistance = 1.0f;    ///< Distance in m within which the volume is full.
    f32 maxDistance = 1000.0f; ///< Distance in m beyond which it no longer falls.
    f32 rolloff = 1.0f;        ///< Steepness of the attenuation.
    f32 dopplerFactor = 1.0f;  ///< Strength of the doppler effect (0 disables it).
    u32 priority = 128; ///< When all voices are in use, a sound takes the voice of a lower or equal one.
    /// Cutoff in Hz of a low-pass filter that muffles the sound (behind walls, under water); 0 turns the
    /// filter off.
    f32 lowPassCutoff = 0.0f;
    f32 reverbSend =
        0.0f; ///< Share of the sound sent to the reverb (see AudioWorld::setReverb()), in [0, 1].
    /// Spatial: the sound is at full volume within this angle in radians around the Entity's forward
    /// axis (-z of its Transform). kAudioFullCone (the default) makes the sound omnidirectional.
    f32 coneInnerAngle = kAudioFullCone;
    /// Spatial: outside this angle (at least coneInnerAngle) the volume is coneOuterVolume; between the
    /// two angles it fades.
    f32 coneOuterAngle = kAudioFullCone;
    f32 coneOuterVolume = 0.0f; ///< Spatial: linear gain behind the cone, in [0, 1].
};

/// Runtime state of an AudioSource. Added and removed by AudioWorld; not saved in scenes.
struct AudioPlayback
{
    static constexpr u32 kNoVoice = 0xFFFFFFFFu; ///< Not playing.

    AudioClipHandle clip;        ///< The resolved clip (invalid if it could not be loaded).
    u32 voice = kNoVoice;        ///< Voice playing the sound.
    u32 serial = 0;              ///< Identifies the playback on that voice.
    Vec3 previousPosition{0.0f}; ///< Transform position at the previous update (for the velocity).
    bool pendingStart = false;   ///< Waiting for its clip to finish loading before it starts.
};

/// A part of a music clip that plays from its start and, when it loops, repeats from loopStart to its end
/// (reflected as "illusion.MusicSection"). Times are in seconds of the clip.
struct MusicSection
{
    std::string name;     ///< Name that AudioWorld::playMusic() selects it by.
    f32 start = 0.0f;     ///< Where it starts.
    f32 end = 0.0f;       ///< Where it ends; 0 (or a time past the clip) is the end of the clip.
    f32 loopStart = 0.0f; ///< Where a loop starts again, kept between start and end: an intro before it.
    bool loop = true;     ///< Repeats until other music plays; false stops at its end.
};

/// A piece of music with named sections (reflected as "illusion.MusicTrack"). One track plays at a time:
/// AudioWorld::playMusic() cross-fades from the music playing to a section of a track.
struct MusicTrack
{
    AssetRef clip{};                    ///< The clip: a WAV, FLAC, MP3 or Ogg Vorbis file.
    std::vector<MusicSection> sections; ///< Its sections; without any, the whole clip loops.
    AudioBus bus = AudioBus::Music;     ///< Mixer bus.
    f32 volume = 1.0f;                  ///< Linear gain (at least 0).
    bool stream = true;                 ///< Decodes while playing instead of on load.
    bool playOnStart = false;           ///< Plays when the AudioWorld first sees the Entity.
    std::string startSection;           ///< playOnStart: the section; empty for the first.
    f32 fadeIn = 1.0f;                  ///< playOnStart: seconds of the fade in.
};

/// Runtime state of a MusicTrack the AudioWorld has seen (added and removed by AudioWorld; not saved).
struct MusicPlayback
{
    bool current = false; ///< It is the music started last (playing, loading or fading in).
};

/// Volume and filters a MixerSnapshot gives one bus (reflected as "illusion.MixerBusSettings").
struct MixerBusSettings
{
    f32 volume = 1.0f;         ///< Linear gain multiplied with the bus volume.
    f32 lowPassCutoff = 0.0f;  ///< Low-pass cutoff in Hz; 0 leaves the bus open.
    f32 highPassCutoff = 0.0f; ///< High-pass cutoff in Hz; 0 leaves the bus open.
};

/// A mix the game blends in and out, such as a pause menu, underwater or combat (reflected as
/// "illusion.MixerSnapshot"). At weight 1 it multiplies the master and bus volumes by its own and filters the
/// buses; at 0 it changes nothing; between them volumes blend linearly and cutoffs in octaves. Several
/// snapshots multiply their volumes, the lowest low-pass and the highest high-pass win.
struct MixerSnapshot
{
    f32 masterVolume = 1.0f;                              ///< Multiplies the master volume.
    std::array<MixerBusSettings, kAudioBusCount> buses{}; ///< In AudioBus order.
    f32 weight = 0.0f;       ///< Target weight in [0, 1]; the scene starts at it.
    f32 blendSeconds = 0.5f; ///< Seconds a change of the whole weight takes, in real time; 0 at once.
};

/// Weight of a MixerSnapshot as blended so far (runtime only, written by AudioWorld).
struct MixerSnapshotState
{
    f32 weight = 0.0f; ///< In [0, 1].
};

/// Reflects AudioSource ("illusion.AudioSource"), AudioListener ("illusion.AudioListener"), MusicTrack
/// ("illusion.MusicTrack") and MixerSnapshot ("illusion.MixerSnapshot") with editor metadata, the runtime
/// states AudioPlayback, MusicPlayback and MixerSnapshotState (TypeMeta::transient), and the structs
/// AudioReverbSettings, AudioBusFilter, MusicSection and MixerBusSettings ("illusion.<Name>") in
/// registry.structs().
void reflectAudioComponents(ComponentRegistry& registry = ComponentRegistry::instance());

} // namespace illusion

/// Names of AudioBus values in scene files.
template <>
struct illusion::EnumReflection<illusion::AudioBus>
{
    /// Value names.
    static constexpr std::array kValues{illusion::EnumValue{"Sfx", 0}, illusion::EnumValue{"Music", 1},
                                        illusion::EnumValue{"Ambience", 2},
                                        illusion::EnumValue{"Dialogue", 3}, illusion::EnumValue{"Ui", 4}};
};

/// Names of AudioAttenuation values in scene files.
template <>
struct illusion::EnumReflection<illusion::AudioAttenuation>
{
    /// Value names.
    static constexpr std::array kValues{illusion::EnumValue{"None", 0}, illusion::EnumValue{"Inverse", 1},
                                        illusion::EnumValue{"Linear", 2},
                                        illusion::EnumValue{"Exponential", 3}};
};
