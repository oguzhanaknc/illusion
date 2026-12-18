// The `.terrain` tile container (docs/adr/0074-terrain.md): resolutions and node layout, quantisation, node
// bounds, round trips, every error on malformed bytes (also fuzzed) and the check in cookAssets().

#include "AssetTestProject.hpp"

#include <illusion/assets/AssetCooker.hpp>
#include <illusion/assets/TerrainData.hpp>
#include <illusion/core/Hash.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <limits>
#include <random>
#include <string>
#include <vector>

using namespace illusion;

namespace
{

constexpr usize kHeaderBytes = 24; // magic, version, resolution, height range

// Heights in metres of a tile of @p resolution samples: a gentle wave over a slope.
std::vector<f32> waveHeights(u32 resolution)
{
    std::vector<f32> heights(static_cast<usize>(resolution) * resolution);
    for (u32 z = 0; z < resolution; ++z)
    {
        for (u32 x = 0; x < resolution; ++x)
        {
            heights[static_cast<usize>(z) * resolution + x] =
                0.1f * static_cast<f32>(x) + 4.0f * std::sin(static_cast<f32>(z) * 0.2f) - 3.0f;
        }
    }
    return heights;
}

std::vector<std::byte> encoded(const TerrainTileData& data)
{
    Expected<std::vector<std::byte>, TerrainDataError> bytes = encodeTerrainData(data);
    REQUIRE(bytes);
    return std::move(*bytes);
}

// Rewrites the trailing checksum so that only the checks behind it can fail.
void reseal(std::vector<std::byte>& bytes)
{
    const u64 checksum = xxhash64(std::span<const std::byte>(bytes).first(bytes.size() - sizeof(u64)));
    std::memcpy(bytes.data() + bytes.size() - sizeof(u64), &checksum, sizeof(u64));
}

template <typename T>
void poke(std::vector<std::byte>& bytes, usize offset, T value)
{
    std::memcpy(bytes.data() + offset, &value, sizeof(T));
    reseal(bytes);
}

TerrainDataError decodeError(std::span<const std::byte> bytes)
{
    const Expected<TerrainTileData, TerrainDataError> data = decodeTerrainData(bytes);
    REQUIRE_FALSE(data);
    return data.error();
}

} // namespace

TEST_CASE("terrain resolutions are 2^k + 1 samples and give one level per halving down to the patch")
{
    CHECK_FALSE(isValidTerrainResolution(0));
    CHECK_FALSE(isValidTerrainResolution(17));
    CHECK_FALSE(isValidTerrainResolution(32));
    CHECK_FALSE(isValidTerrainResolution(256));
    CHECK_FALSE(isValidTerrainResolution(8193));
    CHECK(isValidTerrainResolution(kMinTerrainResolution));
    CHECK(isValidTerrainResolution(257));
    CHECK(isValidTerrainResolution(kMaxTerrainResolution));

    CHECK(terrainLodLevels(33) == 1);
    CHECK(terrainLodLevels(257) == 4);
    CHECK(terrainLodLevels(4097) == 8);
    CHECK(terrainLodLevels(100) == 0);

    CHECK(terrainNodesPerEdge(257, 0) == 8);
    CHECK(terrainNodesPerEdge(257, 3) == 1);
    CHECK(terrainNodeBoundsOffset(257, 0) == 0);
    CHECK(terrainNodeBoundsOffset(257, 1) == 64);
    CHECK(terrainNodeBoundsOffset(257, 2) == 80);
    CHECK(terrainNodeBoundsOffset(257, 3) == 84);
    CHECK(terrainNodeCount(257) == 85);
    CHECK(terrainNodeCount(33) == 1);
}

