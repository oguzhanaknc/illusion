#include "Budget.hpp"

#include <illusion/assets/TerrainData.hpp>
#include <illusion/terrain/TerrainLod.hpp>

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
            heights[static_cast<usize>(z) * resolution + x] = 40.0f *
                                                              std::sin(static_cast<f32>(x) * 0.02f + phase) *
                                                              std::cos(static_cast<f32>(z) * 0.015f);
        }
    }
    return makeTerrainTileData(resolution, heights);
}

} // namespace

ILL_BENCHMARK("terrain/select-64-tiles", 400'000.0)
{
    // An 8 x 8 grid of 257-sample, 256 m tiles (2 km square) seen from a camera low over its middle, with
    // four shadow cascades.
    std::vector<TerrainTileData> data;
    data.reserve(64);
    for (u32 i = 0; i < 64; ++i)
    {
        data.push_back(hillyTile(257, static_cast<f32>(i)));
    }
    std::vector<TerrainSelectionTile> tiles;
    for (u32 i = 0; i < 64; ++i)
    {
        tiles.push_back(TerrainSelectionTile{Vec3(static_cast<f32>(i % 8u) * 256.0f - 1024.0f, 0.0f,
                                                  static_cast<f32>(i / 8u) * 256.0f - 1024.0f),
                                             &data[i], i});
    }
    const Vec3 eye(30.0f, 25.0f, 40.0f);
    const Mat4 view = glm::lookAt(eye, eye + Vec3(0.3f, -0.2f, -1.0f), Vec3(0.0f, 1.0f, 0.0f));
    const Frustum camera = Frustum::fromViewProjection(perspectiveReversedZ(1.0f, 16.0f / 9.0f, 0.1f) * view);
    std::vector<Frustum> cascades;
    for (u32 c = 0; c < 4; ++c)
    {
        const f32 half = 40.0f * static_cast<f32>(1u << (2u * c));
        const Mat4 light = glm::lookAt(eye + Vec3(100.0f, 400.0f, 50.0f), eye, Vec3(0.0f, 1.0f, 0.0f));
        cascades.push_back(Frustum::fromViewProjection(
            orthographicReversedZ(-half, half, -half, half, 1.0f, 2000.0f) * light));
    }
    const TerrainSelectionView selection{
        .camera = eye, .frustum = &camera, .shadowViews = cascades, .shadowMask = 0xFu};
    const TerrainLodSettings settings;
    std::vector<TerrainNode> nodes(4096);
    u32 count = 0;
    bench.run("select CDLOD nodes of 64 tiles for a camera and 4 cascades", [&] {
        count = selectTerrainNodes(settings, tiles, selection, nodes);
        ankerl::nanobench::doNotOptimizeAway(count);
    });
}

ILL_BENCHMARK("assets/terrain-decode", 3'000'000.0)
{
    const auto bytes = encodeTerrainData(hillyTile(513, 0.0f));
    bench.run("decode a 513 x 513 .terrain tile with its node bounds", [&] {
        auto tile = decodeTerrainData(*bytes);
        ankerl::nanobench::doNotOptimizeAway(tile);
    });
}
