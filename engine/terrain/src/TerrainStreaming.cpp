#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Tags.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/terrain/TerrainComponents.hpp>
#include <illusion/terrain/TerrainStreaming.hpp>

#include <algorithm>
#include <cmath>
#include <limits>

namespace illusion
{
namespace
{

// The Terrain of @p entity's parent when it streams, else nullptr.
const Terrain* streamedTerrain(const World& world, const Hierarchy& hierarchy) noexcept
{
    if (!world.isAlive(hierarchy.parent))
    {
        return nullptr;
    }
    const Terrain* terrain = world.tryGet<Terrain>(hierarchy.parent);
    return terrain != nullptr && terrain->streamingDistance > 0.0f && terrain->tileSize > 0.0f ? terrain
                                                                                               : nullptr;
}

} // namespace

f32 terrainTileDistance(const Vec3& view, const Vec3& corner, f32 tileSize) noexcept
{
    const f32 dx = std::max({corner.x - view.x, 0.0f, view.x - (corner.x + tileSize)});
    const f32 dz = std::max({corner.z - view.z, 0.0f, view.z - (corner.z + tileSize)});
    return std::sqrt(dx * dx + dz * dz);
}

bool terrainTileResident(const World& world, Entity entity) noexcept
{
    const TerrainTileStreaming* streaming = world.tryGet<TerrainTileStreaming>(entity);
    return streaming == nullptr || streaming->resident;
}

TerrainStreaming::TerrainStreaming(f64 cooldownSeconds)
    : m_cooldown(std::max(cooldownSeconds, 0.0))
{
}

void TerrainStreaming::update(World& world, std::span<const Vec3> views, f64 seconds)
{
    ILL_PROFILE_SCOPE_N("TerrainStreaming::update");
    m_changed.clear();
    world.query<const TerrainTile, const Hierarchy>().without<TerrainTileStreaming, Inactive>().each(
        [&](Entity entity, const TerrainTile&, const Hierarchy& hierarchy) {
            if (streamedTerrain(world, hierarchy) != nullptr)
            {
                m_changed.push_back(entity);
            }
        });
    for (const Entity entity : m_changed)
    {
        world.emplace<TerrainTileStreaming>(entity, TerrainTileStreaming{});
    }
    m_changed.clear();
    world.query<const TerrainTileStreaming>().without<Inactive>().each(
        [&](Entity entity, const TerrainTileStreaming&) {
            const Hierarchy* hierarchy = world.tryGet<Hierarchy>(entity);
            if (!world.has<TerrainTile>(entity) || hierarchy == nullptr ||
                streamedTerrain(world, *hierarchy) == nullptr)
            {
                m_changed.push_back(entity);
            }
        });
    for (const Entity entity : m_changed)
    {
        world.remove<TerrainTileStreaming>(entity);
    }

    TerrainStreamingStatistics statistics{.tiles = 0, .inRange = 0, .resident = 0, .released = 0};
    statistics.released = m_statistics.released;
    m_ranked.clear();
    m_ranked.reserve(world.query<const TerrainTileStreaming>().count());
    world.query<const Transform, const Hierarchy, TerrainTileStreaming>().without<Inactive>().each(
        [&](Entity entity, const Transform& transform, const Hierarchy& hierarchy,
            TerrainTileStreaming& streaming) {
            const Terrain* terrain = streamedTerrain(world, hierarchy);
            if (terrain == nullptr)
            {
                return;
            }
            f32 distance = std::numeric_limits<f32>::max();
            for (const Vec3& view : views)
            {
                distance =
                    std::min(distance, terrainTileDistance(view, transform.position, terrain->tileSize));
            }
            const bool inRange = distance <= terrain->streamingDistance;
            if (streaming.inRange && !inRange)
            {
                streaming.leftAt = seconds;
            }
            const bool resident = inRange || (streaming.resident && seconds - streaming.leftAt < m_cooldown);
            statistics.released += streaming.resident && !resident ? 1u : 0u;
            streaming.distance = distance;
            streaming.inRange = inRange;
            streaming.resident = resident;
            ++statistics.tiles;
            statistics.inRange += inRange ? 1u : 0u;
            if (resident)
            {
                m_ranked.push_back(Ranked{distance, entity});
            }
        });
    std::sort(m_ranked.begin(), m_ranked.end(), [](const Ranked& a, const Ranked& b) {
        return a.distance < b.distance || (a.distance == b.distance && a.entity.index < b.entity.index);
    });
    for (usize i = 0; i < m_ranked.size(); ++i)
    {
        world.get<TerrainTileStreaming>(m_ranked[i].entity).order = static_cast<u32>(i);
    }
    statistics.resident = static_cast<u32>(m_ranked.size());
    m_statistics = statistics;
}

} // namespace illusion
