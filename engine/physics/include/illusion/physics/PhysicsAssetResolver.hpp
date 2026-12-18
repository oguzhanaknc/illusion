#pragma once

/// @file
/// Cooks the mesh assets of ConvexHull and Mesh Colliders (Collider::mesh) into PhysicsWorld geometry.
///
/// @code
/// illusion::PhysicsAssetResolver colliders(physics, streamer);
/// while (running)
/// {
///     streamer.update();
///     colliders.update(); // before physics.update()
///     physics.update(deltaSeconds);
/// }
/// @endcode

#include <illusion/core/Base.hpp>

#include <memory>

namespace illusion
{

class AssetStreamer;
class PhysicsWorld;
class World;
struct AssetRef;
struct RagdollProfile;

/// Counters of a PhysicsAssetResolver.
struct PhysicsAssetStatistics
{
    u32 geometries = 0; ///< Shapes cooked (one per mesh asset, mesh index and shape kind).
    u32 pending = 0;    ///< Colliders waiting for their model or material after the last update().
    u32 failures = 0;   ///< Mesh assets and materials that could not be read, since construction.
    u32 reloads = 0;    ///< Reloads of changed models finished, since construction.
    /// Triangles of the cooked Mesh shapes (their latest geometry). Only full-detail triangles collide: the
    /// levels of detail of a model (Submesh::lods) are not part of its collision mesh.
    u64 triangles = 0;
};

/// Keeps Collider::geometry of the ConvexHull and Mesh Colliders of a PhysicsWorld's World in step with their
/// Collider::mesh assets. Models load through an AssetStreamer; each mesh is cooked once per shape kind (a
/// triangle mesh of all its submeshes, or the convex hull of its vertices) and shared by every Collider that
/// uses it. HeightField Colliders get the height field of their Entity's TerrainTile, loaded from its
/// `.terrain` file and spaced by the parent Terrain's tile size (ADR 0074); tiles of a streamed Terrain get
/// it only while their TerrainTileStreaming is resident (loaded nearest first, kTerrainLoadsInFlight at a
/// time) and lose it, with the cooked height field, when they stop being resident. A Collider whose geometry
/// changes is rebuilt. Entities with the Inactive tag are skipped. Use on the thread that updates the
/// PhysicsWorld.
///
/// Live reload: when AssetStreamer::reload() reports a model file (AssetReloadedEvent), the geometry made
/// from it is cooked again and the Colliders that use it are rebuilt; the previous geometry stays when the
/// reload fails. See docs/adr/0045-asset-catalog-and-file-watching.md.
///
/// It also loads the `.ragdoll` profiles of Ragdoll Components (ragdollProfile()), again when their file
/// changes, and gives each Collider without a Collider::surface the surface type of its Entity's MeshRenderer
/// material (Collider::materialSurface, read from the `.material` file; ADR 0068).
class PhysicsAssetResolver : NonCopyable
{
public:
    /// @p physics and @p streamer must outlive the resolver.
    PhysicsAssetResolver(PhysicsWorld& physics, AssetStreamer& streamer);

    /// Destroys the cooked geometry (bodies keep theirs until they are rebuilt or removed).
    ~PhysicsAssetResolver();

    /// Cooks finished models and updates the Colliders whose asset changed. Call before
    /// PhysicsWorld::update().
    void update();

    /// Calls update() and waits for the streamer until no Collider waits for its model or material.
    void waitIdle();

    /// Counters.
    [[nodiscard]] const PhysicsAssetStatistics& statistics() const noexcept;

    /// The `.ragdoll` profile @p profile (parseRagdollProfile()), loaded through the streamer on the first
    /// call: null while it loads, and null with @p failed set when it cannot be read (logged once). A reload
    /// that fails keeps the previous profile.
    [[nodiscard]] const RagdollProfile* ragdollProfile(const AssetRef& profile, bool& failed);

private:
    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace illusion
