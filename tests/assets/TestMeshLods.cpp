#include "AssetTestProject.hpp"

#include <illusion/assets/AssetDatabase.hpp>
#include <illusion/assets/AssetFormat.hpp>
#include <illusion/assets/ImportSettings.hpp>
#include <illusion/assets/Mesh.hpp>
#include <illusion/assets/Model.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <tuple>
#include <utility>
#include <vector>

using namespace illusion;

namespace
{

// Indices of level @p level of @p submesh.
std::span<const u32> levelIndices(const MeshData& mesh, const Submesh& submesh, u32 level)
{
    const SubmeshLod range = submesh.level(level);
    return std::span<const u32>(mesh.indices).subspan(range.indexOffset, range.indexCount);
}

// A sphere split into two submeshes (upper and lower half of the triangles) with different materials.
MeshData twoMaterialSphere()
{
    MeshData mesh = makeSphere(1.0f, 64, 32);
    const u32 half = static_cast<u32>(mesh.indices.size() / 6) * 3;
    mesh.submeshes.clear();
    Submesh upper;
    upper.indexCount = half;
    upper.material = 0;
    Submesh lower;
    lower.indexOffset = half;
    lower.indexCount = static_cast<u32>(mesh.indices.size()) - half;
    lower.material = 1;
    mesh.submeshes = {upper, lower};
    mesh.computeBounds();
    return mesh;
}

// Foliage: @p count square cards of two triangles each (no shared vertices), 0.2 units wide, spread over a
// 10 unit cube by a fixed sequence.
MeshData cardFoliage(u32 count)
{
    MeshData mesh;
    u32 state = 12345u;
    const auto next = [&state] {
        state = state * 1664525u + 1013904223u;
        return static_cast<f32>(state >> 8) / static_cast<f32>(1u << 24);
    };
    for (u32 card = 0; card < count; ++card)
    {
        const Vec3 centre(next() * 10.0f, next() * 10.0f, next() * 10.0f);
        const u32 base = static_cast<u32>(mesh.vertices.size());
        for (const Vec2 corner : {Vec2(-0.1f, -0.1f), Vec2(0.1f, -0.1f), Vec2(0.1f, 0.1f), Vec2(-0.1f, 0.1f)})
        {
            Vertex vertex;
            vertex.position = centre + Vec3(corner.x, corner.y, 0.0f);
            vertex.normal = Vec3(0.0f, 0.0f, 1.0f);
            vertex.uv = corner * 5.0f + Vec2(0.5f);
            mesh.vertices.push_back(vertex);
        }
        mesh.indices.insert(mesh.indices.end(), {base, base + 1, base + 2, base, base + 2, base + 3});
    }
    Submesh submesh;
    submesh.indexCount = static_cast<u32>(mesh.indices.size());
    mesh.submeshes = {submesh};
    mesh.computeBounds();
    return mesh;
}

// Largest bounding-box extent of the triangles of @p indices (each triangle of a square card spans it).
f32 largestCard(const MeshData& mesh, std::span<const u32> indices)
{
    f32 largest = 0.0f;
    for (usize i = 0; i + 2 < indices.size(); i += 3)
    {
        Aabb box;
        for (usize corner = 0; corner < 3; ++corner)
        {
            box.expand(mesh.vertices[indices[i + corner]].position);
        }
        const Vec3 extent = box.max - box.min;
        largest = std::max({largest, extent.x, extent.y, extent.z});
    }
    return largest;
}

// A wall of @p columns x @p rows stones without backs, laid with joints between them: each stone is a rounded
// box, open at z = 0, with its own vertices. Every quad has vertices of its own when @p faceted.
MeshData stoneWall(u32 columns, u32 rows, bool faceted)
{
    constexpr u32 kSteps = 6;
    MeshData mesh;
    for (u32 stone = 0; stone < columns * rows; ++stone)
    {
        const Vec3 corner(static_cast<f32>(stone % columns) * 0.5f, static_cast<f32>(stone / columns) * 0.3f,
                          0.0f);
        const auto vertexAt = [&](u32 column, u32 row) {
            const Vec2 at(static_cast<f32>(column) / kSteps, static_cast<f32>(row) / kSteps);
            const Vec2 fromMiddle = (at - Vec2(0.5f)) * 2.0f;
            const f32 edge = std::max(std::abs(fromMiddle.x), std::abs(fromMiddle.y));
            const f32 bump = 0.004f * std::sin(static_cast<f32>(7 * column + 5 * row + 3 * stone));
            Vertex vertex;
            vertex.position = corner + Vec3(at.x * 0.47f, at.y * 0.27f,
                                            edge > 0.99f ? 0.0f : 0.1f * (1.0f - edge * edge) + 0.05f + bump);
            vertex.normal = glm::normalize(Vec3(fromMiddle * edge, 1.0f));
            vertex.uv = Vec2(vertex.position);
            return vertex;
        };
        const u32 base = static_cast<u32>(mesh.vertices.size());
        for (u32 row = 0; !faceted && row <= kSteps; ++row)
        {
            for (u32 column = 0; column <= kSteps; ++column)
            {
                mesh.vertices.push_back(vertexAt(column, row));
            }
        }
        for (u32 row = 0; row < kSteps; ++row)
        {
            for (u32 column = 0; column < kSteps; ++column)
            {
                u32 a = base + row * (kSteps + 1) + column;
                u32 b = a + 1;
                u32 c = a + kSteps + 2;
                u32 d = a + kSteps + 1;
                if (faceted)
                {
                    a = static_cast<u32>(mesh.vertices.size());
                    b = a + 1;
                    c = a + 2;
                    d = a + 3;
                    std::array<Vertex, 4> quad{vertexAt(column, row), vertexAt(column + 1, row),
                                               vertexAt(column + 1, row + 1), vertexAt(column, row + 1)};
                    const Vec3 normal = glm::normalize(
                        glm::cross(quad[1].position - quad[0].position, quad[3].position - quad[0].position));
                    for (Vertex& vertex : quad)
                    {
                        vertex.normal = normal;
                        mesh.vertices.push_back(vertex);
                    }
                }
                mesh.indices.insert(mesh.indices.end(), {a, b, c, a, c, d});
            }
        }
    }
    Submesh submesh;
    submesh.indexCount = static_cast<u32>(mesh.indices.size());
    mesh.submeshes = {submesh};
    mesh.computeBounds();
    return mesh;
}

using Place = std::tuple<f32, f32, f32>;
using Side = std::pair<Place, Place>;

Place placeOf(const MeshData& mesh, u32 index, Vec3 offset = Vec3(0.0f))
{
    const Vec3 p = mesh.vertices[index].position + offset;
    return {p.x, p.y, p.z};
}

// The open sides of the triangles of @p indices (no triangle runs back along them) on the plane x = @p x.
std::vector<Side> openSidesAt(const MeshData& mesh, std::span<const u32> indices, f32 x)
{
    std::map<Side, u32> sides;
    for (usize i = 0; i < indices.size(); ++i)
    {
        const u32 next = indices[i % 3 == 2 ? i - 2 : i + 1];
        ++sides[{placeOf(mesh, indices[i]), placeOf(mesh, next)}];
    }
    std::vector<Side> open;
    for (const auto& [side, count] : sides)
    {
        if (!sides.contains({side.second, side.first}) && std::get<0>(side.first) == x &&
            std::get<0>(side.second) == x)
        {
            open.push_back(side);
        }
    }
    return open;
}

// Cuts @p mesh along the triangles left and right of @p x into two meshes.
std::array<MeshData, 2> cutAt(const MeshData& mesh, f32 x)
{
    std::array<MeshData, 2> halves;
    for (MeshData& half : halves)
    {
        half.vertices = mesh.vertices;
    }
    for (usize i = 0; i + 2 < mesh.indices.size(); i += 3)
    {
        f32 middle = 0.0f;
        for (usize corner = 0; corner < 3; ++corner)
        {
            middle += mesh.vertices[mesh.indices[i + corner]].position.x / 3.0f;
        }
        MeshData& half = halves.at(middle < x ? 0 : 1);
        half.indices.insert(half.indices.end(), mesh.indices.begin() + static_cast<std::ptrdiff_t>(i),
                            mesh.indices.begin() + static_cast<std::ptrdiff_t>(i) + 3);
    }
    for (MeshData& half : halves)
    {
        Submesh submesh;
        submesh.indexCount = static_cast<u32>(half.indices.size());
        half.submeshes = {submesh};
        half.computeBounds();
    }
    return halves;
}

} // namespace

