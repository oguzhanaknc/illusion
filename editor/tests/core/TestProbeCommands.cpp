// The probe.* commands (ADR 0073): listing the probes of the edit World with the state of their data, baking
// them through the probe host into `.probes` files with the Components' data set, clearing, refreshing and
// every invalid param.

#include "EditorCoreTestSupport.hpp"

#include <illusion/assets/ProbeData.hpp>

#include <fstream>
#include <iterator>

using namespace illusion;
using namespace illusion::editor;
using namespace illusion::test;

namespace
{

void addProbes(EditorContext& editor)
{
    ok(editor, "entity.create",
       R"({"name":"Hall","components":{"illusion.Transform":{"position":[1,2,3]},)"
       R"("illusion.ReflectionProbe":{"size":[8,4,6]}}})");
    ok(editor, "entity.create",
       R"({"name":"Hall Light","components":{"illusion.Transform":{"position":[0,2,0]},)"
       R"("illusion.IrradianceVolume":{"size":[8,4,6],"probeCounts":[2,2,2]}}})");
    ok(editor, "entity.create", R"({"name":"Light","components":{"illusion.Transform":{}}})");
}

std::vector<std::byte> readBytes(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << file.rdbuf();
    const std::string text = buffer.str();
    const auto* begin = reinterpret_cast<const std::byte*>(text.data());
    return {begin, begin + text.size()};
}

std::string dataOf(EditorContext& editor, std::string_view entity, std::string_view type)
{
    return std::string(
        ok(editor, "component.get",
           "{\"entity\":\"" + std::string(entity) + "\",\"type\":\"" + std::string(type) + "\"}")
            .root()
            .pointer("/value/data")
            .asString()
            .value_or("?"));
}

std::string stateOf(EditorContext& editor, std::string_view path)
{
    const JsonDocument list = ok(editor, "probe.list", "{}");
    for (const JsonValue probe : list.root().find("probes").elements())
    {
        if (probe.pointer("/entity/path").asString().value_or("") == path)
        {
            return std::string(probe.find("state").asString().value_or(""));
        }
    }
    return "?";
}

u64 count(const JsonDocument& result, std::string_view pointer)
{
    return result.root().pointer(pointer).asU64().value_or(~u64{0});
}

} // namespace

TEST_CASE("probe.list reports probes and volumes with the state of their data")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    CHECK(count(ok(editor, "probe.list"), "/total") == 0);
    addProbes(editor);

    const JsonDocument list = ok(editor, "probe.list");
    CHECK(count(list, "/total") == 2);
    CHECK(count(list, "/reflectionProbes") == 1);
    CHECK(count(list, "/irradianceVolumes") == 1);
    CHECK(count(list, "/needBake") == 2);
    CHECK(list.root().pointer("/probes/0/kind").asString() == "Reflection");
    CHECK(list.root().pointer("/probes/0/state").asString() == "Unbaked");
    CHECK(list.root().pointer("/probes/0/mode").asString() == "Baked");
    CHECK(list.root().pointer("/probes/1/kind").asString() == "Irradiance");
    CHECK(count(list, "/probes/1/probes") == 8);

    CHECK(count(ok(editor, "probe.list", R"({"kind":"Irradiance"})"), "/total") == 1);
    CHECK(fails(editor, "probe.list", R"({"kind":"Light"})").kind == ErrorKind::ValidationFailed);

    // A path that is not a file reads as missing, one that is not probe data as invalid.
    ok(editor, "component.set_field",
       R"({"entity":"/Hall","type":"illusion.ReflectionProbe","path":"data","value":"assets:/probes/none.probes"})");
    CHECK(stateOf(editor, "/Hall") == "Missing");
    ok(editor, "project.file_write", R"({"path":"assets:/probes/junk.probes","text":"junk"})");
    ok(editor, "component.set_field",
       R"({"entity":"/Hall","type":"illusion.ReflectionProbe","path":"data","value":"assets:/probes/junk.probes"})");
    CHECK(stateOf(editor, "/Hall") == "Invalid");
}

