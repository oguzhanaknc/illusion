// The game.* commands (ADR 0068) on a real Play mode session: the game clock, a scene change with its loading
// and the runtime settings of the game.

#include "core/EditorCoreTestSupport.hpp"

#include <illusion/audio/AudioComponents.hpp>
#include <illusion/core/JobSystem.hpp>
#include <illusion/editor/play/PlaySession.hpp>
#include <illusion/physics/PhysicsComponents.hpp>
#include <illusion/runtime/GameSession.hpp>
#include <illusion/runtime/UserSettingsService.hpp>

using namespace illusion;
using namespace illusion::editor;
using namespace illusion::test;

namespace
{

constexpr f64 kFrame = 1.0 / 60.0;

struct GameFixture
{
    GameFixture()
    {
        reflectPhysicsComponents();
        reflectAudioComponents();
        play = std::make_unique<PlaySession>(
            *base.editor, PlaySessionDesc{.jobs = &jobs, .audioOutput = AudioOutput::Offline});
        ok(editor(), "entity.create", R"({"name":"Hero","components":{"illusion.Transform":{}}})");
        ok(editor(), "project.file_write",
           R"({"path":"assets:/scenes/level2.scene","text":"{\"format\":\"illusion.scene\",\"version\":2,)"
           R"(\"entities\":[{\"id\":\"00000000000000b1\",\"components\":{\"illusion.Name\":{\"value\":\"Level Two\"},)"
           R"(\"illusion.Transform\":{}}}]}"})");
    }

    EditorContext& editor() { return *base.editor; }

    // Runs an async command, advancing the game between its updates as the editor's frames do.
    Expected<std::string, CommandError> run(std::string_view name, std::string_view params)
    {
        const JsonDocument doc = parseJson(params);
        Expected<std::unique_ptr<RunningCommand>, CommandError> started =
            editor().startJson(name, doc.root());
        if (!started)
        {
            return unexpected(std::move(started).error());
        }
        for (u32 frame = 0; frame < 60; ++frame)
        {
            Expected<std::optional<std::string>, CommandError> updated = started.value()->update();
            if (!updated)
            {
                return unexpected(std::move(updated).error());
            }
            if (updated->has_value())
            {
                return std::move(**updated);
            }
            play->update(kFrame);
        }
        return unexpected(CommandError::make(ErrorKind::Timeout, "not finished after 60 updates"));
    }

    // Whether the play World has an Entity named @p name.
    bool playWorldHas(std::string_view name)
    {
        const JsonDocument found = ok(editor(), "scene.query", R"({"name":")" + std::string(name) + R"("})");
        return found.root().find("total").asU64() > 0u;
    }

    EditorFixture base;
    JobSystem jobs{JobSystemDesc{2, 1024}};
    std::unique_ptr<PlaySession> play;
};

} // namespace

TEST_CASE("game.clock needs a running game in mode play")
{
    GameFixture f;
    CHECK(fails(f.editor(), "game.clock", "{}").kind == ErrorKind::WrongMode);
    ok(f.editor(), "play.start", R"({"mode":"simulate"})");
    CHECK(fails(f.editor(), "game.clock", "{}").kind == ErrorKind::PreconditionFailed);
    ok(f.editor(), "play.stop");
    CHECK(fails(f.editor(), "game.settings", "{}").kind == ErrorKind::WrongMode);
    CHECK(fails(f.editor(), "game.load_scene", R"({"scene":"assets:/scenes/level2.scene"})").kind ==
          ErrorKind::WrongMode);
    ok(f.editor(), "play.start", R"({"mode":"simulate"})");
    CHECK(fails(f.editor(), "game.settings", "{}").kind == ErrorKind::PreconditionFailed);
    CHECK(fails(f.editor(), "game.load_scene", R"({"scene":"assets:/scenes/level2.scene"})").kind ==
          ErrorKind::PreconditionFailed);
}

TEST_CASE("game.clock pauses and slows the game's clock apart from play.pause")
{
    GameFixture f;
    ok(f.editor(), "play.start", R"({"fixedStep":true})");
    f.play->update(kFrame);

    const JsonDocument shown = ok(f.editor(), "game.clock");
    CHECK(shown.root().find("paused").asBool() == false);
    CHECK(shown.root().find("timeScale").asF64().value_or(0.0) == doctest::Approx(1.0));

    const JsonDocument dry = ok(f.editor(), "game.clock", R"({"paused":true,"timeScale":0.5,"dryRun":true})");
    CHECK(dry.root().find("paused").asBool() == false);
    CHECK_FALSE(f.play->game()->isPaused());

    const JsonDocument set = ok(f.editor(), "game.clock", R"({"paused":true,"timeScale":0.5})");
    CHECK(set.root().find("paused").asBool() == true);
    CHECK(set.root().find("timeScale").asF64().value_or(0.0) == doctest::Approx(0.5));
    CHECK(f.play->game()->isPaused());
    CHECK(f.play->game()->timeScale() == doctest::Approx(0.5f));
    CHECK(ok(f.editor(), "play.status").root().find("state").asString() == "playing");

    f.play->update(kFrame);
    CHECK(ok(f.editor(), "game.clock", R"({"paused":false})").root().find("paused").asBool() == false);
    CHECK(f.play->game()->timeScale() == doctest::Approx(0.5f));
    CHECK(ok(f.editor(), "game.clock").root().find("realSeconds").asF64().value_or(0.0) > 0.0);
}