TEST_CASE("makeTerrainTileData quantises heights over their range and builds the node bounds")
{
    const std::vector<f32> heights = waveHeights(65);
    const TerrainTileData data = makeTerrainTileData(65, heights);
    REQUIRE(isValidTerrainData(data));
    CHECK(data.minHeight == doctest::Approx(-7.0f).epsilon(0.01));
    CHECK(data.maxHeight > data.minHeight);
    const f32 step = (data.maxHeight - data.minHeight) / 65535.0f;
    for (u32 z = 0; z < 65; z += 7)
    {
        for (u32 x = 0; x < 65; x += 5)
        {
            CHECK(std::abs(terrainSampleHeight(data, x, z) - heights[z * 65u + x]) <= step);
        }
    }
    REQUIRE(data.nodeBounds.size() == terrainNodeCount(65));
    // Every node covers its edge samples, and a parent bounds its children.
    for (u32 node = 0; node < 4; ++node)
    {
        const u32 nx = node & 1u;
        const u32 nz = node >> 1u;
        u16 minimum = 0xFFFFu;
        u16 maximum = 0;
        for (u32 z = nz * 32u; z <= nz * 32u + 32u; ++z)
        {
            for (u32 x = nx * 32u; x <= nx * 32u + 32u; ++x)
            {
                minimum = std::min(minimum, data.heights[z * 65u + x]);
                maximum = std::max(maximum, data.heights[z * 65u + x]);
            }
        }
        CHECK(data.nodeBounds[node] == TerrainNodeBounds{minimum, maximum});
    }
    CHECK(data.nodeBounds[4].minimum == 0);
    CHECK(data.nodeBounds[4].maximum == 65535);

    // A flat tile has an empty range: every sample is 0.
    const std::vector<f32> flat(33u * 33u, 2.5f);
    const TerrainTileData level = makeTerrainTileData(33, flat);
    REQUIRE(isValidTerrainData(level));
    CHECK(terrainSampleHeight(level, 16, 16) == 2.5f);

    // Over a given range, heights beyond it are clamped and equal heights give equal samples in any tile.
    const TerrainTileData ranged = makeTerrainTileData(65, heights, -10.0f, 10.0f);
    REQUIRE(isValidTerrainData(ranged));
    CHECK(ranged.minHeight == -10.0f);
    CHECK(ranged.maxHeight == 10.0f);
    CHECK(std::abs(terrainSampleHeight(ranged, 7, 9) - heights[9u * 65u + 7u]) <= 20.0f / 65535.0f);
    std::vector<f32> other(65u * 65u, 50.0f);
    other[3] = heights[9u * 65u + 7u];
    const TerrainTileData neighbour = makeTerrainTileData(65, other, -10.0f, 10.0f);
    CHECK(neighbour.heights[3] == ranged.heights[9u * 65u + 7u]);
    CHECK(neighbour.heights[0] == 65535);
    CHECK(makeTerrainTileData(65, heights, 1.0f, 0.0f).resolution == 0);
    CHECK(makeTerrainTileData(65, heights, 0.0f, std::numeric_limits<f32>::infinity()).resolution == 0);

    CHECK(makeTerrainTileData(64, std::vector<f32>(64u * 64u)).resolution == 0);
    CHECK(makeTerrainTileData(33, std::vector<f32>(10)).resolution == 0);
    std::vector<f32> broken(33u * 33u, 0.0f);
    broken[100] = std::numeric_limits<f32>::quiet_NaN();
    CHECK(makeTerrainTileData(33, broken).resolution == 0);
}

TEST_CASE("terrain data round-trips through its file")
{
    const TerrainTileData data = makeTerrainTileData(129, waveHeights(129));
    const std::vector<std::byte> bytes = encoded(data);
    CHECK(bytes.size() ==
          kHeaderBytes + 8u + 129u * 129u * 2u + 2u + sizeof(u64)); // the chunk is padded to 4
    const Expected<TerrainTileData, TerrainDataError> decoded = decodeTerrainData(bytes);
    REQUIRE(decoded);
    CHECK(decoded->resolution == data.resolution);
    CHECK(decoded->minHeight == data.minHeight);
    CHECK(decoded->maxHeight == data.maxHeight);
    CHECK(decoded->heights == data.heights);
    CHECK(decoded->nodeBounds == data.nodeBounds);
    CHECK(encoded(*decoded) == bytes);
}

TEST_CASE("encodeTerrainData rejects inconsistent data")
{
    TerrainTileData data = makeTerrainTileData(33, waveHeights(33));
    TerrainTileData shortHeights = data;
    shortHeights.heights.pop_back();
    CHECK(encodeTerrainData(shortHeights).error() == TerrainDataError::Invalid);
    TerrainTileData inverted = data;
    inverted.maxHeight = inverted.minHeight - 1.0f;
    CHECK(encodeTerrainData(inverted).error() == TerrainDataError::Invalid);
    TerrainTileData infinite = data;
    infinite.maxHeight = std::numeric_limits<f32>::infinity();
    CHECK(encodeTerrainData(infinite).error() == TerrainDataError::Invalid);
    CHECK(encodeTerrainData(TerrainTileData{}).error() == TerrainDataError::Invalid);
}

