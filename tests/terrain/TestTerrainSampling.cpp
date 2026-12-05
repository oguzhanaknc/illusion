// Heights and normals of terrain tiles on the CPU (docs/adr/0074-terrain.md): the triangles of the height
// field collider, smooth sample normals and the texels of the renderer's height texture.

#include <illusion/terrain/TerrainComponents.hpp>
#include <illusion/terrain/TerrainSampling.hpp>

#include <doctest/doctest.h>

#include <cmath>
#include <vector>

using namespace illusion;

namespace
{

// A tile of 33 samples whose heights are `a x + b z + c` in sample units.
TerrainTileData plane(f32 a, f32 b, f32 c)
{
    std::vector<f32> heights(33u * 33u);
    for (u32 z = 0; z < 33; ++z)
    {
        for (u32 x = 0; x < 33; ++x)
        {
            heights[z * 33u + x] = a * static_cast<f32>(x) + b * static_cast<f32>(z) + c;
        }
    }
    return makeTerrainTileData(33, heights);
}

} // namespace

TEST_CASE("terrain heights interpolate the triangles split from (x, z) to (x + 1, z + 1)")
{
    CHECK(terrainSampleSpacing(256.0f, 257) == 1.0f);
    CHECK(terrainSampleSpacing(64.0f, 33) == 2.0f);
    CHECK(terrainSampleSpacing(64.0f, 34) == 0.0f);

    // One raised sample at (1, 0): only the triangle (0, 0), (1, 0), (1, 1) of the first quad leans on it.
    std::vector<f32> heights(33u * 33u, 0.0f);
    heights[1] = 1.0f;
    const TerrainTileData bump = makeTerrainTileData(33, heights);
    REQUIRE(isValidTerrainData(bump));
    CHECK(*terrainHeightAt(bump, 32.0f, 0.75f, 0.25f) == doctest::Approx(0.5f));
    CHECK(*terrainHeightAt(bump, 32.0f, 0.25f, 0.75f) == doctest::Approx(0.0f));
    CHECK(*terrainHeightAt(bump, 32.0f, 1.0f, 0.0f) == doctest::Approx(1.0f));
    CHECK(*terrainNormalAt(bump, 32.0f, 0.25f, 0.75f) == Vec3(0.0f, 1.0f, 0.0f));
    CHECK(terrainNormalAt(bump, 32.0f, 0.75f, 0.25f)->x < 0.0f);

    // A plane is reproduced exactly (up to quantisation), at the far edge too.
    const TerrainTileData slope = plane(0.5f, -0.25f, 3.0f);
    for (const auto& [x, z] : {std::pair{0.0f, 0.0f}, std::pair{10.3f, 20.7f}, std::pair{32.0f, 32.0f}})
    {
        CHECK(*terrainHeightAt(slope, 32.0f, x, z) ==
              doctest::Approx(0.5f * x - 0.25f * z + 3.0f).epsilon(1e-4));
        const Vec3 normal = *terrainNormalAt(slope, 32.0f, x, z);
        const Vec3 expected = glm::normalize(Vec3(-0.5f, 1.0f, 0.25f));
        CHECK(glm::length(normal - expected) < 1e-3f);
    }
    // Twice the tile size halves the slope.
    CHECK(*terrainHeightAt(slope, 64.0f, 20.0f, 0.0f) == doctest::Approx(0.5f * 10.0f + 3.0f).epsilon(1e-4));

    CHECK_FALSE(terrainHeightAt(slope, 32.0f, -0.1f, 1.0f).has_value());
    CHECK_FALSE(terrainHeightAt(slope, 32.0f, 1.0f, 32.5f).has_value());
    CHECK_FALSE(terrainHeightAt(slope, 32.0f, std::nanf(""), 1.0f).has_value());
    CHECK_FALSE(terrainNormalAt(slope, 0.0f, 0.0f, 0.0f).has_value());
    CHECK_FALSE(terrainHeightAt(TerrainTileData{}, 32.0f, 1.0f, 1.0f).has_value());
}

TEST_CASE("terrain sample normals and height texels follow the heights")
{
    const TerrainTileData slope = plane(0.5f, -0.25f, 3.0f);
    const Vec3 expected = glm::normalize(Vec3(-0.5f, 1.0f, 0.25f));
    for (const auto& [x, z] : {std::pair{0u, 0u}, std::pair{16u, 7u}, std::pair{32u, 32u}})
    {
        CHECK(glm::length(terrainSampleNormal(slope, 1.0f, x, z) - expected) < 1e-3f);
    }

    const std::vector<std::byte> texels = makeTerrainHeightTexels(slope, 32.0f);
    REQUIRE(texels.size() == 33u * 33u * 4u);
    const auto texel = [&](u32 x, u32 z, u32 channel) {
        return std::to_integer<u32>(texels[(static_cast<usize>(z) * 33u + x) * 4u + channel]);
    };
    for (const auto& [x, z] : {std::pair{0u, 0u}, std::pair{5u, 9u}, std::pair{32u, 1u}})
    {
        const u32 height = slope.heights[z * 33u + x];
        CHECK(texel(x, z, 0) == height >> 8u);
        CHECK(texel(x, z, 1) == (height & 0xFFu));
        CHECK(std::abs(static_cast<f32>(texel(x, z, 2)) / 255.0f * 2.0f - 1.0f - expected.x) < 0.01f);
        CHECK(std::abs(static_cast<f32>(texel(x, z, 3)) / 255.0f * 2.0f - 1.0f - expected.z) < 0.01f);
    }
    CHECK(makeTerrainHeightTexels(TerrainTileData{}, 32.0f).empty());
    CHECK(makeTerrainHeightTexels(slope, 0.0f).empty());
}

TEST_CASE("terrain Components are reflected with a resolution validator")
{
    ComponentRegistry registry;
    registerTerrainComponents(registry);
    const TypeReflection* terrain = registry.reflection(registry.findByStableName("illusion.Terrain"));
    REQUIRE(terrain != nullptr);
    CHECK(registry.reflection(registry.findByStableName("illusion.TerrainTile")) != nullptr);
    const FieldInfo* resolution = terrain->field("resolution");
    REQUIRE(resolution != nullptr);
    REQUIRE(resolution->meta.validate != nullptr);
    const u32 good = 513;
    const u32 bad = 512;
    CHECK(resolution->meta.validate(&good).empty());
    CHECK_FALSE(resolution->meta.validate(&bad).empty());
}