TEST_CASE("probe.bake writes the files, sets the data and marks the probes baked until they move")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addProbes(editor);

    const JsonDocument baked = ok(editor, "probe.bake", "{}");
    CHECK(count(baked, "/reflectionProbes") == 1);
    CHECK(count(baked, "/irradianceVolumes") == 1);
    CHECK(count(baked, "/written") == 2);
    CHECK(count(baked, "/skipped") == 0);
    REQUIRE(f.probes.requests.size() == 1);
    CHECK(f.probes.requests[0].bounces == 2);
    CHECK(f.probes.requests[0].entities.size() == 2);

    const std::string reflection = dataOf(editor, "/Hall", "illusion.ReflectionProbe");
    const std::string volume = dataOf(editor, "/Hall Light", "illusion.IrradianceVolume");
    CHECK(reflection.starts_with("assets:/probes/"));
    CHECK(reflection.ends_with(".probes"));
    CHECK(volume != reflection);
    const std::filesystem::path root = f.directory.path / "project";
    const std::vector<std::byte> bytes = readBytes(root / "assets" / reflection.substr(8));
    REQUIRE_FALSE(bytes.empty());
    const Expected<ProbeData, ProbeDataError> decoded = decodeProbeData(bytes);
    REQUIRE(decoded.hasValue());
    CHECK(decoded->kind == ProbeKind::Reflection);
    CHECK(decoded->position == Vec3(1.0f, 2.0f, 3.0f));
    CHECK(decoded->size == Vec3(8.0f, 4.0f, 6.0f));
    CHECK(stateOf(editor, "/Hall") == "Baked");
    CHECK(stateOf(editor, "/Hall Light") == "Baked");
    CHECK(count(ok(editor, "probe.list"), "/needBake") == 0);

    // A moved probe is stale; baking it again writes the new capture to the same file.
    ok(editor, "transform.set", R"({"entities":["/Hall"],"position":[4,2,3]})");
    CHECK(stateOf(editor, "/Hall") == "Stale");
    CHECK(count(ok(editor, "probe.list"), "/needBake") == 1);
    const JsonDocument again = ok(editor, "probe.bake", R"({"entity":"/Hall","bounces":1})");
    CHECK(count(again, "/written") == 1);
    CHECK(again.root().pointer("/probes/0/dataChanged").asBool() == false);
    CHECK(again.root().pointer("/probes/0/path").asString() == reflection);
    CHECK(f.probes.requests[1].bounces == 1);
    CHECK(f.probes.requests[1].irradiance == false);
    CHECK(stateOf(editor, "/Hall") == "Baked");

    // Baking is not undoable: undo reverts the move and the files and the data stay.
    ok(editor, "history.undo");
    CHECK(dataOf(editor, "/Hall", "illusion.ReflectionProbe") == reflection);
    CHECK(std::filesystem::exists(root / "assets" / reflection.substr(8)));
}

TEST_CASE("probe.bake takes a path and a kind, waits for the host, and reports its failures")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addProbes(editor);

    const JsonDocument one =
        ok(editor, "probe.bake", R"({"entity":"/Hall","path":"assets:/probes/hall/room.probes"})");
    CHECK(one.root().pointer("/probes/0/path").asString() == "assets:/probes/hall/room.probes");
    CHECK(dataOf(editor, "/Hall", "illusion.ReflectionProbe") == "assets:/probes/hall/room.probes");
    CHECK(f.probes.requests[0].irradiance == false);

    f.probes.delay = 3;
    const JsonDocument volumes = ok(editor, "probe.bake", R"({"kind":"Irradiance"})");
    CHECK(count(volumes, "/irradianceVolumes") == 1);
    CHECK(count(volumes, "/reflectionProbes") == 0);
    CHECK(f.probes.requests[1].reflection == false);

    f.probes.failure = CommandError::make(ErrorKind::Internal, "cannot bake reflection probes: Readback");
    CHECK(fails(editor, "probe.bake", "{}").kind == ErrorKind::Internal);
    f.probes.failure.reset();

    // A cancelled bake is forgotten by the host.
    const JsonDocument params = parseJson("{}");
    Expected<std::unique_ptr<RunningCommand>, CommandError> started =
        editor.startJson("probe.bake", params.root());
    REQUIRE(started.hasValue());
    REQUIRE(started.value()->update().hasValue());
    started.value().reset();
    CHECK(f.probes.cancelled == 1);

    editor.setProbeHost(nullptr);
    CHECK(fails(editor, "probe.bake", "{}").kind == ErrorKind::Unsupported);
    CHECK(fails(editor, "probe.refresh", "{}").kind == ErrorKind::Unsupported);
}