TEST_CASE("decodeTerrainData names what is wrong with malformed bytes")
{
    const std::vector<std::byte> good = encoded(makeTerrainTileData(33, waveHeights(33)));
    CHECK(decodeError({}) == TerrainDataError::NotTerrain);
    CHECK(decodeError(std::span(good).first(4)) == TerrainDataError::NotTerrain);
    CHECK(decodeError(std::span(good).first(10)) == TerrainDataError::Truncated);
    CHECK(decodeError(std::span(good).first(kHeaderBytes)) == TerrainDataError::Truncated);

    std::vector<std::byte> version = good;
    poke(version, 8, kTerrainDataFormatVersion + 1u);
    CHECK(decodeError(version) == TerrainDataError::Version);

    std::vector<std::byte> flipped = good;
    flipped[kHeaderBytes + 20] ^= std::byte{1};
    CHECK(decodeError(flipped) == TerrainDataError::Checksum);

    std::vector<std::byte> resolution = good;
    poke(resolution, 12, 32u);
    CHECK(decodeError(resolution) == TerrainDataError::Invalid);

    std::vector<std::byte> range = good;
    poke(range, 16, 10.0f);
    poke(range, 20, 5.0f);
    CHECK(decodeError(range) == TerrainDataError::Invalid);

    std::vector<std::byte> chunkSize = good;
    poke(chunkSize, kHeaderBytes + 4, 12u);
    CHECK(decodeError(chunkSize) == TerrainDataError::Invalid);

    std::vector<std::byte> overrun = good;
    poke(overrun, kHeaderBytes + 4, 0x10000000u);
    CHECK(decodeError(overrun) == TerrainDataError::Truncated);

    // Without the height chunk (renamed to an unknown one, which is skipped).
    std::vector<std::byte> unknown = good;
    std::memcpy(unknown.data() + kHeaderBytes, "XTRA", 4);
    reseal(unknown);
    CHECK(decodeError(unknown) == TerrainDataError::Invalid);

    // An unknown chunk before the heights is skipped; a second height chunk is not accepted.
    std::vector<std::byte> extra(good.begin(), good.begin() + kHeaderBytes);
    for (const char c : {'X', 'T', 'R', 'A', '\x03', '\0', '\0', '\0', 'a', 'b', 'c', '\0'})
    {
        extra.push_back(static_cast<std::byte>(c));
    }
    extra.insert(extra.end(), good.begin() + kHeaderBytes, good.end());
    reseal(extra);
    REQUIRE(decodeTerrainData(extra).hasValue());
    std::vector<std::byte> twice(good.begin(), good.end() - sizeof(u64));
    twice.insert(twice.end(), good.begin() + kHeaderBytes, good.end());
    reseal(twice);
    CHECK(decodeError(twice) == TerrainDataError::Invalid);

    CHECK(terrainDataErrorName(TerrainDataError::Checksum) == "Checksum");
    CHECK(terrainDataErrorName(TerrainDataError::NotTerrain) == "NotTerrain");
}

TEST_CASE("decodeTerrainData survives random corruption and accepts only consistent data")
{
    const std::vector<std::byte> good = encoded(makeTerrainTileData(33, waveHeights(33)));
    std::mt19937 random(0x7e44a1u);
    for (int round = 0; round < 3000; ++round)
    {
        std::vector<std::byte> bytes = good;
        const auto edits = 1 + random() % 4;
        for (u32 edit = 0; edit < edits && !bytes.empty(); ++edit)
        {
            switch (random() % 3)
            {
            case 0:
                bytes[random() % bytes.size()] = static_cast<std::byte>(random());
                break;
            case 1:
                bytes.resize(random() % (bytes.size() + 1));
                break;
            default:
                bytes.insert(bytes.begin() + static_cast<std::ptrdiff_t>(random() % (bytes.size() + 1)),
                             static_cast<std::byte>(random()));
                break;
            }
        }
        if (round % 2 == 0 && bytes.size() >= sizeof(u64))
        {
            reseal(bytes);
        }
        const Expected<TerrainTileData, TerrainDataError> data = decodeTerrainData(bytes);
        if (data)
        {
            CHECK(isValidTerrainData(*data));
            CHECK(data->nodeBounds.size() == terrainNodeCount(data->resolution));
        }
    }
}

