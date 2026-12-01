// Music tracks with sections and mixer snapshots (ADR 0068), measured on audio mixed offline.

#include "AudioTestSupport.hpp"

#include <illusion/assets/AssetStreamer.hpp>
#include <illusion/audio/AudioWorld.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/ecs/World.hpp>

#include <doctest/doctest.h>

#include <memory>
#include <string_view>
#include <vector>

using namespace illusion;
using namespace illusion::test;

namespace
{

constexpr u32 kSecond = kRate;

// One second whose frame i holds 0.9 * i / kSecond, so that a sample tells where in the clip it came from.
std::vector<f32> ramp()
{
    std::vector<f32> samples(kSecond);
    for (u32 i = 0; i < kSecond; ++i)
    {
        samples[i] = 0.9f * static_cast<f32>(i) / static_cast<f32>(kSecond);
    }
    return samples;
}

f32 rampAt(u64 frame)
{
    return 0.9f * static_cast<f32>(frame) / static_cast<f32>(kSecond);
}

MusicTrack trackOf(std::string_view clip, bool stream = false)
{
    MusicTrack track;
    track.clip = AssetRef(clip);
    track.stream = stream;
    return track;
}

f32 left(const std::vector<f32>& stereo, usize frame)
{
    return stereo[frame * 2];
}

// A one-shot on @p bus that holds 0.5 for as long as the test runs.
void playSteady(Fixture& f, AudioBus bus, std::span<const f32> samples = {})
{
    const std::vector<f32> held = constant(0.5f, 480);
    const AudioClipHandle clip =
        f.audio->createClip(samples.empty() ? std::span<const f32>(held) : samples, 1, kRate);
    AudioPlayParams params;
    params.bus = bus;
    params.loop = true;
    REQUIRE(f.audio->playOneShot(clip, params).valid());
}

} // namespace

TEST_CASE("playMusic cross-fades linearly from the music playing to another track over the fade")
{
    Fixture f;
    f.writeWav("test:/up.wav", constant(0.5f, kSecond));
    f.writeWav("test:/down.wav", constant(-0.5f, kSecond));
    MusicTrack upTrack = trackOf("test:/up.wav");
    const Entity up = f.world.create(upTrack);
    const Entity down = f.world.create(trackOf("test:/down.wav"));
    REQUIRE(f.audio->playMusic(up, {}, 0.0f));
    CHECK(f.audio->music().track == up);
    CHECK(f.audio->music().section == kNoMusicSection);
    const std::vector<f32> before = f.mix(480);
    CHECK(left(before, 10) == doctest::Approx(0.5f).epsilon(0.001));
    CHECK(left(before, 479) == doctest::Approx(0.5f).epsilon(0.001));

    constexpr u32 kFade = 4800; // 0.1 s
    REQUIRE(f.audio->playMusic(down, {}, 0.1f));
    CHECK(f.audio->music().track == down);
    const std::vector<f32> fade = f.mix(kFade + 960);
    for (const u32 frame : {0u, 1200u, 2400u, 3600u, 4700u})
    {
        const f32 t = static_cast<f32>(frame) / static_cast<f32>(kFade);
        CHECK(left(fade, frame) == doctest::Approx(0.5f * (1.0f - t) - 0.5f * t).epsilon(0.01));
    }
    CHECK(left(fade, kFade + 100) == doctest::Approx(-0.5f).epsilon(0.001));
    CHECK(left(fade, kFade + 900) == doctest::Approx(-0.5f).epsilon(0.001));

    // The faded-out voice is released; the new one keeps playing.
    f.audio->update(0.0);
    CHECK(f.audio->stats().activeVoices == 1);
    CHECK(f.world.get<MusicPlayback>(down).current);
    CHECK_FALSE(f.world.get<MusicPlayback>(up).current);
}