TEST_CASE("generateLods adds coarser levels with fewer triangles and growing errors")
{
    MeshData mesh = makeSphere(1.0f, 64, 32);
    const usize fullIndices = mesh.indices.size();
    generateLods(mesh);
    const Submesh& submesh = mesh.submeshes[0];
    REQUIRE(submesh.lodCount == kMaxSubmeshLods);
    u32 previousCount = submesh.indexCount;
    f32 previousError = 0.0f;
    for (u32 level = 1; level <= submesh.lodCount; ++level)
    {
        const SubmeshLod range = submesh.level(level);
        CHECK(range.indexCount > 0);
        CHECK(range.indexCount % 3 == 0);
        CHECK(range.indexCount < previousCount);
        CHECK(range.indexCount <= previousCount * 6 / 10 + 3); // about half of the previous level
        CHECK(range.error >= previousError);
        CHECK(range.error <= 0.05f * 2.0f); // MeshLodSettings::maxError of the sphere's size (2)
        CHECK(range.indexOffset >= fullIndices);
        for (const u32 index : levelIndices(mesh, submesh, level))
        {
            CHECK(index < mesh.vertices.size());
        }
        previousCount = range.indexCount;
        previousError = range.error;
    }
    CHECK(submesh.level(0).indexCount == submesh.indexCount);
    CHECK(submesh.level(99).indexOffset == submesh.lods[submesh.lodCount - 1].indexOffset); // clamped
}

