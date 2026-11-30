// The decal.* commands (ADR 0066): listing the Decals of the edit World, placing one on a surface point with
// undo, the pool of a play session and every invalid param.

#include "EditorCoreTestSupport.hpp"

#include <illusion/render/DecalComponents.hpp>

using namespace illusion;
using namespace illusion::editor;
using namespace illusion::test;

namespace
{

// The decal material of these tests, in the project's assets.
void addMaterial(EditorContext& editor)
{
    ok(editor, "material.create", R"({"path":"assets:/decals/scorch.material"})");
}

constexpr std::string_view kScorch = "assets:/decals/scorch.material";

std::string placeParams(std::string_view extra)
{
    return R"({"material":")" + std::string(kScorch) + R"(","position":[1,0,2])" + std::string(extra) + "}";
}

} // namespace

TEST_CASE("decal.list reports the Decals of the scene with their material, box and state")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addMaterial(editor);
    const JsonDocument empty = ok(editor, "decal.list");
    CHECK(empty.root().find("world").asString() == "edit");
    CHECK(empty.root().find("decals").size() == 0);
    CHECK(empty.root().find("totalDecals").asU64() == 0u);
    CHECK(empty.root().find("pool").isNull());

    ok(editor, "entity.create",
       R"({"name":"Scorch","components":{"illusion.Transform":{},"illusion.Decal":{"material":"assets:/decals/scorch.material",)"
       R"("size":[2,3,0.5],"opacity":0.5,"sortOrder":4,"receiverLayers":6,"variant":2,"drawDistance":40}}})");
    ok(editor, "entity.create",
       R"({"name":"Off","components":{"illusion.Transform":{},"illusion.Decal":{"visible":false}}})");
    ok(editor, "entity.create", R"({"name":"Plain","components":{"illusion.Transform":{}}})");
    ok(editor, "entity.set_enabled", R"({"entity":"/Off","enabled":false})");

    const JsonDocument list = ok(editor, "decal.list");
    CHECK(list.root().find("totalDecals").asU64() == 2u);
    REQUIRE(list.root().find("decals").size() == 2);
    const JsonValue scorch = list.root().pointer("/decals/0");
    CHECK(scorch.pointer("/entity/path").asString() == "/Scorch");
    CHECK(scorch.find("material").asString() == kScorch);
    CHECK(scorch.pointer("/size/1").asF64().value_or(0.0) == doctest::Approx(3.0));
    CHECK(scorch.find("opacity").asF64().value_or(0.0) == doctest::Approx(0.5));
    CHECK(scorch.find("sortOrder").asI64() == 4);
    CHECK(scorch.find("receiverLayers").asU64() == 6u);
    CHECK(scorch.find("variant").asU64() == 2u);
    CHECK(scorch.find("drawDistance").asF64().value_or(0.0) == doctest::Approx(40.0));
    CHECK(scorch.find("visible").asBool() == true);
    CHECK(scorch.find("inactive").asBool() == false);
    const JsonValue off = list.root().pointer("/decals/1");
    CHECK(off.find("material").asString() == "");
    CHECK(off.find("visible").asBool() == false);
    CHECK(off.find("inactive").asBool() == true);
}

TEST_CASE("decal.place creates a Decal that projects onto the given surface, and undoes")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addMaterial(editor);

    const JsonDocument placed =
        ok(editor, "decal.place",
           placeParams(R"(,"normal":[0,0,1],"size":[2,1,0.25],"color":[1,0.5,0.25,1],"opacity":0.75,)"
                       R"("sortOrder":3,"receiverLayers":5,"variant":2,"name":"Hit")"));
    CHECK(placed.root().pointer("/entity/path").asString() == "/Hit");
    CHECK(placed.root().pointer("/position/0").asF64().value_or(0.0) == doctest::Approx(1.0));
    // A surface that faces +z needs no turn: the decal's local +z already is the normal.
    CHECK(placed.root().pointer("/rotation/0").asF64().value_or(1.0) == doctest::Approx(0.0).epsilon(1e-4));

    const JsonDocument transform =
        ok(editor, "component.get", R"({"entity":"/Hit","type":"illusion.Transform"})");
    CHECK(transform.root().pointer("/value/position/2").asF64().value_or(0.0) == doctest::Approx(2.0));
    const JsonDocument decal = ok(editor, "component.get", R"({"entity":"/Hit","type":"illusion.Decal"})");
    CHECK(decal.root().pointer("/value/material").asString() == kScorch);
    CHECK(decal.root().pointer("/value/size/0").asF64().value_or(0.0) == doctest::Approx(2.0));
    CHECK(decal.root().pointer("/value/opacity").asF64().value_or(0.0) == doctest::Approx(0.75));
    CHECK(decal.root().pointer("/value/sortOrder").asI64() == 3);
    CHECK(decal.root().pointer("/value/receiverLayers").asU64() == 5u);
    CHECK(decal.root().pointer("/value/variant").asU64() == 2u);
    CHECK(ok(editor, "decal.list").root().find("totalDecals").asU64() == 1u);

    ok(editor, "history.undo");
    CHECK(ok(editor, "decal.list").root().find("totalDecals").asU64() == 0u);
    ok(editor, "history.redo");
    CHECK(ok(editor, "decal.list").root().find("totalDecals").asU64() == 1u);
}

