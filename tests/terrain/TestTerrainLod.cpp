// CDLOD node selection (docs/adr/0074-terrain.md): level ranges, full coverage without overlap, neighbours at
// most one level apart with matching morphs on their shared edges, pass bits per view, determinism and no
// allocation; and the patch mesh every node is drawn with.

#include "TestSupport.hpp"

#include <illusion/terrain/TerrainLod.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <vector>

using namespace illusion;

namespace
{

TerrainTileData hillyTile(u32 resolution, f32 phase)
{
    std::vector<f32> heights(static_cast<usize>(resolution) * resolution);
    for (u32 z = 0; z < resolution; ++z)
    {
        for (u32 x = 0; x < resolution; ++x)
        {
            heights[static_cast<usize>(z) * resolution + x] =
                20.0f * std::sin(static_cast<f32>(x) * 0.05f + phase) * std::cos(static_cast<f32>(z) * 0.04f);
        }
    }
    return makeTerrainTileData(resolution, heights);
}

// A frustum that holds every tile of the tests: an orthographic view straight down.
Frustum everything()
{
    const Mat4 view = glm::lookAt(Vec3(0.0f, 5000.0f, 0.0f), Vec3(0.0f), Vec3(0.0f, 0.0f, -1.0f));
    return Frustum::fromViewProjection(
        orthographicReversedZ(-4000.0f, 4000.0f, -4000.0f, 4000.0f, 0.1f, 20000.0f) * view);
}

// An orthographic view straight down onto the square [minimum, maximum] in X and Z.
Frustum box(f32 minimum, f32 maximum)
{
    const f32 centre = 0.5f * (minimum + maximum);
    const f32 half = 0.5f * (maximum - minimum);
    const Mat4 view =
        glm::lookAt(Vec3(centre, 5000.0f, centre), Vec3(centre, 0.0f, centre), Vec3(0.0f, 0.0f, -1.0f));
    return Frustum::fromViewProjection(orthographicReversedZ(-half, half, -half, half, 0.1f, 20000.0f) *
                                       view);
}

struct Grid
{
    TerrainLodSettings settings;
    std::vector<TerrainTileData> data;
    std::vector<TerrainSelectionTile> tiles;
};

// @p count x @p count tiles of 257 samples and 256 m with their corners from the origin.
Grid grid(u32 count)
{
    Grid result;
    result.data.reserve(static_cast<usize>(count) * count);
    for (u32 z = 0; z < count; ++z)
    {
        for (u32 x = 0; x < count; ++x)
        {
            result.data.push_back(hillyTile(257, static_cast<f32>(x * 7u + z)));
        }
    }
    for (u32 i = 0; i < result.data.size(); ++i)
    {
        result.tiles.push_back(TerrainSelectionTile{
            Vec3(static_cast<f32>(i % count) * 256.0f, 5.0f, static_cast<f32>(i / count) * 256.0f),
            &result.data[i], i});
    }
    return result;
}

std::vector<TerrainNode> select(const Grid& terrain, const TerrainSelectionView& view)
{
    std::vector<TerrainNode> nodes;
    const u32 count = selectTerrainNodes(terrain.settings, terrain.tiles, view, nodes);
    nodes.resize(count);
    CHECK(selectTerrainNodes(terrain.settings, terrain.tiles, view, nodes) == count);
    return nodes;
}

} // namespace