TEST_CASE("generateLods is deterministic and replaces earlier levels")
{
    MeshData a = makeSphere(1.0f, 48, 24);
    MeshData b = a;
    generateLods(a);
    generateLods(b);
    CHECK(a.indices == b.indices);
    REQUIRE(a.submeshes[0].lodCount == b.submeshes[0].lodCount);

    const usize size = a.indices.size();
    generateLods(a); // regenerating does not grow the index buffer
    CHECK(a.indices.size() == size);
    CHECK(a.indices == b.indices);
}

TEST_CASE("generateLods follows its settings")
{
    MeshData none = makeSphere(1.0f, 64, 32);
    const usize indices = none.indices.size();
    generateLods(none, MeshLodSettings{.levels = 0});
    CHECK(none.submeshes[0].lodCount == 0);
    CHECK(none.indices.size() == indices);

    MeshData one = makeSphere(1.0f, 64, 32);
    generateLods(one, MeshLodSettings{.levels = 1, .reduction = 0.25f});
    REQUIRE(one.submeshes[0].lodCount == 1);
    CHECK(one.submeshes[0].lods[0].indexCount <= one.submeshes[0].indexCount * 3 / 10);

    // A tight error limit stops simplification early.
    MeshData strict = makeSphere(1.0f, 64, 32);
    generateLods(strict, MeshLodSettings{.maxError = 1.0e-6f});
    CHECK(strict.submeshes[0].lodCount == 0);
}

TEST_CASE("generateLods skips small and unsimplifiable submeshes")
{
    MeshData cube = makeCube(); // 12 triangles: below MeshLodSettings::minTriangles
    generateLods(cube);
    CHECK(cube.submeshes[0].lodCount == 0);

    MeshData plane = makePlane(1.0f, 1); // 2 triangles even with no minimum: no smaller level exists
    generateLods(plane, MeshLodSettings{.minTriangles = 0});
    CHECK(plane.submeshes[0].lodCount == 0);

    MeshData empty;
    generateLods(empty);
    CHECK(empty.indices.empty());
}

