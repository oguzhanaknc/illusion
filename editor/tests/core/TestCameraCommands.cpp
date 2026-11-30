// The camera.* commands (ADR 0064) on the edit World: listing virtual cameras and brains, raising a camera
// above the others with undo, the Game view preview state and every invalid param.

#include "EditorCoreTestSupport.hpp"

using namespace illusion;
using namespace illusion::editor;
using namespace illusion::test;

namespace
{

// A brain, two virtual cameras (a follow camera that looks at the Hero, a disabled one) and a hero.
void addRig(EditorContext& editor)
{
    const JsonDocument hero =
        ok(editor, "entity.create",
           R"({"name":"Hero","components":{"illusion.Transform":{"position":[0,0,0]}}})");
    const std::string heroId(hero.root().pointer("/entity/id").asString().value_or(""));
    ok(editor, "entity.create",
       R"({"name":"Brain","components":{"illusion.Transform":{},"illusion.CameraBrain":{}}})");
    ok(editor, "entity.create",
       R"({"name":"Chase","components":{"illusion.Transform":{"position":[0,2,6]},)"
       R"("illusion.VirtualCamera":{"priority":5,"follow":")" +
           heroId + R"(","lookAt":")" + heroId + R"(","fovY":1.0471976},)" +
           R"("illusion.CameraFollow":{},"illusion.CameraLookAt":{},"illusion.CameraNoise":{}}})");
    ok(editor, "entity.create",
       R"({"name":"Wide","components":{"illusion.Transform":{"position":[0,8,12]},)"
       R"("illusion.VirtualCamera":{"priority":9},"illusion.CameraOrbit":{}}})");
    ok(editor, "entity.create",
       R"({"name":"Off","components":{"illusion.Transform":{},"illusion.VirtualCamera":{"priority":50,"enabled":false}}})");
}

i64 priorityOf(EditorContext& editor, std::string_view entity)
{
    return ok(editor, "component.get",
              R"({"entity":")" + std::string(entity) + R"(","type":"illusion.VirtualCamera"})")
        .root()
        .pointer("/value/priority")
        .asI64()
        .value_or(-1);
}

} // namespace

TEST_CASE("camera.list reports the virtual cameras with their stages and the brains with their blends")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    const JsonDocument empty = ok(editor, "camera.list");
    CHECK(empty.root().find("world").asString() == "edit");
    CHECK(empty.root().find("cameras").size() == 0);
    CHECK(empty.root().find("brains").size() == 0);

    addRig(editor);
    const JsonDocument list = ok(editor, "camera.list");
    CHECK(list.root().find("totalCameras").asU64() == 3u);
    CHECK(list.root().find("totalBrains").asU64() == 1u);
    CHECK(list.root().find("impulses").asU64() == 0u);
    REQUIRE(list.root().find("cameras").size() == 3);
    const JsonValue chase = list.root().pointer("/cameras/0");
    CHECK(chase.pointer("/entity/path").asString() == "/Chase");
    CHECK(chase.find("priority").asI64() == 5);
    CHECK(chase.find("body").asString() == "Follow");
    CHECK(chase.find("aim").asString() == "LookAt");
    CHECK(chase.find("noise").asBool() == true);
    CHECK(chase.find("follow").asString() == "/Hero");
    CHECK(chase.find("lookAt").asString() == "/Hero");
    CHECK(chase.find("fieldOfView").asF64().value_or(0.0) == doctest::Approx(60.0));
    CHECK(chase.find("live").asBool() == false);
    const JsonValue wide = list.root().pointer("/cameras/1");
    CHECK(wide.find("body").asString() == "Orbit");
    CHECK(wide.find("aim").asString() == "None");
    CHECK(wide.find("follow").asString() == "");
    const JsonValue off = list.root().pointer("/cameras/2");
    CHECK(off.find("enabled").asBool() == false);
    CHECK(off.find("body").asString() == "None");
    REQUIRE(list.root().find("brains").size() == 1);
    CHECK(list.root().pointer("/brains/0/entity/path").asString() == "/Brain");
    CHECK(list.root().pointer("/brains/0/defaultBlend").asString() == "EaseInOut");
    CHECK(list.root().pointer("/brains/0/defaultDuration").asF64().value_or(0.0) == doctest::Approx(1.0));
    CHECK(list.root().pointer("/brains/0/overrides").asU64() == 0u);

    ok(editor, "entity.create",
       R"({"name":"Hit","components":{"illusion.Transform":{},"illusion.CameraImpulse":{}}})");
    CHECK(ok(editor, "camera.list").root().find("impulses").asU64() == 1u);
}

TEST_CASE("camera.status says that the edit World does not run its cameras")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addRig(editor);
    const JsonDocument status = ok(editor, "camera.status");
    CHECK(status.root().find("world").asString() == "edit");
    CHECK(status.root().find("live").asBool() == false);
    CHECK(status.root().find("brains").size() == 0);
    CHECK(status.root().find("cameras").asU64() == 3u);
    CHECK(status.root().find("evaluated").asU64() == 0u);
    CHECK_FALSE(status.root().find("note").asString().value_or("").empty());
}