TEST_CASE("the same cross-fade mixes the same samples twice")
{
    const auto run = [] {
        Fixture f;
        f.writeWav("test:/a.wav", sine(220.0f, kSecond));
        f.writeWav("test:/b.wav", sine(330.0f, kSecond));
        const Entity a = f.world.create(trackOf("test:/a.wav", true));
        const Entity b = f.world.create(trackOf("test:/b.wav"));
        REQUIRE(f.audio->playMusic(a, {}, 0.05f));
        std::vector<f32> out = f.mix(1024, 1.0 / 60.0);
        REQUIRE(f.audio->playMusic(b, {}, 0.2f));
        for (int update = 0; update < 12; ++update)
        {
            const std::vector<f32> more = f.mix(800, 1.0 / 60.0);
            out.insert(out.end(), more.begin(), more.end());
        }
        return out;
    };
    const std::vector<f32> first = run();
    CHECK(first == run());
    CHECK(peak(first) > 0.1f);
}

TEST_CASE("a section plays from its start and loops from its loop start to its end")
{
    for (const bool stream : {false, true})
    {
        CAPTURE(stream);
        Fixture f;
        f.writeWav("test:/ramp.wav", ramp());
        MusicTrack track = trackOf("test:/ramp.wav", stream);
        track.sections.push_back(
            {.name = "intro", .start = 0.0f, .end = 0.1f, .loopStart = 0.0f, .loop = false});
        track.sections.push_back(
            {.name = "loop", .start = 0.25f, .end = 0.75f, .loopStart = 0.5f, .loop = true});
        const Entity music = f.world.create(track);
        REQUIRE(f.audio->playMusic(music, "loop", 0.0f));
        CHECK(f.audio->music().section == 1);
        const std::vector<f32> out = f.mix(60000);
        // Frames [12000, 36000) once, then [24000, 36000) again and again.
        const auto expected = [](u64 k) {
            return k < 24000 ? rampAt(12000 + k) : rampAt(24000 + (k - 24000) % 12000);
        };
        for (const u64 k :
             {10ull, 11990ull, 23990ull, 24010ull, 35990ull, 36010ull, 47990ull, 48010ull, 59990ull})
        {
            CAPTURE(k);
            CHECK(left(out, k) == doctest::Approx(expected(k)).epsilon(0.002));
        }
        f.audio->update(0.0);
        CHECK(f.audio->music().track == music);

        // A section that does not loop ends, and so does the music.
        REQUIRE(f.audio->playMusic(music, "intro", 0.0f));
        const std::vector<f32> intro = f.mix(9600);
        CHECK(left(intro, 2400) == doctest::Approx(rampAt(2400)).epsilon(0.002));
        CHECK(peak(std::span(intro).subspan(4900 * 2)) == 0.0f);
        f.audio->update(0.0);
        CHECK(f.audio->music().track.isNull());
        CHECK(f.audio->stats().activeVoices == 0);
    }
}

TEST_CASE("sections are clamped to the clip and a loop start before the start begins the loop there")
{
    Fixture f;
    f.writeWav("test:/ramp.wav", ramp());
    MusicTrack track = trackOf("test:/ramp.wav");
    track.sections.push_back({.name = "tail", .start = 0.9f, .end = 5.0f, .loopStart = 0.1f, .loop = true});
    const Entity music = f.world.create(track);
    REQUIRE(f.audio->playMusic(music, {}, 0.0f));
    const std::vector<f32> out = f.mix(12000);
    CHECK(left(out, 100) == doctest::Approx(rampAt(43300)).epsilon(0.002));
    CHECK(left(out, 4900) == doctest::Approx(rampAt(43300)).epsilon(0.002)); // 4800 frames later: looped
}

TEST_CASE("playMusic changes the section of the playing track with a cross-fade and ignores the one playing")
{
    Fixture f;
    f.writeWav("test:/ramp.wav", ramp());
    MusicTrack track = trackOf("test:/ramp.wav");
    track.sections.push_back({.name = "low", .start = 0.0f, .end = 0.1f, .loopStart = 0.0f, .loop = true});
    track.sections.push_back({.name = "high", .start = 0.9f, .end = 1.0f, .loopStart = 0.9f, .loop = true});
    const Entity music = f.world.create(track);
    REQUIRE(f.audio->playMusic(music, "low", 0.0f));
    f.mix(480);
    REQUIRE(f.audio->playMusic(music, "low", 1.0f)); // already playing: nothing changes
    f.audio->update(0.0);
    CHECK(f.audio->stats().activeVoices == 1);

    REQUIRE(f.audio->playMusic(music, "high", 0.05f));
    CHECK(f.audio->music().section == 1);
    const std::vector<f32> out = f.mix(4800);
    CHECK(left(out, 4000) == doctest::Approx(rampAt(43200 + 4000)).epsilon(0.002));
    f.audio->update(0.0);
    CHECK(f.audio->stats().activeVoices == 1);
}