TEST_CASE("cookAssets checks terrain tiles and reports malformed ones")
{
    test::AssetProject project;
    REQUIRE(project.files.writeFile("game:/terrain/a.terrain",
                                    encoded(makeTerrainTileData(33, waveHeights(33)))) == FileError::None);
    const auto terrainErrors = [](const CookResult& cook) {
        std::vector<std::string> errors;
        for (const std::string& error : cook.errors)
        {
            if (error.find(".terrain") != std::string::npos)
            {
                errors.push_back(error);
            }
        }
        return errors;
    };
    CookResult result = cookAssets(project.files, "game:/", "cache");
    CHECK(result.terrains == 1);
    CHECK(terrainErrors(result).empty());

    REQUIRE(project.files.writeFile("game:/terrain/b.terrain", std::vector<std::byte>(16)) ==
            FileError::None);
    result = cookAssets(project.files, "game:/", "cache");
    CHECK(result.terrains == 1);
    const std::vector<std::string> errors = terrainErrors(result);
    REQUIRE(errors.size() == 1);
    CHECK(errors[0].find("b.terrain") != std::string::npos);
    CHECK(errors[0].find("NotTerrain") != std::string::npos);
}

TEST_CASE("layer weights round-trip through the SPLT chunk and are normalised on write")
{
    TerrainTileData data = makeTerrainTileData(33, waveHeights(33));
    const usize texels = 33u * 33u;
    data.layerWeights.assign(terrainLayerWeightBytes(33), 0);
    CHECK(data.layerWeights.size() == texels * 8u);
    // Texel 0: layers 1 and 6 at 1:2; texel 1: nothing (layer 0 then); texel 2: already 255.
    data.layerWeights[0 * 4 + 1] = 10;
    data.layerWeights[texels * 4 + 0 * 4 + 2] = 20;
    data.layerWeights[2 * 4 + 3] = 255;
    // Every other texel: all eight layers at 1, which does not divide 255 evenly.
    for (usize texel = 3; texel < texels; ++texel)
    {
        for (u32 layer = 0; layer < kMaxTerrainLayers; ++layer)
        {
            data.layerWeights[(layer / 4u) * texels * 4u + texel * 4u + layer % 4u] = 1;
        }
    }
    const std::vector<std::byte> bytes = encoded(data);
    CHECK(bytes.size() == kHeaderBytes + 8u + 33u * 33u * 2u + 2u + 8u + texels * 8u + sizeof(u64));
    const Expected<TerrainTileData, TerrainDataError> decoded = decodeTerrainData(bytes);
    REQUIRE(decoded);
    REQUIRE(decoded->layerWeights.size() == texels * 8u);
    CHECK(terrainLayerWeight(*decoded, 0, 0, 1) == 85);
    CHECK(terrainLayerWeight(*decoded, 0, 0, 6) == 170);
    CHECK(terrainLayerWeight(*decoded, 1, 0, 0) == 255);
    CHECK(terrainLayerWeight(*decoded, 2, 0, 3) == 255);
    for (u32 z = 0; z < 33; ++z)
    {
        for (u32 x = 0; x < 33; ++x)
        {
            u32 total = 0;
            for (u32 layer = 0; layer < kMaxTerrainLayers; ++layer)
            {
                total += terrainLayerWeight(*decoded, x, z, layer);
            }
            CHECK(total == 255u);
        }
    }
    // 255 / 8 = 31 remainder 7: the first seven layers round up.
    CHECK(terrainLayerWeight(*decoded, 3, 0, 0) == 32);
    CHECK(terrainLayerWeight(*decoded, 3, 0, 6) == 32);
    CHECK(terrainLayerWeight(*decoded, 3, 0, 7) == 31);
    CHECK(encoded(*decoded) == bytes);

    // A tile without weights paints its first layer.
    const TerrainTileData plain = makeTerrainTileData(33, waveHeights(33));
    CHECK(terrainLayerWeight(plain, 5, 7, 0) == 255);
    CHECK(terrainLayerWeight(plain, 5, 7, 3) == 0);
}

TEST_CASE("normalizeTerrainLayerWeights ignores a buffer of the wrong size")
{
    std::vector<u8> weights(terrainLayerWeightBytes(33) - 1, 7);
    normalizeTerrainLayerWeights(33, weights);
    CHECK(std::all_of(weights.begin(), weights.end(), [](u8 weight) { return weight == 7; }));
}