TEST_CASE("camera.activate puts a camera one above the others, undoes, and leaves a leading camera alone")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addRig(editor);

    const JsonDocument raised = ok(editor, "camera.activate", R"({"entity":"/Chase"})");
    CHECK(raised.root().find("previous").asI64() == 5);
    CHECK(raised.root().find("priority").asI64() == 10); // /Wide has 9; the disabled /Off does not count
    CHECK(raised.root().find("changed").asBool() == true);
    CHECK(priorityOf(editor, "/Chase") == 10);

    const JsonDocument again = ok(editor, "camera.activate", R"({"entity":"/Chase"})");
    CHECK(again.root().find("changed").asBool() == false);
    CHECK(again.root().find("priority").asI64() == 10);

    ok(editor, "history.undo");
    CHECK(priorityOf(editor, "/Chase") == 5);
    ok(editor, "history.redo");
    CHECK(priorityOf(editor, "/Chase") == 10);

    ok(editor, "camera.activate", R"({"entity":"/Wide"})");
    CHECK(priorityOf(editor, "/Wide") == 11);

    const JsonDocument dry = ok(editor, "camera.activate", R"({"entity":"/Chase","dryRun":true})");
    CHECK(dry.root().find("priority").asI64() == 12);
    CHECK(priorityOf(editor, "/Chase") == 10);
}

TEST_CASE("camera.activate refuses cameras that cannot be shown and a priority that cannot grow")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addRig(editor);
    CHECK(fails(editor, "camera.activate", R"({"entity":"/Off"})").kind == ErrorKind::PreconditionFailed);
    CHECK(fails(editor, "camera.activate", R"({"entity":"/Hero"})").kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "camera.activate", R"({"entity":"/Nobody"})").kind == ErrorKind::NotFound);
    CHECK(fails(editor, "camera.activate", "{}").kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "camera.activate", R"({"entity":5})").kind == ErrorKind::ValidationFailed);

    ok(editor, "component.set_field",
       R"({"entity":"/Wide","type":"illusion.VirtualCamera","path":"priority","value":2147483647})");
    CHECK(fails(editor, "camera.activate", R"({"entity":"/Chase"})").kind == ErrorKind::PreconditionFailed);
    CHECK(priorityOf(editor, "/Chase") == 5);
}

TEST_CASE(
    "camera.preview chooses the virtual camera of the Game views, reports it and keeps it out of dry runs")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addRig(editor);
    CHECK(editor.view().previewCamera().isNull());

    const JsonDocument none = ok(editor, "camera.preview");
    CHECK(none.root().find("entity").isNull());

    const JsonDocument dry = ok(editor, "camera.preview", R"({"entity":"/Chase","dryRun":true})");
    CHECK(dry.root().pointer("/entity/path").asString() == "/Chase");
    CHECK(editor.view().previewCamera().isNull());

    const JsonDocument shown = ok(editor, "camera.preview", R"({"entity":"/Chase"})");
    CHECK(shown.root().pointer("/entity/path").asString() == "/Chase");
    CHECK_FALSE(editor.view().previewCamera().isNull());
    CHECK(ok(editor, "camera.preview").root().pointer("/entity/path").asString() == "/Chase");

    // The preview is editor state, not scene content: it is not in the history and survives a rename.
    ok(editor, "entity.rename", R"({"entity":"/Chase","name":"Follow"})");
    CHECK(ok(editor, "camera.preview").root().pointer("/entity/path").asString() == "/Follow");

    ok(editor, "camera.preview", R"({"clear":true})");
    CHECK(editor.view().previewCamera().isNull());
    CHECK(ok(editor, "camera.preview").root().find("entity").isNull());

    ok(editor, "camera.preview", R"({"entity":"/Wide"})");
    ok(editor, "entity.destroy", R"({"entities":["/Wide"]})");
    CHECK(ok(editor, "camera.preview").root().find("entity").isNull());
    ok(editor, "history.undo");
    CHECK(ok(editor, "camera.preview").root().pointer("/entity/path").asString() == "/Wide");
}

TEST_CASE("camera.preview rejects a missing or wrong entity and both params together")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addRig(editor);
    CHECK(fails(editor, "camera.preview", R"({"entity":"/Hero"})").kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "camera.preview", R"({"entity":"/Nobody"})").kind == ErrorKind::NotFound);
    CHECK(fails(editor, "camera.preview", R"({"entity":"/Chase","clear":true})").kind ==
          ErrorKind::ValidationFailed);
    CHECK(fails(editor, "camera.preview", R"({"clear":"yes"})").kind == ErrorKind::ValidationFailed);
    CHECK(editor.view().previewCamera().isNull());
}