TEST_CASE("playMusic refuses unknown sections, Inactive tracks and Entities without a track")
{
    Fixture f;
    f.writeWav("test:/ramp.wav", ramp());
    MusicTrack track = trackOf("test:/ramp.wav");
    track.sections.push_back({.name = "a", .start = 0.0f, .end = 0.0f, .loopStart = 0.0f, .loop = true});
    const Entity music = f.world.create(track);
    CHECK_FALSE(f.audio->playMusic(music, "missing", 0.0f));
    CHECK_FALSE(f.audio->playMusic(f.world.create(Transform{}), {}, 0.0f));
    CHECK_FALSE(f.audio->playMusic(kNullEntity, {}, 0.0f));
    const Entity missing = f.world.create(trackOf("test:/missing.wav"));
    CHECK_FALSE(f.audio->playMusic(missing, {}, 0.0f));
    f.world.emplace<Inactive>(music);
    CHECK_FALSE(f.audio->playMusic(music, "a", 0.0f));
    CHECK(f.audio->music().track.isNull());
}

TEST_CASE("a track that plays on start fades in, and music fades out when stopped or when its track goes")
{
    Fixture f;
    f.writeWav("test:/up.wav", constant(0.5f, kSecond));
    MusicTrack track = trackOf("test:/up.wav");
    track.sections.push_back({.name = "first", .start = 0.0f, .end = 0.0f, .loopStart = 0.0f, .loop = true});
    track.sections.push_back({.name = "second", .start = 0.5f, .end = 0.0f, .loopStart = 0.5f, .loop = true});
    track.playOnStart = true;
    track.startSection = "second";
    track.fadeIn = 0.1f;
    track.volume = 0.5f;
    const Entity music = f.world.create(track);
    const std::vector<f32> start = f.mix(9600);
    CHECK(f.audio->music().track == music);
    CHECK(f.audio->music().section == 1);
    CHECK(left(start, 2400) == doctest::Approx(0.125f).epsilon(0.01)); // half way in, at half volume
    CHECK(left(start, 9000) == doctest::Approx(0.25f).epsilon(0.001));

    f.audio->stopMusic(0.1f);
    CHECK(f.audio->music().track.isNull());
    const std::vector<f32> stop = f.mix(9600);
    CHECK(left(stop, 2400) == doctest::Approx(0.125f).epsilon(0.01));
    CHECK(peak(std::span(stop).subspan(4900 * 2)) == 0.0f);
    f.audio->update(0.0);
    CHECK(f.audio->stats().activeVoices == 0);

    REQUIRE(f.audio->playMusic(music, "first", 0.0f));
    f.mix(480);
    f.world.destroy(music);
    const std::vector<f32> gone = f.mix(48000); // the fade of the last request: none
    CHECK(peak(std::span(gone).subspan(480 * 2)) == 0.0f);
    CHECK(f.audio->music().track.isNull());
}

TEST_CASE("music waits for a clip that loads in the background")
{
    JobSystem jobs(JobSystemDesc{2, 256});
    test::TempDirectory directory;
    VirtualFileSystem files;
    REQUIRE(files.mount("test", directory.path, MountAccess::ReadWrite) == FileError::None);
    REQUIRE(files.writeFile("test:/up.wav", makeWav(constant(0.5f, kSecond), 1, kRate)) == FileError::None);
    AssetStreamer streamer(files, jobs, AssetStreamerDesc{.cacheMount = ""});
    World world;
    {
        AudioWorldDesc desc;
        desc.output = AudioOutput::Offline;
        desc.sampleRate = kRate;
        desc.streamer = &streamer;
        AudioWorld audio(world, files, desc);
        const Entity music = world.create(trackOf("test:/up.wav", true));
        REQUIRE(audio.playMusic(music, {}, 0.0f));
        streamer.waitIdle();
        audio.update(0.0);
        CHECK_FALSE(audio.music().loading);
        std::vector<f32> out(960 * 2);
        audio.render(out);
        CHECK(left(out, 100) == doctest::Approx(0.5f).epsilon(0.001));
    }
}