TEST_CASE(
    "terrain level ranges double per level, are raised for crack-free morphing and morph near their end")
{
    const TerrainLodRanges ranges = terrainLodRanges(TerrainLodSettings{});
    REQUIRE(ranges.levels == 4);
    CHECK(ranges.range[0] == doctest::Approx(160.0f));
    CHECK(ranges.range[1] == doctest::Approx(320.0f));
    CHECK(ranges.range[3] == doctest::Approx(1280.0f));
    CHECK(ranges.morphStart[0] == doctest::Approx(160.0f - 0.35f * 160.0f));
    CHECK(ranges.morphStart[1] == doctest::Approx(320.0f - 0.35f * 160.0f));

    // A finest range shorter than three finest nodes over the non-morphing part is raised.
    const TerrainLodRanges near = terrainLodRanges(TerrainLodSettings{.lodDistance = 10.0f});
    CHECK(near.range[0] == doctest::Approx(3.0f * 32.0f / 0.65f));
    const TerrainLodRanges clamped = terrainLodRanges(TerrainLodSettings{.morphRatio = 5.0f});
    // The ratio is clamped to 0.5, which raises the finest range to 3 * 32 / 0.5.
    CHECK(clamped.range[0] == doctest::Approx(192.0f));
    CHECK(clamped.morphStart[0] == doctest::Approx(96.0f));

    CHECK(terrainLodRanges(TerrainLodSettings{.resolution = 100}).levels == 0);
    CHECK(terrainLodRanges(TerrainLodSettings{.tileSize = 0.0f}).levels == 0);
    CHECK(terrainLodRanges(TerrainLodSettings{.tileSize = std::nanf("")}).levels == 0);

    CHECK(terrainMorphFactor(50.0f, 100.0f, 200.0f) == 0.0f);
    CHECK(terrainMorphFactor(150.0f, 100.0f, 200.0f) == doctest::Approx(0.5f));
    CHECK(terrainMorphFactor(250.0f, 100.0f, 200.0f) == 1.0f);
    CHECK(terrainMorphFactor(250.0f, 200.0f, 200.0f) == 1.0f);
    CHECK(terrainMorphFactor(150.0f, 200.0f, 200.0f) == 0.0f);
}

TEST_CASE("terrain nodes cover every tile once, neighbours differ by at most one level and their edges match")
{
    const Grid terrain = grid(4);
    const TerrainLodRanges ranges = terrainLodRanges(terrain.settings);
    const Frustum frustum = everything();
    for (const Vec3 camera :
         {Vec3(100.0f, 30.0f, 100.0f), Vec3(512.0f, 10.0f, 300.0f), Vec3(-200.0f, 400.0f, 900.0f),
          Vec3(1023.0f, 5.0f, 1023.0f), Vec3(700.0f, 60.0f, 33.0f)})
    {
        CAPTURE(camera);
        const std::vector<TerrainNode> nodes =
            select(terrain, TerrainSelectionView{.camera = camera, .frustum = &frustum});
        // Rasterise the nodes into cells of the finest node size.
        constexpr u32 kCells = 32;
        std::vector<i32> level(kCells * kCells, -1);
        std::vector<u32> owner(kCells * kCells, 0);
        for (u32 n = 0; n < nodes.size(); ++n)
        {
            const TerrainNode& node = nodes[n];
            CHECK(node.passes == 1u);
            CHECK(node.minY <= node.maxY);
            const auto x0 = static_cast<u32>(std::lround(node.origin.x / 32.0f));
            const auto z0 = static_cast<u32>(std::lround(node.origin.z / 32.0f));
            const auto cells = static_cast<u32>(std::lround(node.size / 32.0f));
            CHECK(cells == 1u << node.level);
            for (u32 z = z0; z < z0 + cells; ++z)
            {
                for (u32 x = x0; x < x0 + cells; ++x)
                {
                    REQUIRE(x < kCells);
                    REQUIRE(z < kCells);
                    CHECK(level[z * kCells + x] == -1);
                    level[z * kCells + x] = static_cast<i32>(node.level);
                    owner[z * kCells + x] = n;
                }
            }
        }
        for (u32 z = 0; z < kCells; ++z)
        {
            for (u32 x = 0; x < kCells; ++x)
            {
                REQUIRE(level[z * kCells + x] >= 0);
                for (const auto& [nx, nz] : {std::pair{x + 1u, z}, std::pair{x, z + 1u}})
                {
                    if (nx >= kCells || nz >= kCells)
                    {
                        continue;
                    }
                    const i32 a = level[z * kCells + x];
                    const i32 b = level[nz * kCells + nx];
                    CHECK(std::abs(a - b) <= 1);
                    if (a == b)
                    {
                        continue;
                    }
                    // On the shared edge the finer node is fully morphed and the coarser one not yet
                    // morphing.
                    const TerrainNode& fine = nodes[owner[(a < b ? z : nz) * kCells + (a < b ? x : nx)]];
                    const TerrainNode& coarse = nodes[owner[(a < b ? nz : z) * kCells + (a < b ? nx : x)]];
                    const Vec3 edge(static_cast<f32>(nx) * 32.0f, coarse.minY, static_cast<f32>(nz) * 32.0f);
                    for (const f32 along : {0.0f, 16.0f, 32.0f})
                    {
                        const Vec3 point =
                            nx != x ? edge + Vec3(0.0f, 0.0f, along) : edge + Vec3(along, 0.0f, 0.0f);
                        const f32 distance = terrainLodDistance(camera, point.x, point.z, fine.morphHeight);
                        CHECK(fine.morphHeight == coarse.morphHeight);
                        CHECK(terrainMorphFactor(distance, fine.morphStart, fine.morphEnd) == 1.0f);
                        CHECK(terrainMorphFactor(distance, coarse.morphStart, coarse.morphEnd) == 0.0f);
                    }
                }
            }
        }
        // The camera's own node is of the finest level when the camera is over the terrain, low.
        if (camera.x > 0.0f && camera.z > 0.0f && camera.y < 100.0f)
        {
            const auto x = static_cast<u32>(camera.x / 32.0f);
            const auto z = static_cast<u32>(camera.z / 32.0f);
            CHECK(level[z * kCells + x] == 0);
        }
        CHECK(ranges.levels == 4);
    }
}