TEST_CASE("decal.place turns the box with decalRotation() and defaults to a decal on the floor")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addMaterial(editor);

    const Vec3 normal = glm::normalize(Vec3(1.0f, 2.0f, -0.5f));
    ok(editor, "decal.place", placeParams(R"(,"normal":[1,2,-0.5],"twist":0.7,"name":"Slanted")"));
    const Quat expected = decalRotation(normal, 0.7f);
    const JsonDocument slanted =
        ok(editor, "component.get", R"({"entity":"/Slanted","type":"illusion.Transform"})");
    const JsonValue rotation = slanted.root().pointer("/value/rotation");
    const Quat placed(static_cast<f32>(rotation[3].asF64().value_or(0.0)),
                      static_cast<f32>(rotation[0].asF64().value_or(0.0)),
                      static_cast<f32>(rotation[1].asF64().value_or(0.0)),
                      static_cast<f32>(rotation[2].asF64().value_or(0.0)));
    CHECK(std::abs(glm::dot(placed, expected)) == doctest::Approx(1.0).epsilon(1e-4));
    CHECK(glm::length(placed * Vec3(0.0f, 0.0f, 1.0f) - normal) < 1e-4f);

    // Without a normal the decal lies on the floor: its +z points up.
    ok(editor, "decal.place", placeParams(R"(,"name":"Floor")"));
    const JsonDocument floor =
        ok(editor, "component.get", R"({"entity":"/Floor","type":"illusion.Transform"})");
    const JsonValue up = floor.root().pointer("/value/rotation");
    const Quat flat(
        static_cast<f32>(up[3].asF64().value_or(0.0)), static_cast<f32>(up[0].asF64().value_or(0.0)),
        static_cast<f32>(up[1].asF64().value_or(0.0)), static_cast<f32>(up[2].asF64().value_or(0.0)));
    CHECK(glm::length(flat * Vec3(0.0f, 0.0f, 1.0f) - Vec3(0.0f, 1.0f, 0.0f)) < 1e-4f);

    const JsonDocument defaults =
        ok(editor, "component.get", R"({"entity":"/Floor","type":"illusion.Decal"})");
    CHECK(defaults.root().pointer("/value/size/2").asF64().value_or(0.0) == doctest::Approx(0.5));
    CHECK(defaults.root().pointer("/value/receiverLayers").asU64() == 255u);
}

TEST_CASE("decal.place dry runs, names the Entity and keeps unnamed ones apart")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addMaterial(editor);
    const JsonDocument dry =
        ok(editor, "decal.place",
           R"({"material":"assets:/decals/scorch.material","position":[0,1,0],"dryRun":true})");
    CHECK(dry.root().pointer("/entity/path").asString() == "/Decal");
    CHECK(ok(editor, "decal.list").root().find("totalDecals").asU64() == 0u);
    ok(editor, "decal.place", placeParams(""));
    ok(editor, "decal.place", placeParams(""));
    CHECK(ok(editor, "decal.list").root().find("totalDecals").asU64() == 2u);
}