TEST_CASE("generateLods simplifies every submesh within its own triangles")
{
    MeshData mesh = twoMaterialSphere();
    generateLods(mesh);
    REQUIRE(mesh.submeshes.size() == 2);
    for (const Submesh& submesh : mesh.submeshes)
    {
        REQUIRE(submesh.lodCount > 0);
        const std::span<const u32> full = levelIndices(mesh, submesh, 0);
        for (u32 level = 1; level <= submesh.lodCount; ++level)
        {
            // Simplification only removes vertices: each level uses vertices of its own submesh.
            for (const u32 index : levelIndices(mesh, submesh, level))
            {
                CHECK(std::find(full.begin(), full.end(), index) != full.end());
            }
        }
    }
}

TEST_CASE("generateLods thins foliage cards and enlarges the cards it keeps")
{
    MeshData mesh = cardFoliage(2000);
    const usize fullVertices = mesh.vertices.size();
    const std::vector<u32> fullIndices = mesh.indices;
    const Aabb fullBounds = mesh.bounds;
    generateLods(mesh, MeshLodSettings{.maxError = 0.5f});
    const Submesh& submesh = mesh.submeshes[0];
    REQUIRE(submesh.lodCount == kMaxSubmeshLods);

    u32 previousTriangles = submesh.indexCount / 3;
    f32 previousError = 0.0f;
    f32 previousCard = 0.2f;
    for (u32 level = 1; level <= submesh.lodCount; ++level)
    {
        CAPTURE(level);
        const SubmeshLod range = submesh.level(level);
        const u32 triangles = range.indexCount / 3;
        // About half of the previous level's cards (a hash decides), each still whole.
        CHECK(triangles % 2 == 0);
        CHECK(triangles > previousTriangles * 4 / 10);
        CHECK(triangles < previousTriangles * 6 / 10);
        CHECK(range.error > previousError);
        // The kept cards are new, enlarged vertices; the full-detail ones are untouched.
        const std::span<const u32> indices = levelIndices(mesh, submesh, level);
        CHECK(std::all_of(indices.begin(), indices.end(), [&](u32 index) { return index >= fullVertices; }));
        const f32 card = largestCard(mesh, indices);
        CHECK(card > previousCard * 1.1f);
        previousTriangles = triangles;
        previousError = range.error;
        previousCard = card;
    }
    // Cards grow by (fraction kept)^-0.3 overall, and the bounds include them.
    CHECK(previousCard == doctest::Approx(0.2f * std::pow(0.125f, -0.3f)).epsilon(0.1));
    CHECK(mesh.bounds.min.x <= fullBounds.min.x);
    CHECK(mesh.bounds.max.y >= fullBounds.max.y);
    CHECK(submesh.bounds.max.z >= fullBounds.max.z);
    // The full detail is unchanged, and collisions still see only it.
    CHECK(std::equal(fullIndices.begin(), fullIndices.end(), mesh.indices.begin()));
    CHECK(fullDetailIndices(mesh).size() == fullIndices.size());

    // Deterministic.
    MeshData again = cardFoliage(2000);
    generateLods(again, MeshLodSettings{.maxError = 0.5f});
    CHECK(again.indices == mesh.indices);
    CHECK(again.vertices.size() == mesh.vertices.size());

    // clearLods drops the appended cards too.
    clearLods(mesh);
    CHECK(mesh.vertices.size() == fullVertices);
    CHECK(mesh.indices == fullIndices);
}