TEST_CASE("a mixer snapshot blends bus volumes in real time, also while the game is paused")
{
    Fixture f;
    playSteady(f, AudioBus::Sfx);
    playSteady(f, AudioBus::Music);
    MixerSnapshot pause;
    pause.buses[static_cast<u32>(AudioBus::Sfx)].volume = 0.0f;
    pause.blendSeconds = 1.0f;
    const Entity snapshot = f.world.create(pause);
    CHECK(f.audio->snapshotWeight(snapshot) == 0.0f);
    CHECK(rms(f.mix(960), 0, 100, 960) == doctest::Approx(1.0f).epsilon(0.001));
    REQUIRE(f.world.has<MixerSnapshotState>(snapshot));

    REQUIRE(f.audio->blendSnapshot(snapshot, 1.0f, 1.0f));
    f.audio->setGamePaused(true); // Sfx is pausable: the Music bus alone measures the blend
    f.audio->update(0.0, 0.25);
    CHECK(f.audio->snapshotWeight(snapshot) == doctest::Approx(0.25f));
    f.audio->setGamePaused(false);
    f.audio->update(0.0, 0.25);
    CHECK(f.audio->snapshotWeight(snapshot) == doctest::Approx(0.5f));
    CHECK(rms(f.mix(960), 0, 100, 960) == doctest::Approx(0.75f).epsilon(0.001));
    f.audio->update(0.0, 10.0);
    CHECK(f.audio->snapshotWeight(snapshot) == 1.0f);
    CHECK(rms(f.mix(960), 0, 100, 960) == doctest::Approx(0.5f).epsilon(0.001));
    CHECK(f.audio->busVolume(AudioBus::Sfx) == 1.0f); // the setting stays; only the mix changes

    // Blending back, at once with no blend time.
    REQUIRE(f.audio->blendSnapshot(snapshot, 0.0f, 0.0f));
    CHECK(rms(f.mix(960), 0, 100, 960) == doctest::Approx(1.0f).epsilon(0.001));
    CHECK_FALSE(f.audio->blendSnapshot(f.world.create(Transform{}), 1.0f, 1.0f));
}

TEST_CASE("snapshots multiply their volumes, start at their weight and are ignored while Inactive")
{
    Fixture f;
    playSteady(f, AudioBus::Dialogue);
    MixerSnapshot half;
    half.masterVolume = 0.5f;
    half.weight = 1.0f;
    MixerSnapshot quiet;
    quiet.buses[static_cast<u32>(AudioBus::Dialogue)].volume = 0.5f;
    quiet.weight = 1.0f;
    const Entity first = f.world.create(half);
    const Entity second = f.world.create(quiet);
    CHECK(rms(f.mix(960), 0, 100, 960) == doctest::Approx(0.125f).epsilon(0.001));
    CHECK(f.audio->snapshotWeight(first) == 1.0f);
    f.world.emplace<Inactive>(second);
    CHECK(rms(f.mix(960), 0, 100, 960) == doctest::Approx(0.25f).epsilon(0.001));
}

TEST_CASE("snapshot filters blend their cutoffs in octaves and the strongest filter wins")
{
    Fixture f;
    const std::vector<f32> hiss = sine(6000.0f, kRate);
    playSteady(f, AudioBus::Ambience, hiss);
    const f32 open = rms(f.mix(9600), 0, 4800, 9600);
    MixerSnapshot underwater;
    underwater.buses[static_cast<u32>(AudioBus::Ambience)].lowPassCutoff = 500.0f;
    underwater.blendSeconds = 1.0f;
    const Entity snapshot = f.world.create(underwater);
    f.mix(480);
    REQUIRE(f.audio->blendSnapshot(snapshot, 0.5f, 1.0f));
    f.audio->update(0.0, 0.5);
    const f32 halfway = rms(f.mix(9600), 0, 4800, 9600); // about 3.2 kHz
    f.audio->blendSnapshot(snapshot, 1.0f, 0.0f);
    const f32 closed = rms(f.mix(9600), 0, 4800, 9600); // 500 Hz
    CHECK(halfway < open * 0.6f);
    CHECK(closed < halfway * 0.2f);
    CHECK(f.audio->busFilter(AudioBus::Ambience).lowPassCutoff == 0.0f);

    // A bus filter of its own that is stronger stays.
    f.audio->setBusFilter(AudioBus::Ambience, {.lowPassCutoff = 200.0f, .highPassCutoff = 0.0f});
    const f32 own = rms(f.mix(9600), 0, 4800, 9600);
    CHECK(own < closed);
}

