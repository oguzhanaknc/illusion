// Finding Entities by name and tag through SceneService (ADR 0068): the indexes of SceneLoaderService stay
// current through structural changes and announced renames, and lookups do not allocate.

#include "TestSupport.hpp"

#include <illusion/ecs/EntityGuid.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Reflection.hpp>
#include <illusion/ecs/SceneSerializer.hpp>
#include <illusion/ecs/Tags.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/runtime/SceneLoaderService.hpp>

#include <doctest/doctest.h>

#include <array>
#include <span>
#include <string>

using namespace illusion;

namespace
{

struct FindFixture
{
    World world;
    VirtualFileSystem files;
    SceneLoaderService service{world, files};
    SceneService& scenes = service;
};

} // namespace

TEST_CASE("find returns the Entity of a name, the lowest index of several, and null for none")
{
    FindFixture f;
    CHECK(f.scenes.find("Player").isNull());
    const Entity first = f.world.create(Name{"Guard"});
    const Entity player = f.world.create(Name{"Player"}, Transform{});
    const Entity second = f.world.create(Name{"Guard"});
    static_cast<void>(f.world.create(Transform{}));
    CHECK(f.scenes.find("Player") == player);
    CHECK(f.scenes.find("Guard") == first);
    CHECK(f.scenes.find("player").isNull());
    CHECK(f.scenes.find("").isNull());

    std::array<Entity, 4> found{};
    CHECK(f.scenes.findAll("Guard", found) == 2);
    CHECK(found[0] == first);
    CHECK(found[1] == second);
    CHECK(found[2].isNull());
    std::array<Entity, 1> one{};
    CHECK(f.scenes.findAll("Guard", one) == 2); // the total, with as many as fit
    CHECK(one[0] == first);
    CHECK(f.scenes.findAll("Guard", {}) == 2);
    CHECK(f.scenes.findAll("Nobody", found) == 0);
}

TEST_CASE("the name index follows created and destroyed Entities and added and removed Names")
{
    FindFixture f;
    const Entity door = f.world.create(Name{"Door"});
    CHECK(f.scenes.find("Door") == door);

    const Entity late = f.world.create(Name{"Late"});
    CHECK(f.scenes.find("Late") == late);
    f.world.destroy(door);
    CHECK(f.scenes.find("Door").isNull());

    // A recycled slot with the same name is the new Entity, not the destroyed one.
    const Entity again = f.world.create(Name{"Door"});
    CHECK(f.scenes.find("Door") == again);

    const Entity unnamed = f.world.create(Transform{});
    f.world.emplace<Name>(unnamed, Name{"Named Later"});
    CHECK(f.scenes.find("Named Later") == unnamed);
    f.world.remove<Name>(unnamed);
    CHECK(f.scenes.find("Named Later").isNull());

    // Inactive Entities are found too.
    const Entity parent = f.world.create(Transform{}, Disabled{});
    const Entity child = f.world.create(Name{"Hidden"}, Transform{});
    REQUIRE(setParent(f.world, child, parent));
    CHECK(f.scenes.find("Hidden") == child);
}

TEST_CASE("an announced rename moves an Entity in the name index, and a stale entry is never returned")
{
    FindFixture f;
    const Entity lamp = f.world.create(Name{"Lamp"});
    CHECK(f.scenes.find("Lamp") == lamp);

    f.world.get<Name>(lamp).value = "Torch";
    f.world.markChanged<Name>();
    CHECK(f.scenes.find("Torch") == lamp);
    CHECK(f.scenes.find("Lamp").isNull());

    // Written without markChanged(): the old name no longer matches, even before the index is rebuilt.
    f.world.get<Name>(lamp).value = "Candle";
    CHECK(f.scenes.find("Torch").isNull());
    std::array<Entity, 2> found{};
    CHECK(f.scenes.findAll("Torch", found) == 0);
    f.world.markChanged<Name>();
    CHECK(f.scenes.find("Candle") == lamp);
}

