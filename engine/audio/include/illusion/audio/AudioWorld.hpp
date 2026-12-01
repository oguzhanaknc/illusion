#pragma once

/// @file
/// Sound playback for a World: clips, a mixer with buses, 3D sound and the audio device.
///
/// @code
/// illusion::AudioWorld audio(world, files);
/// world.create(illusion::Transform{}, illusion::AudioListener{}, camera);
/// illusion::AudioSource fire;
/// fire.clip = illusion::AssetRef("game:/audio/fire.ogg");
/// fire.loop = true;
/// world.create(fireTransform, fire);
/// // every frame:
/// audio.update(frameSeconds); // starts new sources, moves 3D sounds, hands the mix to the audio thread
/// @endcode

#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/audio/AudioComponents.hpp>
#include <illusion/audio/AudioTypes.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Entity.hpp>

#include <memory>
#include <optional>
#include <span>
#include <string_view>

namespace illusion
{

class VirtualFileSystem;
class World;

/// Where mixed audio goes.
enum class AudioOutput : u8
{
    Device,  ///< The default audio device; falls back to Null if none can be opened.
    Null,    ///< No sound card: a device thread consumes the mix in real time (servers, CI).
    Offline, ///< No device: the caller pulls the mix with AudioWorld::render() (tests, offline rendering).
};

/// Creation parameters for AudioWorld.
struct AudioWorldDesc
{
    AudioOutput output = AudioOutput::Device; ///< Where the mix goes.
    u32 sampleRate = 0;          ///< Mixing rate in Hz; 0 uses the device's rate (48000 without a device).
    u32 maxVoices = 128;         ///< Sounds that can play at the same time.
    u32 periodMilliseconds = 10; ///< Device buffer period: lower means less latency, more wake-ups.
    f32 speedOfSound = 343.3f;   ///< In m/s, for the doppler effect.
    /// Loads the clips of AudioSources and of AudioWorld::requestClip() in the background. Null loads
    /// them on the calling thread. The streamer must outlive the AudioWorld, and the game calls its
    /// update() (which publishes finished loads) before AudioWorld::update(). Clips loaded through it are
    /// loaded again when AssetStreamer::reload() reports their file: the handle stays the same, voices on the
    /// old data stop and the AudioSources that played them start again on the new data (the old data stays
    /// when the reload fails).
    AssetStreamer* streamer = nullptr;
};

/// Counters for profiling and debugging.
struct AudioStats
{
    u32 activeVoices = 0;     ///< Voices playing (or paused on a bus).
    u32 droppedSounds = 0;    ///< Sounds that could not start because every voice had a higher priority.
    u32 stolenVoices = 0;     ///< Voices taken from lower-priority sounds.
    u32 clips = 0;            ///< Loaded clips.
    u32 loadingClips = 0;     ///< Clips loading in the background.
    usize clipBytes = 0;      ///< Memory held by loaded clips.
    u32 clipReloads = 0;      ///< Streamed clips reloaded after their file changed, since construction.
    u64 mixerAllocations = 0; ///< Blocks the mixer took from the system allocator; constant after start-up.
};

/// Plays the AudioSource Entities of a World and one-shot sounds through a mixer with buses.
///
/// The game thread calls update() once per frame; mixing runs on the audio device's thread (or in
/// render() for AudioOutput::Offline) and never allocates memory or waits for the game thread. Playback
/// and mixer calls change what the game thread asks for; the audio thread hears about it at the next
/// update(). The World and the VirtualFileSystem must outlive the AudioWorld. Not thread-safe: call it
/// from one thread, outside of World queries.
class AudioWorld : NonCopyable
{
public:
    /// Opens the output and creates the mixer. Clips are read through @p files.
    AudioWorld(World& world, const VirtualFileSystem& files, const AudioWorldDesc& desc = {});

    /// Stops the output, frees every clip and removes the AudioPlayback components.
    ~AudioWorld();