TEST_CASE("decal.place rejects a bad material, position, normal, size, colour, opacity, layers and name")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addMaterial(editor);
    const auto invalid = [&](std::string_view extra, std::string_view pointer) {
        CAPTURE(extra);
        const CommandError error = fails(editor, "decal.place", placeParams(extra));
        CHECK(error.kind == ErrorKind::ValidationFailed);
        CHECK(error.errors.empty() == false);
        if (!error.errors.empty())
        {
            CHECK(error.errors.front().pointer.starts_with(pointer));
        }
    };
    invalid(R"(,"normal":[0,0,0])", "/normal");
    invalid(R"(,"normal":[0,1e9,0])", "/normal");
    invalid(R"(,"twist":1000)", "/twist");
    invalid(R"(,"size":[0,1,1])", "/size");
    invalid(R"(,"size":[1,1,5000])", "/size");
    invalid(R"(,"size":[1,-1,1])", "/size");
    invalid(R"(,"color":[-1,0,0,1])", "/color");
    invalid(R"(,"color":[1,1,1,5000])", "/color");
    invalid(R"(,"opacity":2)", "/opacity");
    invalid(R"(,"opacity":-0.1)", "/opacity");
    invalid(R"(,"receiverLayers":256)", "/receiverLayers");
    invalid(R"(,"name":"a/b")", "/name");
    CHECK(
        fails(editor, "decal.place", R"({"material":"assets:/decals/scorch.material","position":[1e9,0,0]})")
            .kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "decal.place", R"({"material":"assets:/decals/scorch.material"})").kind ==
          ErrorKind::ValidationFailed);

    const auto badMaterial = [&](std::string_view material, ErrorKind kind) {
        CAPTURE(material);
        CHECK(fails(editor, "decal.place",
                    R"({"material":")" + std::string(material) + R"(","position":[0,0,0]})")
                  .kind == kind);
    };
    badMaterial("", ErrorKind::ValidationFailed);
    badMaterial("scorch.material", ErrorKind::ValidationFailed);
    badMaterial("assets:/decals/scorch.png", ErrorKind::ValidationFailed);
    badMaterial("assets:/decals/quote\\\"d.material", ErrorKind::ValidationFailed);
    badMaterial("assets:/decals/missing.material", ErrorKind::NotFound);
    CHECK(ok(editor, "decal.list").root().find("totalDecals").asU64() == 0u);
}

TEST_CASE("decal.pool needs a play session and shows and clears the pool of the running game")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    CHECK(fails(editor, "decal.pool", "{}").kind == ErrorKind::PreconditionFailed);
    CHECK(fails(editor, "decal.pool", R"({"clear":true})").kind == ErrorKind::PreconditionFailed);

    ok(editor, "play.start");
    const JsonDocument shown = ok(editor, "decal.pool");
    CHECK(shown.root().pointer("/pool/alive").asU64() == 3u);
    CHECK(shown.root().pointer("/pool/capacity").asU64() == 16u);
    CHECK(shown.root().pointer("/pool/materialCount").asU64() == 1u);
    CHECK(shown.root().pointer("/pool/spawned").asString() == "5");
    CHECK(shown.root().pointer("/pool/evicted").asString() == "1");
    CHECK(shown.root().pointer("/pool/retired").asString() == "1");
    CHECK(shown.root().pointer("/pool/materials/0").asString() == "assets:/materials/red.material");
    CHECK(shown.root().find("cleared").asU64() == 0u);

    const JsonDocument dry = ok(editor, "decal.pool", R"({"clear":true,"dryRun":true})");
    CHECK(dry.root().find("cleared").asU64() == 3u);
    CHECK(dry.root().pointer("/pool/alive").asU64() == 3u);

    const JsonDocument cleared = ok(editor, "decal.pool", R"({"clear":true})");
    CHECK(cleared.root().find("cleared").asU64() == 3u);
    CHECK(cleared.root().pointer("/pool/alive").asU64() == 0u);
    CHECK(cleared.root().pointer("/pool/retired").asString() == "4");
    CHECK(cleared.root().pointer("/pool/materialCount").asU64() == 1u);
    CHECK(ok(editor, "decal.pool", R"({"clear":true})").root().find("cleared").asU64() == 0u);

    CHECK(fails(editor, "decal.pool", R"({"clear":"yes"})").kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "decal.pool", R"({"world":"edit"})").kind == ErrorKind::PreconditionFailed);
    ok(editor, "play.stop");
    CHECK(fails(editor, "decal.pool", "{}").kind == ErrorKind::PreconditionFailed);
}

TEST_CASE("decal.list in a play session adds the counts of the pool to the Decals of the play World")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addMaterial(editor);
    ok(editor, "decal.place", placeParams(R"(,"name":"Scorch")"));
    ok(editor, "play.start");
    const JsonDocument list = ok(editor, "decal.list");
    CHECK(list.root().find("world").asString() == "play");
    CHECK(list.root().find("totalDecals").asU64() == 1u);
    CHECK(list.root().pointer("/pool/alive").asU64() == 3u);
    CHECK(list.root().pointer("/pool/capacity").asU64() == 16u);
    const JsonDocument edit = ok(editor, "decal.list", R"({"world":"edit"})");
    CHECK(edit.root().find("world").asString() == "edit");
    CHECK(edit.root().find("pool").isNull());
}