TEST_CASE("findTagged returns the Entities whose Tags hold a tag, each once, in index order")
{
    FindFixture f;
    const Entity guard = f.world.create(Name{"Guard"}, Tags{{"enemy", "patrol"}});
    const Entity dog = f.world.create(Tags{{"", "enemy", "enemy", "animal"}});
    static_cast<void>(f.world.create(Tags{{"friend"}}));
    std::array<Entity, 4> found{};
    CHECK(f.scenes.findTagged("enemy", found) == 2);
    CHECK(found[0] == guard);
    CHECK(found[1] == dog);
    CHECK(f.scenes.findTagged("patrol", found) == 1);
    CHECK(f.scenes.findTagged("", found) == 0);
    CHECK(f.scenes.findTagged("ENEMY", found) == 0);
    CHECK(hasTag(f.world.get<Tags>(dog), "animal"));
    CHECK_FALSE(hasTag(f.world.get<Tags>(dog), ""));

    f.world.get<Tags>(guard).values[0] = "ally";
    f.world.markChanged<Tags>();
    CHECK(f.scenes.findTagged("enemy", found) == 1);
    CHECK(found[0] == dog);
    CHECK(f.scenes.findTagged("ally", found) == 1);
    f.world.destroy(dog);
    CHECK(f.scenes.findTagged("enemy", found) == 0);
}

TEST_CASE("Tags are saved with the scene and reject invalid tags")
{
    reflectCoreComponents();
    World world;
    static_cast<void>(world.create(Name{"Guard"}, Tags{{"enemy", "", "patrol"}}));
    static_cast<void>(assignMissingGuids(world));
    const SceneSaveResult saved = saveScene(world);
    REQUIRE(saved.ok());
    World loaded;
    REQUIRE(loadScene(loaded, saved.json).ok());
    VirtualFileSystem files;
    SceneLoaderService service(loaded, files);
    std::array<Entity, 2> found{};
    REQUIRE(service.findTagged("patrol", found) == 1);
    CHECK(loaded.get<Tags>(found[0]) == Tags{{"enemy", "", "patrol"}});

    World invalid;
    static_cast<void>(invalid.create(Tags{{"a/b"}}));
    static_cast<void>(assignMissingGuids(invalid));
    const SceneSaveResult written = saveScene(invalid);
    REQUIRE(written.ok());
    World rejected;
    const SceneLoadResult result = loadScene(rejected, written.json);
    CHECK_FALSE(result.ok());
    CHECK(result.error.find("must not contain '/'") != std::string::npos);
}

TEST_CASE("finding Entities by name and tag does not allocate once the indexes are built")
{
    FindFixture f;
    for (int i = 0; i < 100; ++i)
    {
        static_cast<void>(f.world.create(Name{i % 2 == 0 ? "Even" : "Odd"}, Tags{{"crowd"}}));
    }
    std::array<Entity, 64> found{};
    static_cast<void>(f.scenes.find("Even"));
    static_cast<void>(f.scenes.findTagged("crowd", found));
    test::ScopedAllocationCounter allocations;
    for (int i = 0; i < 10; ++i)
    {
        CHECK(!f.scenes.find("Odd").isNull());
        CHECK(f.scenes.findAll("Even", found) == 50);
        CHECK(f.scenes.findTagged("crowd", found) == 100);
    }
    CHECK(allocations.count() == 0);
}

TEST_CASE("SceneLoaderService stores the game clock for the session")
{
    FindFixture f;
    CHECK_FALSE(f.scenes.isPaused());
    CHECK(f.scenes.timeScale() == 1.0f);
    f.scenes.setPaused(true);
    CHECK(f.scenes.isPaused());
    f.scenes.setTimeScale(0.5f);
    CHECK(f.scenes.timeScale() == 0.5f);
    f.scenes.setPaused(false);
    CHECK_FALSE(f.scenes.isPaused());
}