TEST_CASE("card thinning stops at the error limit and skips meshes that are not foliage")
{
    // At 3% of the 10 unit size, the third level's gaps (0.2 * (sqrt(8) - 1) = 0.37) are too large.
    MeshData limited = cardFoliage(2000);
    generateLods(limited, MeshLodSettings{.maxError = 0.03f});
    CHECK(limited.submeshes[0].lodCount == 2);
    CHECK(limited.submeshes[0].level(2).error <= 0.31f);

    // Too few cards to thin.
    MeshData few = cardFoliage(10);
    generateLods(few, MeshLodSettings{.maxError = 0.5f, .minTriangles = 0});
    CHECK(few.submeshes[0].lodCount == 0);
    CHECK(few.vertices.size() == 40);

    // Large separate parts are not cards: a sphere copied 20 times cannot be thinned, only simplified.
    MeshData sphere = makeSphere(1.0f, 64, 32);
    MeshData spheres;
    for (u32 copy = 0; copy < 20; ++copy)
    {
        const u32 base = static_cast<u32>(spheres.vertices.size());
        for (Vertex vertex : sphere.vertices)
        {
            vertex.position.x += 3.0f * static_cast<f32>(copy);
            spheres.vertices.push_back(vertex);
        }
        for (const u32 index : sphere.indices)
        {
            spheres.indices.push_back(base + index);
        }
    }
    Submesh all;
    all.indexCount = static_cast<u32>(spheres.indices.size());
    spheres.submeshes = {all};
    spheres.computeBounds();
    const usize vertices = spheres.vertices.size();
    generateLods(spheres);
    CHECK(spheres.submeshes[0].lodCount == kMaxSubmeshLods);
    CHECK(spheres.vertices.size() == vertices);
}

TEST_CASE("assembly levels keep every stone of a wall, also when its faces share no vertices")
{
    for (const bool faceted : {false, true})
    {
        CAPTURE(faceted);
        MeshData wall = stoneWall(12, 8, faceted);
        const Aabb bounds = wall.bounds;
        const usize vertices = wall.vertices.size();
        generateLods(wall, MeshLodSettings{.mode = MeshLodMode::Assembly});
        const Submesh& submesh = wall.submeshes[0];
        REQUIRE(submesh.lodCount == kMaxSubmeshLods);
        CHECK(wall.vertices.size() == vertices);
        // Errors are those of the stones, not of the wall.
        CHECK(submesh.level(1).error < 0.02f);
        for (u32 level = 1; level <= 2; ++level)
        {
            CAPTURE(level);
            std::array<Aabb, 96> stones;
            for (const u32 index : levelIndices(wall, submesh, level))
            {
                const Vec3 p = wall.vertices[index].position;
                const u32 stone = static_cast<u32>(p.y / 0.3f) * 12 + static_cast<u32>(p.x / 0.5f);
                stones.at(stone).expand(p);
            }
            for (const Aabb& stone : stones)
            {
                const Vec3 extent = stone.max - stone.min;
                CHECK(extent.x > 0.38f);
                CHECK(extent.y > 0.2f);
            }
        }
        CHECK(submesh.bounds.min == bounds.min);
        CHECK(submesh.bounds.max == bounds.max);
    }
    // The general mode takes the faces for cards and drops half of them, or keeps the borders of the stones.
    MeshData general = stoneWall(12, 8, true);
    generateLods(general);
    MeshData assembly = stoneWall(12, 8, true);
    generateLods(assembly, MeshLodSettings{.mode = MeshLodMode::Assembly});
    CHECK(general.vertices.size() > assembly.vertices.size());
}