TEST_CASE("decodeTerrainData rejects layer weights of the wrong size or listed twice")
{
    TerrainTileData data = makeTerrainTileData(33, waveHeights(33));
    data.layerWeights.assign(terrainLayerWeightBytes(33), 0);
    const std::vector<std::byte> good = encoded(data);
    const usize layerChunk = kHeaderBytes + 8u + 33u * 33u * 2u + 2u;
    REQUIRE(std::memcmp(good.data() + layerChunk, "SPLT", 4) == 0);

    std::vector<std::byte> size = good;
    poke(size, layerChunk + 4, static_cast<u32>(terrainLayerWeightBytes(33) - 4));
    CHECK(decodeError(size) == TerrainDataError::Invalid);

    std::vector<std::byte> twice(good.begin(), good.end() - sizeof(u64));
    twice.insert(twice.end(), good.begin() + static_cast<std::ptrdiff_t>(layerChunk), good.end());
    reseal(twice);
    CHECK(decodeError(twice) == TerrainDataError::Invalid);

    TerrainTileData wrong = data;
    wrong.layerWeights.pop_back();
    CHECK(encodeTerrainData(wrong).error() == TerrainDataError::Invalid);
}

TEST_CASE("hole bits round-trip through the HOLE chunk, and a tile without holes writes none")
{
    TerrainTileData data = makeTerrainTileData(33, waveHeights(33));
    const std::vector<std::byte> plain = encoded(data);
    CHECK_FALSE(terrainHasHoles(data));
    CHECK(terrainHoleBytes(33) == 128u);
    CHECK(terrainHoleBytes(257) == 8192u);

    // Clearing a quad of a tile without holes creates no bits.
    setTerrainHole(data, 4, 4, false);
    CHECK(data.holes.empty());
    // A tile whose bits are all clear writes no HOLE chunk either.
    setTerrainHole(data, 0, 0, true);
    setTerrainHole(data, 0, 0, false);
    CHECK(data.holes.size() == terrainHoleBytes(33));
    CHECK_FALSE(terrainHasHoles(data));
    CHECK(encoded(data) == plain);

    // Quads (0, 0), (31, 31) and a 2 x 2 block at (10, 20).
    setTerrainHole(data, 0, 0, true);
    setTerrainHole(data, 31, 31, true);
    for (u32 z = 20; z < 22; ++z)
    {
        for (u32 x = 10; x < 12; ++x)
        {
            setTerrainHole(data, x, z, true);
        }
    }
    CHECK(terrainHasHoles(data));
    const std::vector<std::byte> bytes = encoded(data);
    const usize holeChunk = kHeaderBytes + 8u + 33u * 33u * 2u + 2u;
    CHECK(std::memcmp(bytes.data() + holeChunk, "HOLE", 4) == 0);
    CHECK(bytes.size() == holeChunk + 8u + terrainHoleBytes(33) + sizeof(u64));
    const Expected<TerrainTileData, TerrainDataError> decoded = decodeTerrainData(bytes);
    REQUIRE(decoded);
    CHECK(decoded->holes == data.holes);
    usize holes = 0;
    for (u32 z = 0; z < 32; ++z)
    {
        for (u32 x = 0; x < 32; ++x)
        {
            holes += terrainQuadIsHole(*decoded, x, z) ? 1u : 0u;
        }
    }
    CHECK(holes == 6u);
    CHECK(terrainQuadIsHole(*decoded, 31, 31));
    CHECK(terrainQuadIsHole(*decoded, 11, 21));
    CHECK_FALSE(terrainQuadIsHole(*decoded, 12, 21));
    CHECK(encoded(*decoded) == bytes);

    // Holes and layer weights together.
    data.layerWeights.assign(terrainLayerWeightBytes(33), 0);
    const Expected<TerrainTileData, TerrainDataError> both = decodeTerrainData(encoded(data));
    REQUIRE(both);
    CHECK(both->holes == data.holes);
    CHECK(both->layerWeights.size() == terrainLayerWeightBytes(33));
}