TEST_CASE("music and snapshots update without allocating")
{
    Fixture f;
    f.writeWav("test:/ramp.wav", ramp());
    MusicTrack track = trackOf("test:/ramp.wav");
    track.sections.push_back({.name = "loop", .start = 0.0f, .end = 0.5f, .loopStart = 0.1f, .loop = true});
    const Entity music = f.world.create(track);
    MixerSnapshot combat;
    combat.buses[static_cast<u32>(AudioBus::Music)].highPassCutoff = 200.0f;
    combat.blendSeconds = 2.0f;
    const Entity snapshot = f.world.create(combat);
    REQUIRE(f.audio->playMusic(music, "loop", 0.5f));
    REQUIRE(f.audio->blendSnapshot(snapshot, 1.0f, 2.0f));
    std::vector<f32> out(512 * 2);
    f.audio->update(1.0 / 60.0);
    f.audio->render(out);
    const test::ScopedAllocationCounter allocations;
    for (int update = 0; update < 60; ++update)
    {
        f.audio->update(1.0 / 60.0);
        f.audio->render(out);
    }
    CHECK(allocations.count() == 0);
    CHECK(f.audio->snapshotWeight(snapshot) > 0.4f);
}

TEST_CASE("music tracks and mixer snapshots are saved in scenes and their runtime states are not")
{
    reflectCoreComponents();
    reflectAudioComponents();
    Fixture f;
    f.writeWav("test:/ramp.wav", ramp());
    MusicTrack track = trackOf("test:/ramp.wav", true);
    track.sections.push_back(
        {.name = "intro", .start = 0.5f, .end = 0.75f, .loopStart = 0.6f, .loop = false});
    track.bus = AudioBus::Ambience;
    track.volume = 0.4f;
    track.playOnStart = true;
    track.startSection = "intro";
    track.fadeIn = 2.0f;
    MixerSnapshot snapshot;
    snapshot.masterVolume = 0.8f;
    snapshot.buses[2] = {.volume = 0.3f, .lowPassCutoff = 900.0f, .highPassCutoff = 60.0f};
    snapshot.weight = 0.5f;
    snapshot.blendSeconds = 1.5f;
    f.world.create(track);
    f.world.create(snapshot);
    f.audio->update(0.0);

    assignMissingGuids(f.world);
    const SceneSaveResult saved = saveScene(f.world, {.order = SceneOrder::AsGiven});
    REQUIRE(saved.ok());
    CHECK(saved.skippedComponents == 2); // MusicPlayback, MixerSnapshotState
    World loaded;
    const SceneLoadResult result = loadScene(loaded, saved.json);
    REQUIRE(result.ok());
    REQUIRE(result.entities.size() == 2);
    const MusicTrack& music = loaded.get<MusicTrack>(result.entities[0]);
    REQUIRE(music.sections.size() == 1);
    CHECK(music.sections[0].name == "intro");
    CHECK(music.sections[0].loopStart == 0.6f);
    CHECK_FALSE(music.sections[0].loop);
    CHECK(music.bus == AudioBus::Ambience);
    CHECK(music.startSection == "intro");
    CHECK(music.fadeIn == 2.0f);
    const MixerSnapshot& mix = loaded.get<MixerSnapshot>(result.entities[1]);
    CHECK(mix.masterVolume == 0.8f);
    CHECK(mix.buses[2].lowPassCutoff == 900.0f);
    CHECK(mix.buses[2].highPassCutoff == 60.0f);
    CHECK(mix.weight == 0.5f);
    CHECK(mix.blendSeconds == 1.5f);
}
