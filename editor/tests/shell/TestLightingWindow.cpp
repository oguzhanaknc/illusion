// The Lighting window (ADR 0073): the list of probes and volumes, their states, and the buttons that run
// probe.bake, probe.refresh and probe.clear, on a fake probe renderer.

#include "shell/ShellTestSupport.hpp"

#include <string>

using namespace illusion;
using namespace illusion::editor;
using test::ShellFixture;

namespace
{

void addProbes(EditorContext& editor)
{
    test::ok(editor, "entity.create",
             R"({"name":"Hall","components":{"illusion.Transform":{"position":[1,2,3]},)"
             R"("illusion.ReflectionProbe":{"size":[8,4,6]}}})");
    test::ok(editor, "entity.create",
             R"({"name":"Hall Light","components":{"illusion.Transform":{"position":[0,2,0]},)"
             R"("illusion.IrradianceVolume":{"size":[8,4,6],"probeCounts":[2,2,2]}}})");
}

std::string rowId(EditorContext& editor, std::string_view index)
{
    const JsonDocument listed = test::ok(editor, "probe.list");
    return std::string(listed.root()
                           .pointer(std::string("/probes/") + std::string(index) + "/entity/id")
                           .asString()
                           .value_or(""));
}

} // namespace

TEST_CASE("the Lighting window lists the probes with their state and selects one on a click")
{
    ShellFixture fixture;
    ui::UiDriver driver(fixture.context, [&] { fixture.frame(); });
    EditorContext& editor = *fixture.editor;
    test::ok(editor, "ui.show_panel", R"({"panel":"window.lighting"})");
    driver.runFrames(3);
    CHECK_FALSE(driver.find("lighting.bake_all").has_value());

    addProbes(editor);
    driver.runFrames(3);
    REQUIRE(driver.find("lighting.bake_all").has_value());
    const std::string hall = rowId(editor, "0");
    REQUIRE_FALSE(hall.empty());
    CHECK(driver.find("lighting.row." + hall).has_value());

    REQUIRE(driver.click("lighting.row." + hall));
    driver.runFrames(2);
    const JsonDocument selection = test::ok(editor, "selection.get");
    CHECK(selection.root().find("entities").size() == 1);
}

TEST_CASE("the Lighting window bakes, refreshes and clears through the probe commands")
{
    ShellFixture fixture;
    ui::UiDriver driver(fixture.context, [&] { fixture.frame(); });
    EditorContext& editor = *fixture.editor;
    EditorContext* raw = &editor;
    test::FakeProbes probes{raw};
    editor.setProbeHost(&probes);
    addProbes(editor);
    test::ok(editor, "ui.show_panel", R"({"panel":"window.lighting"})");
    driver.runFrames(3);

    REQUIRE(driver.click("lighting.bake_all"));
    driver.runFrames(4);
    REQUIRE(probes.requests.size() == 1);
    CHECK(test::ok(editor, "probe.list").root().find("needBake").asU64() == 0u);

    REQUIRE(driver.click("lighting.refresh"));
    driver.runFrames(2);
    CHECK(probes.refreshCalls == 1);

    REQUIRE(driver.click("lighting.clear"));
    driver.runFrames(2);
    CHECK(test::ok(editor, "probe.list").root().find("needBake").asU64() == 2u);
    editor.setProbeHost(nullptr);
}