TEST_CASE("a sample has no collision only when every quad of the tile around it is a hole")
{
    TerrainTileData data = makeTerrainTileData(33, waveHeights(33));
    CHECK_FALSE(terrainSampleIsHole(data, 0, 0));
    // One quad: none of its corners loses collision.
    setTerrainHole(data, 5, 5, true);
    for (u32 z = 4; z < 8; ++z)
    {
        for (u32 x = 4; x < 8; ++x)
        {
            CHECK_FALSE(terrainSampleIsHole(data, x, z));
        }
    }
    // A 3 x 3 block of quads: its 2 x 2 inner samples.
    for (u32 z = 5; z < 8; ++z)
    {
        for (u32 x = 5; x < 8; ++x)
        {
            setTerrainHole(data, x, z, true);
        }
    }
    for (u32 z = 4; z < 10; ++z)
    {
        for (u32 x = 4; x < 10; ++x)
        {
            CAPTURE(x);
            CAPTURE(z);
            CHECK(terrainSampleIsHole(data, x, z) == (x >= 6 && x <= 7 && z >= 6 && z <= 7));
        }
    }
    // Corners and edges count only the quads inside the tile.
    setTerrainHole(data, 0, 0, true);
    CHECK(terrainSampleIsHole(data, 0, 0));
    CHECK_FALSE(terrainSampleIsHole(data, 1, 0));
    setTerrainHole(data, 31, 31, true);
    CHECK(terrainSampleIsHole(data, 32, 32));
    setTerrainHole(data, 30, 31, true);
    CHECK(terrainSampleIsHole(data, 31, 32));
    CHECK_FALSE(terrainSampleIsHole(data, 31, 31));
}

TEST_CASE("the hole mask texture has one texel per quad, black at holes")
{
    TerrainTileData data = makeTerrainTileData(33, waveHeights(33));
    CHECK(makeTerrainHoleTexels(data).empty());
    setTerrainHole(data, 3, 9, true);
    const std::vector<std::byte> texels = makeTerrainHoleTexels(data);
    REQUIRE(texels.size() == 32u * 32u * 4u);
    for (u32 z = 0; z < 32; ++z)
    {
        for (u32 x = 0; x < 32; ++x)
        {
            const std::byte expected = x == 3 && z == 9 ? std::byte{0} : std::byte{255};
            for (u32 c = 0; c < 4; ++c)
            {
                CHECK(texels[(static_cast<usize>(z) * 32u + x) * 4u + c] == expected);
            }
        }
    }
}

TEST_CASE("decodeTerrainData rejects hole bits of the wrong size or listed twice")
{
    TerrainTileData data = makeTerrainTileData(33, waveHeights(33));
    setTerrainHole(data, 1, 2, true);
    const std::vector<std::byte> good = encoded(data);
    const usize holeChunk = kHeaderBytes + 8u + 33u * 33u * 2u + 2u;
    REQUIRE(std::memcmp(good.data() + holeChunk, "HOLE", 4) == 0);

    std::vector<std::byte> size = good;
    poke(size, holeChunk + 4, static_cast<u32>(terrainHoleBytes(33) - 4));
    CHECK(decodeError(size) == TerrainDataError::Invalid);

    std::vector<std::byte> twice(good.begin(), good.end() - sizeof(u64));
    twice.insert(twice.end(), good.begin() + static_cast<std::ptrdiff_t>(holeChunk), good.end());
    reseal(twice);
    CHECK(decodeError(twice) == TerrainDataError::Invalid);

    TerrainTileData wrong = data;
    wrong.holes.pop_back();
    CHECK_FALSE(isValidTerrainData(wrong));
    CHECK(encodeTerrainData(wrong).error() == TerrainDataError::Invalid);
}

