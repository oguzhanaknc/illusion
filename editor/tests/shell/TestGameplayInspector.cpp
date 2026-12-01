// The Inspector sections of the gameplay Components (ADR 0068): the time-of-day slider of a DayNightCycle
// runs component.set_field in one undo step, the sections of a MusicTrack and the target of a UiAnchor are
// listed, and idle frames with all of them in the Inspector do not allocate.

#include "shell/ShellTestSupport.hpp"

#include <string>

using namespace illusion;
using namespace illusion::editor;
using test::ShellFixture;

namespace
{

std::string itemId(std::string_view type, std::string_view suffix)
{
    return "inspector.card.illusion." + std::string(type) + std::string(suffix);
}

std::string labelOf(const ui::UiDriver& driver, std::string_view id)
{
    const std::optional<ui::UiItem> item = driver.find(id);
    return item ? item->label : std::string();
}

f64 timeOfDay(EditorContext& editor)
{
    const JsonDocument got =
        test::ok(editor, "component.get", R"({"entity":"/Sky","type":"illusion.SkyAtmosphere"})");
    return got.root().pointer("/value/timeOfDay").asF64().value_or(-1.0);
}

void createSky(EditorContext& editor)
{
    test::ok(
        editor, "entity.create",
        R"({"name":"Sky","components":{"illusion.Transform":{},"illusion.SkyAtmosphere":{"timeOfDay":10},)"
        R"("illusion.DayNightCycle":{}}})");
    test::ok(editor, "selection.set", R"({"entities":["/Sky"]})");
}

} // namespace

TEST_CASE("the DayNightCycle's time slider sets the sky's hour through component.set_field and one undo "
          "restores it")
{
    ShellFixture fixture;
    EditorContext& editor = *fixture.editor;
    createSky(editor);
    ui::UiDriver driver(fixture.context, [&] { fixture.frame(); });
    driver.runFrames(3);
    const std::string slider = itemId("DayNightCycle", ".gameplay.time_of_day");
    REQUIRE(driver.find(slider).has_value());
    CHECK(timeOfDay(editor) == doctest::Approx(10.0));

    REQUIRE(driver.drag(slider, Vec2(40.0f, 0.0f), 6));
    driver.runFrames(2);
    const f64 moved = timeOfDay(editor);
    CHECK(moved != doctest::Approx(10.0));
    CHECK(moved >= 0.0);
    CHECK(moved <= 24.0);
    test::ok(editor, "history.undo");
    CHECK(timeOfDay(editor) == doctest::Approx(10.0));
    test::ok(editor, "history.redo");
    CHECK(timeOfDay(editor) == doctest::Approx(moved));
}

TEST_CASE("a MusicTrack lists its sections and a UiAnchor names its target")
{
    ShellFixture fixture;
    EditorContext& editor = *fixture.editor;
    const JsonDocument player =
        test::ok(editor, "entity.create", R"({"name":"Player","components":{"illusion.Transform":{}}})");
    const std::string playerId(player.root().pointer("/entity/id").asString().value_or(""));
    test::ok(
        editor, "entity.create",
        R"({"name":"Music","components":{"illusion.Transform":{},"illusion.MusicTrack":{"sections":[)"
        R"({"name":"intro","start":0,"end":8,"loop":false},{"name":"loop","start":8,"end":0,"loop":true}]}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Marker","components":{"illusion.Transform":{},"illusion.UiAnchor":{"target":")" +
                 playerId + R"("}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Spot","components":{"illusion.Transform":{},"illusion.UiAnchor":{}}})");
    ui::UiDriver driver(fixture.context, [&] { fixture.frame(); });

    test::ok(editor, "selection.set", R"({"entities":["/Music"]})");
    driver.runFrames(3);
    CHECK(labelOf(driver, itemId("MusicTrack", ".gameplay.section.0")).starts_with("0 to 8 s"));
    CHECK(labelOf(driver, itemId("MusicTrack", ".gameplay.section.1")).starts_with("8 s to the end"));
    CHECK(driver.find(itemId("MusicTrack", ".gameplay.section.2")) == std::nullopt);

    test::ok(editor, "selection.set", R"({"entities":["/Marker"]})");
    driver.runFrames(3);
    CHECK(labelOf(driver, itemId("UiAnchor", ".gameplay.target")).starts_with("Player"));

    test::ok(editor, "selection.set", R"({"entities":["/Spot"]})");
    driver.runFrames(3);
    CHECK(labelOf(driver, itemId("UiAnchor", ".gameplay.target")).starts_with("A world point"));
}

TEST_CASE("idle shell frames with the gameplay Components in the Inspector do not allocate")
{
    ShellFixture fixture;
    EditorContext& editor = *fixture.editor;
    test::ok(
        editor, "entity.create",
        R"({"name":"Hero","components":{"illusion.Transform":{},"illusion.CharacterController":{},)"
        R"("illusion.CharacterMovement":{},"illusion.SkyAtmosphere":{},"illusion.DayNightCycle":{},)"
        R"("illusion.MusicTrack":{"sections":[{"name":"a","start":0,"end":4}]},"illusion.UiAnchor":{}}})");
    test::ok(editor, "selection.set", R"({"entities":["/Hero"]})");
    (void)editor.assets();
    fixture.settleAssetEvents();
    for (int i = 0; i < 120; ++i)
    {
        fixture.frame();
    }
    CHECK(fixture.longestIdleRun(60, 600) == 60);
}