TEST_CASE("a wall cut into meshes stays closed whatever levels its pieces draw")
{
    const MeshData wall = stoneWall(12, 4, false);
    // Through the middle of the sixth stones, along vertices.
    const f32 cut = wall.vertices[5 * 49 + 3].position.x;
    std::array<MeshData, 2> halves = cutAt(wall, cut);
    const std::vector<Side> sides = openSidesAt(halves[0], halves[0].indices, cut);
    REQUIRE(sides.size() == 4 * 6);

    // The second piece has its own origin, as exporters like it.
    const Vec3 origin(cut, 0.7f, 0.1f);
    ModelData model;
    for (Vertex& vertex : halves[1].vertices)
    {
        vertex.position -= origin;
    }
    halves[1].computeBounds();
    model.meshes = {halves[0], halves[1]};
    model.nodes.resize(2);
    model.nodes[0].mesh = 0;
    model.nodes[1].mesh = 1;
    model.nodes[1].localMatrix = glm::translate(Mat4(1.0f), origin);
    generateLods(model, MeshLodSettings{.mode = MeshLodMode::Assembly});
    for (u32 half = 0; half < 2; ++half)
    {
        CAPTURE(half);
        const MeshData& mesh = model.meshes[half];
        REQUIRE(mesh.submeshes[0].lodCount == kMaxSubmeshLods);
        const f32 at = half == 0 ? cut : cut - origin.x;
        for (u32 level = 0; level <= kMaxSubmeshLods; ++level)
        {
            CHECK(openSidesAt(mesh, levelIndices(mesh, mesh.submeshes[0], level), at).size() == sides.size());
        }
    }
    // Two submeshes of one mesh join in the same way.
    MeshData both = wall;
    both.indices = halves[0].indices;
    both.indices.insert(both.indices.end(), halves[1].indices.begin(), halves[1].indices.end());
    both.submeshes = {halves[0].submeshes[0], halves[1].submeshes[0]};
    both.submeshes[1].indexOffset = both.submeshes[0].indexCount;
    both.computeBounds();
    generateLods(both, MeshLodSettings{.mode = MeshLodMode::Assembly});
    for (const Submesh& submesh : both.submeshes)
    {
        REQUIRE(submesh.lodCount == kMaxSubmeshLods);
        CHECK(openSidesAt(both, levelIndices(both, submesh, 3), cut).size() == sides.size());
    }
    // Alone, a piece has nothing to stay closed against.
    generateLods(halves[0], MeshLodSettings{.mode = MeshLodMode::Assembly});
    CHECK(openSidesAt(halves[0], levelIndices(halves[0], halves[0].submeshes[0], 3), cut).size() <
          sides.size());
}

TEST_CASE("assembly levels keep texture seams and are deterministic")
{
    MeshData wall = stoneWall(6, 4, true);
    // Every quad has its own place in the texture, so no edge between two may disappear.
    for (usize v = 0; v < wall.vertices.size(); ++v)
    {
        wall.vertices[v].uv += Vec2(static_cast<f32>(v / 4), 0.0f);
    }
    MeshData again = wall;
    MeshData smooth = stoneWall(6, 4, true);
    const MeshLodSettings settings{.mode = MeshLodMode::Assembly};
    generateLods(wall, settings);
    generateLods(again, settings);
    generateLods(smooth, settings);
    CHECK(wall.indices == again.indices);
    CHECK(smooth.submeshes[0].lodCount > wall.submeshes[0].lodCount);

    // A wall far from the model's origin and one without colours or triangles are fine too.
    MeshData empty;
    generateLods(empty, settings);
    CHECK(empty.indices.empty());
    MeshData colored = stoneWall(6, 4, false);
    colored.colors.assign(colored.vertices.size(), 0xFF808080u);
    generateLods(colored, settings);
    CHECK(colored.submeshes[0].lodCount == kMaxSubmeshLods);
    CHECK(colored.colors.size() == colored.vertices.size());
}