TEST_CASE("terrain nodes carry the passes of the views that see them and the coarsest level never morphs")
{
    const Grid terrain = grid(2);
    const Frustum camera = box(0.0f, 200.0f);
    const std::array<Frustum, 2> shadows{box(300.0f, 500.0f), everything()};
    const TerrainSelectionView view{.camera = Vec3(2000.0f, 50.0f, 2000.0f),
                                    .frustum = &camera,
                                    .shadowViews = shadows,
                                    .shadowMask = 0b11u};
    const std::vector<TerrainNode> nodes = select(terrain, view);
    REQUIRE_FALSE(nodes.empty());
    bool shadowOnly = false;
    for (const TerrainNode& node : nodes)
    {
        CHECK((node.passes & 4u) != 0); // the second shadow view sees everything
        CHECK(node.level == 3);         // far from the camera
        CHECK(node.morphStart > 1e37f);
        if (node.tile == 3)
        {
            CHECK((node.passes & 1u) == 0);
            shadowOnly = true;
        }
        if (node.tile == 0)
        {
            CHECK((node.passes & 1u) != 0);
        }
    }
    CHECK(shadowOnly);

    // Shadow views outside the mask see nothing; a node no view sees is not selected.
    const std::vector<TerrainNode> cameraOnly = select(
        terrain, TerrainSelectionView{.camera = view.camera, .frustum = &camera, .shadowViews = shadows});
    for (const TerrainNode& node : cameraOnly)
    {
        CHECK(node.passes == 1u);
        CHECK(node.origin.x < 256.0f + 1e-3f);
        CHECK(node.origin.z < 256.0f + 1e-3f);
    }
    CHECK(select(terrain, TerrainSelectionView{.camera = view.camera}).empty());
}

TEST_CASE("terrain selection skips tiles of another resolution and reports the nodes beyond its buffer")
{
    Grid terrain = grid(2);
    const TerrainTileData small = hillyTile(33, 0.0f);
    terrain.tiles[1].data = &small;
    terrain.tiles[2].data = nullptr;
    const Frustum frustum = everything();
    const TerrainSelectionView view{.camera = Vec3(10.0f, 5.0f, 10.0f), .frustum = &frustum};
    const std::vector<TerrainNode> all = select(terrain, view);
    REQUIRE(all.size() > 4);
    for (const TerrainNode& node : all)
    {
        CHECK((node.tile == 0 || node.tile == 3));
    }
    std::vector<TerrainNode> few(3);
    CHECK(selectTerrainNodes(terrain.settings, terrain.tiles, view, few) == all.size());
    for (usize i = 0; i < few.size(); ++i)
    {
        CHECK(few[i].origin == all[i].origin);
        CHECK(few[i].level == all[i].level);
    }
    CHECK(selectTerrainNodes(TerrainLodSettings{.resolution = 100}, terrain.tiles, view, few) == 0);
}

