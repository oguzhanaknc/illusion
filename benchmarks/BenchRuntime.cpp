#include "Budget.hpp"

#include <illusion/core/JobSystem.hpp>
#include <illusion/core/Module.hpp>
#include <illusion/ecs/Name.hpp>
#include <illusion/ecs/Tags.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/modules/ModuleHost.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/runtime/GameSession.hpp>
#include <illusion/runtime/SceneLoaderService.hpp>

#include <array>
#include <format>

using namespace illusion;

namespace
{

bool loadEmpty(ModuleContext&)
{
    return true;
}

void updateEmpty(ModuleContext&, f64)
{
}

constexpr ModuleApi kEmptyModule = makeModuleApi("bench_empty", "1.0.0", &loadEmpty, nullptr, &updateEmpty);

} // namespace

// One update of a GameSession over an empty World with one module attached: the fixed cost of every step
// (input, module dispatch, guids, physics, hierarchy, audio) that every game pays.
ILL_BENCHMARK("runtime/session-step-empty", 50000.0)
{
    JobSystem jobs(JobSystemDesc{2, 1024});
    VirtualFileSystem files;
    ModuleHost modules(jobs);
    if (modules.add(kEmptyModule))
    {
        return;
    }
    GameSessionDesc desc;
    desc.jobs = &jobs;
    desc.files = &files;
    desc.modules = &modules;
    desc.audioOutput = AudioOutput::Offline;
    auto session = GameSession::create(desc);
    if (!session)
    {
        return;
    }
    (*session)->start();
    bench.unit("step").run("GameSession::update", [&] { (*session)->update(1.0 / 60.0); });
}

// SceneService::find() and findTagged() in a World of 10,000 named Entities, a tenth of them tagged, once the
// indexes are built: what a module pays to look up an Entity every update.
ILL_BENCHMARK("runtime/find-entity", 40000.0)
{
    World world;
    for (int i = 0; i < 10000; ++i)
    {
        Tags tags;
        if (i % 10 == 0)
        {
            tags.values[0] = "enemy";
        }
        world.create(Name{std::format("Entity {}", i)}, tags);
    }
    VirtualFileSystem files;
    SceneLoaderService scenes(world, files);
    std::array<Entity, 16> found{};
    u64 sum = 0;
    bench.unit("lookup").run("find + findTagged", [&] {
        sum += scenes.find("Entity 7777").index;
        sum += scenes.findTagged("enemy", found);
    });
    ankerl::nanobench::doNotOptimizeAway(sum);
}