namespace
{

f64 focusDistanceOf(EditorContext& editor, std::string_view entity, std::string_view type)
{
    return ok(editor, "component.get",
              R"({"entity":")" + std::string(entity) + R"(","type":")" + std::string(type) + R"("})")
        .root()
        .pointer("/value/focusDistance")
        .asF64()
        .value_or(-1.0);
}

} // namespace

TEST_CASE("camera.focus sets the focus distance from a distance, a point or an entity and undoes")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addRig(editor);
    ok(editor, "entity.create",
       R"({"name":"Eye","components":{"illusion.Transform":{"position":[0,0,5]},"illusion.Camera":{}}})");

    // The Hero stands at the origin, 6 m in front of /Chase along its view axis.
    const JsonDocument target = ok(editor, "camera.focus", R"({"entity":"/Chase","target":"/Hero"})");
    CHECK(target.root().find("component").asString() == "illusion.VirtualCamera");
    CHECK(target.root().find("previous").asF64().value_or(0.0) == doctest::Approx(10.0));
    CHECK(target.root().find("distance").asF64().value_or(0.0) == doctest::Approx(6.0));
    CHECK(target.root().find("changed").asBool() == true);
    CHECK(focusDistanceOf(editor, "/Chase", "illusion.VirtualCamera") == doctest::Approx(6.0));
    ok(editor, "history.undo");
    CHECK(focusDistanceOf(editor, "/Chase", "illusion.VirtualCamera") == doctest::Approx(10.0));
    ok(editor, "history.redo");
    CHECK(focusDistanceOf(editor, "/Chase", "illusion.VirtualCamera") == doctest::Approx(6.0));

    // Only the depth along the view axis counts: a point 2 m to the side and 9 m ahead is at 9.
    const JsonDocument point = ok(editor, "camera.focus", R"({"entity":"/Chase","point":[2,5,-3]})");
    CHECK(point.root().find("distance").asF64().value_or(0.0) == doctest::Approx(9.0));

    const JsonDocument distance = ok(editor, "camera.focus", R"({"entity":"/Eye","distance":2.5})");
    CHECK(distance.root().find("component").asString() == "illusion.Camera");
    CHECK(distance.root().find("changed").asBool() == true);
    CHECK(focusDistanceOf(editor, "/Eye", "illusion.Camera") == doctest::Approx(2.5));
    CHECK(ok(editor, "camera.focus", R"({"entity":"/Eye","distance":2.5})").root().find("changed").asBool() ==
          false);

    const JsonDocument dry = ok(editor, "camera.focus", R"({"entity":"/Eye","distance":7,"dryRun":true})");
    CHECK(dry.root().find("distance").asF64().value_or(0.0) == doctest::Approx(7.0));
    CHECK(focusDistanceOf(editor, "/Eye", "illusion.Camera") == doctest::Approx(2.5));
}

TEST_CASE("camera.focus refuses wrong entities, several or no focus sources, and values it cannot use")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addRig(editor);
    CHECK(fails(editor, "camera.focus", R"({"entity":"/Chase"})").kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "camera.focus", R"({"entity":"/Chase","distance":3,"target":"/Hero"})").kind ==
          ErrorKind::ValidationFailed);
    CHECK(fails(editor, "camera.focus", R"({"entity":"/Chase","distance":3,"point":[0,0,0]})").kind ==
          ErrorKind::ValidationFailed);
    CHECK(fails(editor, "camera.focus", R"({"entity":"/Hero","distance":3})").kind ==
          ErrorKind::ValidationFailed);
    CHECK(fails(editor, "camera.focus", R"({"entity":"/Nobody","distance":3})").kind == ErrorKind::NotFound);
    CHECK(fails(editor, "camera.focus", R"({"entity":"/Chase","target":"/Nobody"})").kind ==
          ErrorKind::NotFound);
    CHECK(fails(editor, "camera.focus", R"({"distance":3})").kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "camera.focus", R"({"entity":"/Chase","distance":"far"})").kind ==
          ErrorKind::ValidationFailed);
    for (const char* bad : {"0", "0.001", "-4", "1e7"})
    {
        CHECK(fails(editor, "camera.focus", std::string(R"({"entity":"/Chase","distance":)") + bad + "}")
                  .kind == ErrorKind::ValidationFailed);
    }
    CHECK(fails(editor, "camera.focus", R"({"entity":"/Chase","point":[1e9,0,0]})").kind ==
          ErrorKind::ValidationFailed);
    CHECK(fails(editor, "camera.focus", R"({"entity":"/Chase","point":[0,0]})").kind ==
          ErrorKind::ValidationFailed);

    // Behind the camera, or on its own position, there is nothing to focus on.
    CHECK(fails(editor, "camera.focus", R"({"entity":"/Chase","point":[0,2,50]})").kind ==
          ErrorKind::PreconditionFailed);
    CHECK(fails(editor, "camera.focus", R"({"entity":"/Off","target":"/Hero"})").kind ==
          ErrorKind::PreconditionFailed);
    CHECK(focusDistanceOf(editor, "/Chase", "illusion.VirtualCamera") == doctest::Approx(10.0));
}