TEST_CASE("generateLods never thins closed solids with hard edges")
{
    // Boxes, whose faces share no vertices: 24 vertices and 12 triangles each.
    const MeshData cube = makeCube();
    MeshData boxes;
    for (u32 copy = 0; copy < 40; ++copy)
    {
        const u32 base = static_cast<u32>(boxes.vertices.size());
        for (Vertex vertex : cube.vertices)
        {
            vertex.position =
                vertex.position * 0.2f + Vec3(static_cast<f32>(copy % 8), static_cast<f32>(copy / 8), 0.0f);
            boxes.vertices.push_back(vertex);
        }
        for (const u32 index : cube.indices)
        {
            boxes.indices.push_back(base + index);
        }
    }
    Submesh all;
    all.indexCount = static_cast<u32>(boxes.indices.size());
    boxes.submeshes = {all};
    boxes.computeBounds();
    const usize vertices = boxes.vertices.size();
    generateLods(boxes, MeshLodSettings{.maxError = 0.5f});
    CHECK(boxes.submeshes[0].lodCount == 0);
    CHECK(boxes.vertices.size() == vertices);

    // Cards with a back side are closed as well, but hold no volume: they are still thinned.
    MeshData cards = cardFoliage(2000);
    const usize front = cards.indices.size();
    for (usize i = 0; i < front; i += 3)
    {
        cards.indices.insert(cards.indices.end(),
                             {cards.indices[i], cards.indices[i + 2], cards.indices[i + 1]});
    }
    cards.submeshes[0].indexCount = static_cast<u32>(cards.indices.size());
    generateLods(cards, MeshLodSettings{.maxError = 0.5f});
    CHECK(cards.submeshes[0].lodCount == kMaxSubmeshLods);
}

TEST_CASE("clearLods removes the levels and their indices")
{
    MeshData mesh = makeSphere(1.0f, 64, 32);
    const std::vector<u32> original = mesh.indices;
    generateLods(mesh);
    REQUIRE(mesh.indices.size() > original.size());
    clearLods(mesh);
    CHECK(mesh.submeshes[0].lodCount == 0);
    CHECK(mesh.indices == original);
}

TEST_CASE("skinned meshes keep their skin stream parallel to the vertices through levels of detail")
{
    MeshData foliage = cardFoliage(2000);
    foliage.skin.assign(foliage.vertices.size(), SkinVertex{{0, 0, 0, 0}, {65535, 0, 0, 0}});
    foliage.jointBounds = {foliage.bounds};
    foliage.skeleton = 0;
    const usize vertices = foliage.vertices.size();
    generateLods(foliage);
    CHECK(foliage.vertices.size() == vertices); // skinned cards are not thinned
    CHECK(foliage.skin.size() == vertices);

    MeshData sphere = makeSphere(1.0f, 64, 32);
    sphere.skin.assign(sphere.vertices.size(), SkinVertex{{0, 0, 0, 0}, {65535, 0, 0, 0}});
    generateLods(sphere);
    REQUIRE(sphere.submeshes[0].lodCount > 0);
    CHECK(sphere.skin.size() == sphere.vertices.size());
    clearLods(sphere);
    CHECK(sphere.skin.size() == sphere.vertices.size());
}

TEST_CASE("fullDetailIndices leaves out the levels of detail")
{
    MeshData mesh = makeSphere(1.0f, 64, 32);
    const std::vector<u32> original = mesh.indices;
    CHECK(fullDetailIndices(mesh).size() == original.size()); // no levels: everything
    generateLods(mesh);
    const std::span<const u32> full = fullDetailIndices(mesh);
    CHECK(std::vector<u32>(full.begin(), full.end()) == original);
    CHECK(fullDetailIndices(MeshData{}).empty());
}

TEST_CASE("selectLod picks the coarsest level within the pixel error")
{
    Submesh submesh;
    submesh.indexCount = 300;
    submesh.lodCount = 3;
    submesh.lods[0] = SubmeshLod{300, 150, 0.01f};
    submesh.lods[1] = SubmeshLod{450, 75, 0.02f};
    submesh.lods[2] = SubmeshLod{525, 36, 0.08f};

    CHECK(selectLod(submesh, 1000.0f, 1.0f) == 0); // 0.01 * 1000 = 10 px
    CHECK(selectLod(submesh, 100.0f, 1.0f) == 1);  // 1 px, 2 px, 8 px
    CHECK(selectLod(submesh, 50.0f, 1.0f) == 2);   // 0.5 px, 1 px, 4 px
    CHECK(selectLod(submesh, 10.0f, 1.0f) == 3);
    CHECK(selectLod(submesh, 10.0f, 0.0f) == 0); // 0 turns levels of detail off
    CHECK(selectLod(submesh, 10.0f, -1.0f) == 0);
    CHECK(selectLod(Submesh{}, 0.0f, 1.0f) == 0);
}