TEST_CASE("probe.bake refuses invalid params, shared files, inactive probes and play sessions")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addProbes(editor);
    CHECK(fails(editor, "probe.bake", R"({"kind":"Light"})").kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "probe.bake", R"({"bounces":0})").kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "probe.bake", R"({"bounces":5})").kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "probe.bake", R"({"path":"assets:/probes/a.probes"})").kind ==
          ErrorKind::ValidationFailed);
    CHECK(fails(editor, "probe.bake", R"({"entity":"/Hall","path":"assets:/probes/a.txt"})").kind ==
          ErrorKind::ValidationFailed);
    CHECK(fails(editor, "probe.bake", R"({"entity":"/Hall","path":"textures/a.probes"})").kind ==
          ErrorKind::ValidationFailed);
    CHECK(fails(editor, "probe.bake", R"({"entity":"/Hall","path":"assets:/.probes"})").kind ==
          ErrorKind::ValidationFailed);
    CHECK(fails(editor, "probe.bake", R"({"entity":"/Missing"})").kind == ErrorKind::NotFound);
    CHECK(fails(editor, "probe.bake", R"({"entity":"/Light"})").kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "probe.bake", R"({"entity":"/Hall","kind":"Irradiance"})").kind ==
          ErrorKind::ValidationFailed);
    CHECK(f.probes.requests.empty());

    // Two probes sharing one file would overwrite each other.
    ok(editor, "component.set_field",
       R"({"entity":"/Hall","type":"illusion.ReflectionProbe","path":"data","value":"assets:/probes/same.probes"})");
    ok(editor, "component.set_field",
       R"({"entity":"/Hall Light","type":"illusion.IrradianceVolume","path":"data","value":"assets:/probes/same.probes"})");
    CHECK(fails(editor, "probe.bake", "{}").kind == ErrorKind::PreconditionFailed);

    ok(editor, "entity.set_enabled", R"({"entity":"/Hall","enabled":false})");
    CHECK(fails(editor, "probe.bake", R"({"entity":"/Hall"})").kind == ErrorKind::PreconditionFailed);

    ok(editor, "play.start");
    CHECK(fails(editor, "probe.bake", "{}").kind == ErrorKind::PreconditionFailed);
    ok(editor, "play.stop");
}

TEST_CASE("probe.bake with alternate fills the second state of live volumes, which probe.clear empties too")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addProbes(editor);
    const auto alternateOf = [&editor] {
        return std::string(
            ok(editor, "component.get", R"({"entity":"/Hall Light","type":"illusion.IrradianceVolume"})")
                .root()
                .pointer("/value/alternateData")
                .asString()
                .value_or("?"));
    };
    CHECK(fails(editor, "probe.bake", R"({"alternate":true,"entity":"/Hall Light"})").kind ==
          ErrorKind::PreconditionFailed);
    CHECK(fails(editor, "probe.bake", R"({"alternate":true,"kind":"Reflection"})").kind ==
          ErrorKind::ValidationFailed);
    ok(editor, "component.set",
       R"({"entity":"/Hall Light","type":"illusion.IrradianceVolume","value":{"live":true}})");
    ok(editor, "probe.bake", R"({"kind":"Irradiance"})");
    const JsonDocument baked = ok(editor, "probe.bake", R"({"alternate":true})");
    CHECK(count(baked, "/irradianceVolumes") == 1);
    CHECK(count(baked, "/reflectionProbes") == 0);
    const std::string first = dataOf(editor, "/Hall Light", "illusion.IrradianceVolume");
    const std::string second = alternateOf();
    CHECK(second.ends_with(".alternate.probes"));
    CHECK(second != first);
    CHECK(baked.root().pointer("/probes/0/path").asString() == second);
    const std::filesystem::path assets = f.directory.path / "project" / "assets";
    CHECK(std::filesystem::exists(assets / second.substr(8)));

    // One state never overwrites the other.
    CHECK(
        fails(editor, "probe.bake", R"({"alternate":true,"entity":"/Hall Light","path":")" + first + R"("})")
            .kind == ErrorKind::PreconditionFailed);
    CHECK(fails(editor, "probe.bake", R"({"entity":"/Hall Light","path":")" + second + R"("})").kind ==
          ErrorKind::PreconditionFailed);

    // A second state whose file is gone needs a bake, though the first is as it was.
    CHECK(count(ok(editor, "probe.list", R"({"kind":"Irradiance"})"), "/needBake") == 0);
    std::filesystem::remove(assets / second.substr(8));
    const JsonDocument listed = ok(editor, "probe.list", R"({"kind":"Irradiance"})");
    CHECK(count(listed, "/needBake") == 1);
    CHECK(listed.root().pointer("/probes/0/state").asString() == "Baked");
    CHECK(listed.root().pointer("/probes/0/alternateState").asString() == "Missing");
    ok(editor, "probe.bake", R"({"alternate":true})");

    const JsonDocument cleared = ok(editor, "probe.clear", R"({"deleteFiles":true})");
    CHECK(count(cleared, "/deleted") == 2);
    CHECK(cleared.root().find("cleared").size() == 1);
    CHECK(alternateOf().empty());
    CHECK_FALSE(std::filesystem::exists(assets / second.substr(8)));
}