TEST_CASE("an overview baked from tiles samples their heights over the smallest power-of-two square")
{
    std::vector<TerrainTileData> tiles;
    std::vector<TerrainOverviewSource> sources;
    // Three tiles in a row from column 2 (the first one holds the overview): a ramp of 10 m per tile along X.
    for (i32 column = 0; column < 3; ++column)
    {
        std::vector<f32> heights(33u * 33u);
        for (u32 z = 0; z < 33; ++z)
        {
            for (u32 x = 0; x < 33; ++x)
            {
                heights[z * 33u + x] = 10.0f * (static_cast<f32>(column) + static_cast<f32>(x) / 32.0f);
            }
        }
        tiles.push_back(makeTerrainTileData(33, heights, 0.0f, 40.0f));
    }
    for (i32 column = 0; column < 3; ++column)
    {
        sources.push_back(
            TerrainOverviewSource{.x = 2 + column, .z = -1, .data = &tiles[static_cast<usize>(column)]});
    }
    const TerrainOverview overview = makeTerrainOverview(sources);
    REQUIRE(isValidTerrainOverview(overview));
    CHECK(overview.tiles == 4);
    CHECK(overview.originX == 0);
    CHECK(overview.originZ == 0);
    CHECK(overview.minHeight == doctest::Approx(0.0f));
    CHECK(overview.maxHeight == doctest::Approx(40.0f));
    const TerrainTileData asTile = makeTerrainOverviewTile(overview);
    REQUIRE(asTile.resolution == kTerrainOverviewResolution);
    CHECK(asTile.nodeBounds.size() == terrainNodeCount(kTerrainOverviewResolution));
    // 16 samples per tile: sample x lies x / 16 tiles from the first tile's corner, 10 m per tile.
    for (const u32 x : {0u, 8u, 16u, 40u, 47u})
    {
        CAPTURE(x);
        CHECK(terrainSampleHeight(asTile, x, 3) ==
              doctest::Approx(static_cast<f32>(x) / 16.0f * 10.0f).epsilon(0.002));
    }
    // The fourth column holds no tile: the lowest height.
    CHECK(terrainSampleHeight(asTile, 56, 3) == doctest::Approx(0.0f));

    // The origin is relative to the first tile.
    std::swap(sources[0], sources[2]);
    CHECK(makeTerrainOverview(sources).originX == -2);

    // Too wide a terrain, an empty list or an invalid first tile give no overview.
    sources[1].x = 2 + static_cast<i32>(kMaxTerrainOverviewTiles);
    CHECK(makeTerrainOverview(sources).tiles == 0);
    CHECK(makeTerrainOverview({}).tiles == 0);
    const TerrainTileData empty;
    const TerrainOverviewSource invalid[] = {{.x = 0, .z = 0, .data = &empty}, sources[0]};
    CHECK(makeTerrainOverview(invalid).tiles == 0);
    CHECK(makeTerrainOverviewTile(TerrainOverview{}).resolution == 0);
}

TEST_CASE("an overview round-trips through the OVRV chunk and malformed ones are rejected")
{
    TerrainTileData data = makeTerrainTileData(33, waveHeights(33));
    const TerrainOverviewSource source{.x = 0, .z = 0, .data = &data};
    const TerrainOverview overview = makeTerrainOverview(std::span(&source, 1));
    REQUIRE(overview.tiles == 1);
    CHECK(encoded(data).size() + 8u + 8472u == [&] {
        TerrainTileData with = data;
        with.overview = overview;
        return encoded(with).size();
    }());
    data.overview = overview;
    data.overview.originX = -3;
    data.overview.originZ = 5;
    const std::vector<std::byte> good = encoded(data);
    const Expected<TerrainTileData, TerrainDataError> decoded = decodeTerrainData(good);
    REQUIRE(decoded);
    CHECK(decoded->overview == data.overview);
    CHECK(decoded->heights == data.heights);

    const usize chunk = kHeaderBytes + 8u + 33u * 33u * 2u + 2u;
    REQUIRE(std::memcmp(good.data() + chunk, "OVRV", 4) == 0);
    std::vector<std::byte> size = good;
    poke(size, chunk + 4, u32{8468});
    CHECK(decodeError(size) == TerrainDataError::Invalid);
    std::vector<std::byte> tiles = good;
    poke(tiles, chunk + 16, u32{3});
    CHECK(decodeError(tiles) == TerrainDataError::Invalid);
    poke(tiles, chunk + 16, u32{128});
    CHECK(decodeError(tiles) == TerrainDataError::Invalid);
    std::vector<std::byte> range = good;
    poke(range, chunk + 20, 1.0e30f);
    poke(range, chunk + 24, -1.0e30f);
    CHECK(decodeError(range) == TerrainDataError::Invalid);
    std::vector<std::byte> twice(good.begin(), good.end() - sizeof(u64));
    twice.insert(twice.end(), good.begin() + static_cast<std::ptrdiff_t>(chunk), good.end());
    reseal(twice);
    CHECK(decodeError(twice) == TerrainDataError::Invalid);

    TerrainTileData wrong = data;
    wrong.overview.heights.pop_back();
    CHECK_FALSE(isValidTerrainData(wrong));
    CHECK(encodeTerrainData(wrong).error() == TerrainDataError::Invalid);
}