TEST_CASE("levels of detail survive serialization and bad ranges are rejected")
{
    ModelData model;
    model.meshes.push_back(makeSphere(1.0f, 64, 32));
    generateLods(model.meshes[0]);
    const std::optional<ModelData> read = deserializeModel(serializeModel(model));
    REQUIRE(read.has_value());
    const Submesh& original = model.meshes[0].submeshes[0];
    const Submesh& copy = read->meshes[0].submeshes[0];
    REQUIRE(copy.lodCount == original.lodCount);
    for (u32 level = 0; level < original.lodCount; ++level)
    {
        CHECK(copy.lods[level].indexOffset == original.lods[level].indexOffset);
        CHECK(copy.lods[level].indexCount == original.lods[level].indexCount);
        CHECK(copy.lods[level].error == original.lods[level].error);
    }
    CHECK(read->meshes[0].indices == model.meshes[0].indices);

    const auto rejects = [&](auto change) {
        ModelData broken = model;
        change(broken.meshes[0].submeshes[0]);
        return !deserializeModel(serializeModel(broken)).has_value();
    };
    CHECK(rejects([](Submesh& s) { s.lodCount = kMaxSubmeshLods + 1; }));
    CHECK(rejects([](Submesh& s) { s.lods[0].indexCount = 0; }));
    CHECK(rejects([](Submesh& s) { s.lods[0].indexCount = 4; }));
    CHECK(rejects(
        [&](Submesh& s) { s.lods[1].indexOffset = static_cast<u32>(model.meshes[0].indices.size()); }));
    CHECK(rejects([](Submesh& s) { s.lods[2].error = -1.0f; }));
}

TEST_CASE("imported models get levels of detail as their import settings say")
{
    test::AssetProject project;
    test::writeSphereGltf(project.files, "game:/sphere.gltf");
    const auto lodCount = [&]() -> u32 {
        AssetDatabase database(project.files, "");
        const std::optional<ModelData> model = database.loadModel("game:/sphere.gltf");
        REQUIRE(model.has_value());
        REQUIRE(model->meshes.size() == 1);
        return model->meshes[0].submeshes[0].lodCount;
    };
    CHECK(lodCount() == ModelImportSettings{}.lodCount);

    REQUIRE(
        project.files.writeText("game:/sphere.gltf.import.json",
                                R"({"format": "illusion.import", "version": 1, "model": {"lodCount": 1}})") ==
        FileError::None);
    CHECK(lodCount() == 1);

    REQUIRE(
        project.files.writeText("game:/sphere.gltf.import.json",
                                R"({"format": "illusion.import", "version": 1, "model": {"lodCount": 0}})") ==
        FileError::None);
    CHECK(lodCount() == 0);
}

TEST_CASE("levels of detail keep vertex colours parallel to the vertices")
{
    MeshData sphere = makeSphere(1.0f, 48, 24);
    sphere.colors.assign(sphere.vertices.size(), 0xFF00FF00u);
    generateLods(sphere);
    CHECK(sphere.colors.size() == sphere.vertices.size());

    // Thinned foliage cards copy the colour of the vertex they enlarge.
    MeshData foliage = cardFoliage(2000);
    for (usize v = 0; v < foliage.vertices.size(); ++v)
    {
        foliage.colors.push_back(static_cast<u32>(v));
    }
    const usize fullVertices = foliage.vertices.size();
    generateLods(foliage, MeshLodSettings{.maxError = 0.5f});
    REQUIRE(foliage.colors.size() == foliage.vertices.size());
    REQUIRE(foliage.vertices.size() > fullVertices);
    CHECK(foliage.colors[fullVertices] < fullVertices);

    clearLods(foliage);
    CHECK(foliage.vertices.size() == fullVertices);
    CHECK(foliage.colors.size() == fullVertices);
}