TEST_CASE("terrain selection is deterministic and allocation-free")
{
    const Grid terrain = grid(4);
    const Frustum frustum = everything();
    const TerrainSelectionView view{.camera = Vec3(300.0f, 20.0f, 650.0f), .frustum = &frustum};
    std::vector<TerrainNode> first(1024);
    std::vector<TerrainNode> second(1024);
    usize allocations = 0;
    u32 a = 0;
    u32 b = 0;
    {
        test::ScopedAllocationCounter counter;
        a = selectTerrainNodes(terrain.settings, terrain.tiles, view, first);
        b = selectTerrainNodes(terrain.settings, terrain.tiles, view, second);
        allocations = counter.count();
    }
    CHECK(allocations == 0);
    REQUIRE(a == b);
    REQUIRE(a <= first.size());
    for (u32 i = 0; i < a; ++i)
    {
        CHECK(first[i].origin == second[i].origin);
        CHECK(first[i].level == second[i].level);
        CHECK(first[i].tile == second[i].tile);
    }
}

TEST_CASE("the terrain patch is a 32 x 32 quad grid over the unit square facing up")
{
    const MeshData patch = makeTerrainPatchMesh();
    REQUIRE(patch.vertices.size() == 33u * 33u);
    REQUIRE(patch.indices.size() == 32u * 32u * 6u);
    REQUIRE(patch.submeshes.size() == 1);
    CHECK(patch.submeshes[0].indexCount == patch.indices.size());
    CHECK(patch.bounds.min == Vec3(0.0f));
    CHECK(patch.bounds.max == Vec3(1.0f, 0.0f, 1.0f));
    for (usize i = 0; i < patch.indices.size(); i += 3)
    {
        const Vec3 a = patch.vertices[patch.indices[i]].position;
        const Vec3 b = patch.vertices[patch.indices[i + 1]].position;
        const Vec3 c = patch.vertices[patch.indices[i + 2]].position;
        CHECK(glm::cross(b - a, c - a).y > 0.0f);
    }
    // The first quad is split along its diagonal from (0, 0) to (1, 1).
    CHECK(patch.indices[0] == 0);
    CHECK(patch.indices[2] == 34);
    CHECK(patch.indices[4] == 34);
}

TEST_CASE("terrain level distances are horizontal plus the camera's height above the terrain's height range")
{
    const Grid terrain = grid(2);
    const Frustum frustum = everything();
    f32 highest = 0.0f;
    for (const TerrainSelectionTile& tile : terrain.tiles)
    {
        highest = std::max(highest, tile.corner.y + tile.data->maxHeight);
    }
    const std::vector<TerrainNode> above = select(
        terrain, TerrainSelectionView{.camera = Vec3(10.0f, highest + 300.0f, 10.0f), .frustum = &frustum});
    REQUIRE_FALSE(above.empty());
    for (const TerrainNode& node : above)
    {
        CHECK(node.morphHeight == doctest::Approx(300.0f));
        CHECK(node.level >= 1); // 300 m up: beyond the finest range of 160 m
    }
    const std::vector<TerrainNode> within =
        select(terrain, TerrainSelectionView{.camera = Vec3(10.0f, 5.0f, 10.0f), .frustum = &frustum});
    REQUIRE_FALSE(within.empty());
    CHECK(within.front().morphHeight == 0.0f);
    CHECK(terrainLodDistance(Vec3(3.0f, 100.0f, 4.0f), 0.0f, 0.0f, 12.0f) == doctest::Approx(13.0f));
}