TEST_CASE("game.clock refuses a time scale outside 0 to 4")
{
    GameFixture f;
    ok(f.editor(), "play.start");
    for (const char* params : {R"({"timeScale":4.5})", R"({"timeScale":-1})"})
    {
        const CommandError error = fails(f.editor(), "game.clock", params);
        CHECK(error.kind == ErrorKind::ValidationFailed);
        REQUIRE_FALSE(error.errors.empty());
        CHECK(error.errors.front().pointer == "/timeScale");
    }
    CHECK(f.play->game()->timeScale() == doctest::Approx(1.0f));
}

TEST_CASE("game.load_scene swaps the running scene and answers when it is ready")
{
    GameFixture f;
    ok(f.editor(), "play.start", R"({"fixedStep":true})");
    f.play->update(kFrame);
    REQUIRE(f.playWorldHas("Hero"));

    const Expected<std::string, CommandError> loaded =
        f.run("game.load_scene", R"({"scene":"assets:/scenes/level2.scene"})");
    REQUIRE_MESSAGE(loaded.hasValue(), (loaded ? "" : loaded.error().message));
    CHECK(parseJson(*loaded).root().find("scene").asString() == "assets:/scenes/level2.scene");
    CHECK(f.play->scene().current == "assets:/scenes/level2.scene");
    CHECK(f.play->scene().ready);
    CHECK_FALSE(f.playWorldHas("Hero"));
    CHECK(f.playWorldHas("Level Two"));
}

TEST_CASE("game.load_scene refuses a path that is not a scene or does not exist")
{
    GameFixture f;
    ok(f.editor(), "play.start", R"({"fixedStep":true})");
    for (const char* params : {R"({"scene":"level2"})", R"({"scene":"assets:/scenes/level2.prefab"})",
                               R"({"scene":":/x.scene"})", R"({"scene":"assets:/a\"b.scene"})"})
    {
        const CommandError error = fails(f.editor(), "game.load_scene", params);
        CHECK(error.kind == ErrorKind::ValidationFailed);
        REQUIRE_FALSE(error.errors.empty());
        CHECK(error.errors.front().pointer == "/scene");
    }
    CHECK(fails(f.editor(), "game.load_scene", R"({"scene":"assets:/scenes/nothing.scene"})").kind ==
          ErrorKind::NotFound);
}

TEST_CASE("game.load_scene fails with the reason when the file is not a scene")
{
    GameFixture f;
    ok(f.editor(), "project.file_write", R"({"path":"assets:/scenes/broken.scene","text":"not json"})");
    ok(f.editor(), "play.start", R"({"fixedStep":true})");
    f.play->update(kFrame);
    const Expected<std::string, CommandError> loaded =
        f.run("game.load_scene", R"({"scene":"assets:/scenes/broken.scene"})");
    REQUIRE_FALSE(loaded.hasValue());
    CHECK(loaded.error().kind == ErrorKind::ValidationFailed);
    CHECK(f.playWorldHas("Hero"));
}

TEST_CASE("game.settings changes the game's runtime settings and reports them")
{
    GameFixture f;
    ok(f.editor(), "play.start", R"({"fixedStep":true})");
    f.play->update(kFrame);
    UserSettingsService& service = f.play->game()->userSettings();

    const JsonDocument shown = ok(f.editor(), "game.settings");
    CHECK(shown.root().find("changed").asBool() == false);
    CHECK(shown.root().find("quality").asString() == "High");

    const JsonDocument dry = ok(f.editor(), "game.settings", R"({"quality":"Low","dryRun":true})");
    CHECK(dry.root().find("quality").asString() == "Low");
    CHECK(service.quality() == RenderQuality::High);

    const JsonDocument changed = ok(
        f.editor(), "game.settings",
        R"({"quality":"Low","musicVolume":0.5,"renderScale":0.75,"frameLimit":60,"vsync":false,"width":1600})");
    CHECK(changed.root().find("changed").asBool() == true);
    CHECK(changed.root().find("width").asU64() == 1600u);
    CHECK(changed.root().find("height").asU64() == service.resolution().height);
    CHECK(service.quality() == RenderQuality::Low);
    CHECK(service.busVolume(AudioBus::Music) == doctest::Approx(0.5f));
    CHECK(service.renderScale() == doctest::Approx(0.75f));
    CHECK(service.frameLimit() == 60u);
    CHECK_FALSE(service.vsync());
    CHECK(service.resolution().width == 1600u);

    CHECK(ok(f.editor(), "game.settings", R"({"quality":"Low"})").root().find("changed").asBool() == false);

    const JsonDocument restored = ok(f.editor(), "game.settings", R"({"restoreDefaults":true})");
    CHECK(restored.root().find("changed").asBool() == true);
    CHECK(restored.root().find("quality").asString() == "High");
    CHECK(service.busVolume(AudioBus::Music) == doctest::Approx(1.0f));
    CHECK(service.resolution().width != 1600u);
}

TEST_CASE("game.settings names the setting that is out of range and changes nothing")
{
    GameFixture f;
    ok(f.editor(), "play.start", R"({"fixedStep":true})");
    f.play->update(kFrame);
    const u64 version = f.play->game()->userSettings().version();
    for (const auto& [params, pointer] :
         {std::pair{R"({"renderScale":5})", "/renderScale"}, std::pair{R"({"frameLimit":5})", "/frameLimit"},
          std::pair{R"({"musicVolume":3})", "/musicVolume"}, std::pair{R"({"width":0})", "/width"},
          std::pair{R"({"quality":"Max"})", "/quality"}})
    {
        const CommandError error = fails(f.editor(), "game.settings", params);
        CHECK(error.kind == ErrorKind::ValidationFailed);
        REQUIRE_FALSE(error.errors.empty());
        CHECK(error.errors.front().pointer == pointer);
    }
    CHECK(f.play->game()->userSettings().version() == version);
}