    /// Synchronizes the mixer with the World and publishes the result to the audio thread:
    /// - AudioSource Entities seen for the first time get an AudioPlayback component and load their clip
    ///   (in the background with AudioWorldDesc::streamer); those with AudioSource::playOnStart start
    ///   playing, or start once their clip has loaded.
    /// - Clips that finished loading in the background become ready.
    /// - Sounds of destroyed Entities, of Entities that lost their AudioSource and of Inactive Entities
    ///   (Hierarchy.hpp) stop; an Inactive Entity counts as new when it becomes active again. An Inactive
    ///   AudioListener is ignored.
    /// - Volumes, pitches, buses and the positions and velocities of spatial sounds and of the listener
    ///   are updated. Velocities are the Transform movement divided by @p deltaSeconds.
    /// - Finished sounds release their voices.
    /// - MusicTrack Entities seen for the first time with MusicTrack::playOnStart play (playMusic()); music
    ///   whose clip finished loading starts, and music whose track was destroyed or became Inactive fades
    ///   out.
    /// - MixerSnapshot Entities seen for the first time start at their weight (a MixerSnapshotState is
    ///   added); the others move towards it by @p realDeltaSeconds / blendSeconds, so that a pause menu
    ///   blends while the game is paused. The blended snapshots scale the bus volumes and filters published.
    void update(f64 deltaSeconds, f64 realDeltaSeconds);

    /// update(deltaSeconds, deltaSeconds).
    void update(f64 deltaSeconds);

    /// @name Clips
    /// @{

    /// Loads (or returns the already loaded) clip at @p virtualPath. Returns an invalid handle and logs a
    /// warning if the file cannot be read or decoded. Clips stay loaded until unloadClip(). If the clip is
    /// still loading in the background (requestClip()), returns its handle without waiting.
    AudioClipHandle loadClip(std::string_view virtualPath, AudioClipMode mode = AudioClipMode::Decode);

    /// Starts loading the clip at @p virtualPath through AudioWorldDesc::streamer and returns its handle
    /// at once; clipState() tells when it is ready (after a later update()). Without a streamer this is
    /// loadClip(). Requests for a clip that is loaded or loading return the same handle.
    AudioClipHandle requestClip(std::string_view virtualPath, AudioClipMode mode = AudioClipMode::Decode);

    /// Loading state of @p clip: Ready once it can play, Loading while it loads in the background, and
    /// Failed for invalid or unloaded handles and clips that could not be loaded.
    [[nodiscard]] AssetState clipState(AudioClipHandle clip) const noexcept;

    /// Creates a clip from interleaved PCM samples in [-1, 1] with @p channels channels at @p sampleRate Hz
    /// (converted to the mixing rate; more than two channels are downmixed to stereo).
    AudioClipHandle createClip(std::span<const f32> samples, u32 channels, u32 sampleRate);

    /// Unloads a clip. Its handle becomes invalid at once; its memory is freed when no voice plays it.
    void unloadClip(AudioClipHandle clip);

    /// Properties of a loaded clip, or std::nullopt for an invalid or unloaded handle (or a clip that is
    /// not ready yet).
    [[nodiscard]] std::optional<AudioClipInfo> clipInfo(AudioClipHandle clip) const;

    /// @}

    /// @name Playback
    /// @{

    /// Starts (or restarts) the AudioSource of @p entity, reloading its clip path if it changed.
    void play(Entity entity);

    /// Stops the sound of @p entity.
    void stop(Entity entity);

    /// True if the sound of @p entity is playing, as of the last update().
    [[nodiscard]] bool isPlaying(Entity entity) const;

    /// Plays @p clip without an Entity. Returns an invalid handle if the clip is invalid or not ready yet,
    /// or if no voice is free for its priority.
    AudioVoiceHandle playOneShot(AudioClipHandle clip, const AudioPlayParams& params = {});

    /// Stops a sound started with playOneShot().
    void stop(AudioVoiceHandle voice);

    /// True if the sound is playing, as of the last update().
    [[nodiscard]] bool isPlaying(AudioVoiceHandle voice) const;

    /// @}

    /// @name Music
    /// @{