TEST_CASE("probe.clear empties the data, deletes files nothing else uses, and is undoable")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addProbes(editor);
    ok(editor, "probe.bake", "{}");
    const std::string reflection = dataOf(editor, "/Hall", "illusion.ReflectionProbe");
    const std::string volume = dataOf(editor, "/Hall Light", "illusion.IrradianceVolume");
    const std::filesystem::path root = f.directory.path / "project" / "assets";

    const JsonDocument one = ok(editor, "probe.clear", R"({"entity":"/Hall"})");
    CHECK(one.root().find("cleared").size() == 1);
    CHECK(count(one, "/deleted") == 0);
    CHECK(dataOf(editor, "/Hall", "illusion.ReflectionProbe").empty());
    CHECK(std::filesystem::exists(root / reflection.substr(8)));
    CHECK(stateOf(editor, "/Hall") == "Unbaked");
    ok(editor, "history.undo");
    CHECK(dataOf(editor, "/Hall", "illusion.ReflectionProbe") == reflection);

    const JsonDocument all = ok(editor, "probe.clear", R"({"deleteFiles":true})");
    CHECK(all.root().find("cleared").size() == 2);
    CHECK(count(all, "/deleted") == 2);
    CHECK_FALSE(std::filesystem::exists(root / reflection.substr(8)));
    CHECK_FALSE(std::filesystem::exists(root / volume.substr(8)));
    ok(editor, "history.undo");
    CHECK(std::filesystem::exists(root / reflection.substr(8)));
    CHECK(dataOf(editor, "/Hall Light", "illusion.IrradianceVolume") == volume);

    // Nothing to clear is not an error.
    ok(editor, "probe.clear", "{}");
    CHECK(count(ok(editor, "probe.clear", "{}"), "/deleted") == 0);
    CHECK(fails(editor, "probe.clear", R"({"kind":"x"})").kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "probe.clear", R"({"entity":"/Light"})").kind == ErrorKind::ValidationFailed);
}

TEST_CASE("probe.refresh asks the host for one reflection probe or all of them")
{
    EditorFixture f;
    EditorContext& editor = *f.editor;
    addProbes(editor);
    CHECK(count(ok(editor, "probe.refresh", "{}"), "/probes") == 1);
    CHECK(f.probes.refreshCalls == 1);
    CHECK(f.probes.refreshed.empty());
    CHECK(count(ok(editor, "probe.refresh", R"({"entity":"/Hall"})"), "/probes") == 1);
    CHECK(f.probes.refreshed.size() == 1);
    CHECK(fails(editor, "probe.refresh", R"({"entity":"/Hall Light"})").kind == ErrorKind::ValidationFailed);
    CHECK(fails(editor, "probe.refresh", R"({"entity":"/Missing"})").kind == ErrorKind::NotFound);
    CommandOptions dry;
    dry.dryRun = true;
    const u32 calls = f.probes.refreshCalls;
    CHECK(count(parseJson(*run(editor, "probe.refresh", "{}", dry)), "/probes") == 1);
    CHECK(f.probes.refreshCalls == calls);
}
