#pragma once

/// @file
/// Streaming of terrain tiles (docs/adr/0074-terrain.md): which tiles of the Terrains with a
/// Terrain::streamingDistance keep their data loaded. TerrainStreaming decides it once per frame from the
/// streaming views (camera positions) and a clock the caller gives, into a TerrainTileStreaming Component on
/// each such tile; the RenderAssetResolver and the PhysicsAssetResolver load the resident tiles nearest first
/// and drop the others. Tiles of Terrains that do not stream get no TerrainTileStreaming and stay resident.
///
/// @code
/// illusion::TerrainStreaming streaming;
/// const illusion::Vec3 views[] = {cameraPosition};
/// streaming.update(world, views, illusion::monotonicSeconds()); // before the resolvers
/// @endcode

#include <illusion/core/Base.hpp>
#include <illusion/core/Math.hpp>
#include <illusion/ecs/Entity.hpp>

#include <span>
#include <vector>

namespace illusion
{

class World;

/// Seconds a tile stays resident after it left the streaming distance, by default.
inline constexpr f64 kTerrainStreamingCooldown = 5.0;

/// Tile loads a resolver keeps in flight at once: the nearest wanted tiles first.
inline constexpr u32 kTerrainLoadsInFlight = 2;

/// Whether one tile of a streamed Terrain keeps its data (runtime state, reflected as
/// "illusion.TerrainTileStreaming", TypeMeta::transient). Written by TerrainStreaming::update().
struct TerrainTileStreaming
{
    f32 distance = 0.0f;   ///< Horizontal distance in metres from the nearest view to the tile's rectangle.
    f64 leftAt = 0.0;      ///< Clock time at which the tile last left the streaming distance.
    u32 order = 0;         ///< Rank by distance among the resident tiles (0 the nearest): the load order.
    bool inRange = false;  ///< Within the streaming distance of a view.
    bool resident = false; ///< Its data is wanted: in range, or out of it for less than the cooldown.
};

/// Counters of a TerrainStreaming.
struct TerrainStreamingStatistics
{
    u32 tiles = 0;    ///< Tiles of streamed Terrains after the last update().
    u32 inRange = 0;  ///< Of those, the ones within the streaming distance.
    u32 resident = 0; ///< Of those, the ones whose data is wanted (in range or cooling down).
    u32 released = 0; ///< Tiles that stopped being resident, since construction.
};

/// Decides which tiles of streamed Terrains are resident. Use on the thread that updates the World.
class TerrainStreaming : NonCopyable
{
public:
    /// Tiles stay resident for @p cooldownSeconds after they leave the streaming distance.
    explicit TerrainStreaming(f64 cooldownSeconds = kTerrainStreamingCooldown);

    /// Updates the TerrainTileStreaming of every tile of a Terrain with a streaming distance (adding it to
    /// new ones and removing it from tiles whose Terrain stopped streaming) from @p views at clock time
    /// @p seconds. A tile is in range when its rectangle is within the distance of a view (none without
    /// views); a tile that was never resident is not resident until it is in range. Entities with the
    /// Inactive tag are skipped. Does not allocate unless tiles were added since the last call.
    void update(World& world, std::span<const Vec3> views, f64 seconds);

    /// Seconds a tile stays resident after it leaves the streaming distance.
    [[nodiscard]] f64 cooldown() const noexcept { return m_cooldown; }

    /// Counters.
    [[nodiscard]] const TerrainStreamingStatistics& statistics() const noexcept { return m_statistics; }

private:
    struct Ranked
    {
        f32 distance = 0.0f;
        Entity entity;
    };

    f64 m_cooldown = kTerrainStreamingCooldown;
    std::vector<Entity> m_changed;
    std::vector<Ranked> m_ranked;
    TerrainStreamingStatistics m_statistics;
};

/// Horizontal distance from @p view to the rectangle of a tile with corner @p corner and edge @p tileSize
/// (0 inside it).
[[nodiscard]] f32 terrainTileDistance(const Vec3& view, const Vec3& corner, f32 tileSize) noexcept;

/// True if the data of the TerrainTile on @p entity should be loaded: it has no TerrainTileStreaming (its
/// Terrain does not stream) or it is resident.
[[nodiscard]] bool terrainTileResident(const World& world, Entity entity) noexcept;

} // namespace illusion