    /// Plays the section named @p section of the MusicTrack of @p track (the first section for an empty name;
    /// the whole clip, looping, for a track without sections) and fades it in over @p fadeSeconds while the
    /// music playing before fades out over the same time: a cross-fade, or a change of section when
    /// @p track already plays. The fades run on the audio thread, sample by sample, in real time. Returns
    /// false (and changes nothing) for an Entity without a MusicTrack, an Inactive one, an unknown section
    /// or a clip that cannot be loaded. A clip still loading starts when it is ready.
    bool playMusic(Entity track, std::string_view section = {}, f32 fadeSeconds = 1.0f);

    /// Fades out the music over @p fadeSeconds (0: at once).
    void stopMusic(f32 fadeSeconds = 1.0f);

    /// The music started last, or a null track.
    [[nodiscard]] MusicStatus music() const noexcept;

    /// @}

    /// @name Mixer snapshots
    /// @{

    /// Sets the target weight (clamped to [0, 1]) and blendSeconds of the MixerSnapshot of @p snapshot; the
    /// weight moves there in the next updates. False for an Entity without one.
    bool blendSnapshot(Entity snapshot, f32 weight, f32 blendSeconds);

    /// The weight a MixerSnapshot has blended to (0 before the update that first sees it).
    [[nodiscard]] f32 snapshotWeight(Entity snapshot) const;

    /// @}

    /// @name Mixer
    /// @{

    /// Sets the master volume (linear gain, at least 0).
    void setMasterVolume(f32 volume);

    /// Master volume.
    [[nodiscard]] f32 masterVolume() const noexcept;

    /// Sets the volume of @p bus (linear gain, at least 0); MixerSnapshots scale it in the mix.
    void setBusVolume(AudioBus bus, f32 volume);

    /// Volume of @p bus.
    [[nodiscard]] f32 busVolume(AudioBus bus) const noexcept;

    /// Pauses or resumes every sound on @p bus; paused sounds keep their position.
    void setBusPaused(AudioBus bus, bool paused);

    /// True if @p bus is paused by setBusPaused() (the game pause of setGamePaused() is not included).
    [[nodiscard]] bool isBusPaused(AudioBus bus) const noexcept;

    /// Whether @p bus stops while the game is paused (setGamePaused()). Sfx, Ambience and Dialogue are
    /// pausable at the start; Music and Ui keep playing.
    void setBusPausable(AudioBus bus, bool pausable);

    /// True if @p bus stops while the game is paused.
    [[nodiscard]] bool isBusPausable(AudioBus bus) const noexcept;

    /// Pauses or resumes every pausable bus with the game (ADR 0068), apart from setBusPaused(): a bus plays
    /// while it is neither paused itself nor pausable during a game pause. Paused sounds keep their position.
    void setGamePaused(bool paused) noexcept;

    /// True while the game is paused (setGamePaused()).
    [[nodiscard]] bool isGamePaused() const noexcept;

    /// Sets the filters of @p bus (cutoffs are clamped below half the mixing rate).
    void setBusFilter(AudioBus bus, const AudioBusFilter& filter);

    /// Filters of @p bus.
    [[nodiscard]] AudioBusFilter busFilter(AudioBus bus) const noexcept;

    /// Sets the reverb that AudioSource::reverbSend and AudioPlayParams::reverbSend feed. Sounds on a
    /// paused bus stop feeding it; the tail of the reverb keeps ringing.
    void setReverb(const AudioReverbSettings& settings);

    /// The reverb settings.
    [[nodiscard]] const AudioReverbSettings& reverb() const noexcept;

    /// @}

    /// The output in use (Device falls back to Null when no device can be opened).
    [[nodiscard]] AudioOutput output() const noexcept;

    /// Mixing rate in Hz.
    [[nodiscard]] u32 sampleRate() const noexcept;

    /// Channels of the mix (always 2: stereo).
    [[nodiscard]] static constexpr u32 channelCount() noexcept { return 2; }

    /// Counters for profiling and debugging.
    [[nodiscard]] AudioStats stats() const noexcept;

    /// AudioOutput::Offline only: mixes the next @p samples.size() / 2 frames into @p samples
    /// (interleaved stereo), as the audio thread does with a device. Applies the state published by the
    /// last update(). May run on another thread than update(), but not concurrently with itself.
    void render(std::span<f32> samples);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace illusion
