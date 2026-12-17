// Packing of a terrain's painted layers into texture arrays (docs/adr/0074-terrain.md).

#include <illusion/assets/Image.hpp>
#include <illusion/assets/TerrainData.hpp>
#include <illusion/assets/TerrainLayerPack.hpp>
#include <illusion/assets/TextureCompression.hpp>
#include <illusion/core/JobSystem.hpp>

#include <doctest/doctest.h>

#include <array>
#include <vector>

using namespace illusion;

namespace
{

// The byte of channel @p c at (@p x, @p y) of level 0 of an RGBA8 image.
u8 byteAt(const Image& image, u32 x, u32 y, u32 c)
{
    return std::to_integer<u8>(image.data[(static_cast<usize>(y) * image.width() + x) * 4 + c]);
}

} // namespace

TEST_CASE("terrain layer arrays take the largest image size as a power of two within the limit")
{
    const Image small = makeSolidImage(16, 8, Vec4(1.0f), ImageFormat::RGBA8);
    const Image odd = makeSolidImage(100, 60, Vec4(1.0f), ImageFormat::RGBA8);
    const Image huge = makeSolidImage(4096, 16, Vec4(1.0f), ImageFormat::RGBA8);
    CHECK(terrainLayerArraySize({}) == 4);
    const std::array<TerrainLayerSource, 2> layers{TerrainLayerSource{.baseColor = &small},
                                                   TerrainLayerSource{.normal = &odd}};
    CHECK(terrainLayerArraySize(layers) == 128);
    const std::array<TerrainLayerSource, 1> large{TerrainLayerSource{.occlusion = &huge}};
    CHECK(terrainLayerArraySize(large) == kTerrainLayerMaxSize);
    CHECK(terrainLayerArraySize(large, 512) == 512);
    CHECK(terrainLayerArraySize(large, 1) == 4);
    CHECK(packTerrainLayers({}).baseColor.empty());
}

TEST_CASE("packTerrainLayers resamples every layer to one size and applies the material factors")
{
    const Image red = makeSolidImage(8, 8, Vec4(1.0f, 0.0f, 0.0f, 1.0f), ImageFormat::RGBA8Srgb);
    const Image tilted = makeSolidImage(32, 32, Vec4(0.75f, 0.25f, 1.0f, 1.0f), ImageFormat::RGBA8);
    const Image roughMetal = makeSolidImage(16, 16, Vec4(0.0f, 0.5f, 1.0f, 1.0f), ImageFormat::RGBA8);
    const Image dark = makeSolidImage(4, 4, Vec4(0.0f, 0.0f, 0.0f, 1.0f), ImageFormat::RGBA8);
    std::array<TerrainLayerSource, 2> layers{};
    layers[0] = TerrainLayerSource{.baseColor = &red,
                                   .normal = &tilted,
                                   .metallicRoughness = &roughMetal,
                                   .occlusion = &dark,
                                   .baseColorFactor = Vec4(0.5f, 1.0f, 1.0f, 1.0f),
                                   .metallicFactor = 0.5f,
                                   .roughnessFactor = 1.0f,
                                   .occlusionStrength = 0.5f};
    const TerrainLayerArrays arrays = packTerrainLayers(layers, kTerrainLayerMaxSize, false);
    CHECK(arrays.size == 32);
    REQUIRE(arrays.baseColor.size() == 2);
    REQUIRE(arrays.normal.size() == 2);
    REQUIRE(arrays.orm.size() == 2);
    for (const std::vector<Image>* list : {&arrays.baseColor, &arrays.normal, &arrays.orm})
    {
        for (const Image& image : *list)
        {
            CHECK(image.width() == 32);
            CHECK(image.height() == 32);
            CHECK(image.mips.size() == fullMipCount(32, 32));
        }
    }
    CHECK(arrays.baseColor[0].format == ImageFormat::RGBA8Srgb);
    CHECK(arrays.orm[0].format == ImageFormat::RGBA8);

    // Red at half strength: linear 0.5 is sRGB 188.
    CHECK(byteAt(arrays.baseColor[0], 5, 5, 0) == 188);
    CHECK(byteAt(arrays.baseColor[0], 5, 5, 1) == 0);
    CHECK(byteAt(arrays.normal[0], 5, 5, 0) == 191);
    CHECK(byteAt(arrays.normal[0], 5, 5, 1) == 64);
    // Occlusion 0 at half strength, roughness 0.5, metal 1 at half, height the luminance of red (0.2126).
    CHECK(byteAt(arrays.orm[0], 5, 5, 0) == 128);
    CHECK(byteAt(arrays.orm[0], 5, 5, 1) == 128);
    CHECK(byteAt(arrays.orm[0], 5, 5, 2) == 128);
    CHECK(byteAt(arrays.orm[0], 5, 5, 3) == 54);

    // A layer without images: white, a flat normal, unoccluded, rough, metal 1 and height 0.5.
    CHECK(byteAt(arrays.baseColor[1], 0, 0, 0) == 255);
    CHECK(byteAt(arrays.normal[1], 0, 0, 0) == 128);
    CHECK(byteAt(arrays.normal[1], 0, 0, 1) == 128);
    CHECK(byteAt(arrays.orm[1], 0, 0, 0) == 255);
    CHECK(byteAt(arrays.orm[1], 0, 0, 3) == 128);
}

TEST_CASE(
    "packTerrainLayers compresses the arrays, the same bytes with any worker count, and reads BC images")
{
    Image checker = makeSolidImage(16, 16, Vec4(1.0f), ImageFormat::RGBA8Srgb);
    for (usize i = 0; i < checker.data.size(); i += 4)
    {
        const usize texel = i / 4;
        if (((texel % 16) / 4 + (texel / 16) / 4) % 2 == 0)
        {
            checker.data[i] = std::byte{20};
        }
    }
    const std::optional<Image> compressed = compressImage(checker, TextureCompression::BC7);
    REQUIRE(compressed.has_value());
    std::vector<TerrainLayerSource> layers(kMaxTerrainLayers + 2,
                                           TerrainLayerSource{.baseColor = &*compressed});
    const TerrainLayerArrays serial = packTerrainLayers(layers);
    JobSystem jobs{JobSystemDesc{3, 256}};
    const TerrainLayerArrays parallel = packTerrainLayers(layers, kTerrainLayerMaxSize, true, &jobs);
    REQUIRE(serial.baseColor.size() == kMaxTerrainLayers);
    CHECK(serial.size == 16);
    CHECK(serial.baseColor[0].format == ImageFormat::BC7Srgb);
    CHECK(serial.normal[0].format == ImageFormat::BC5);
    CHECK(serial.orm[0].format == ImageFormat::BC7);
    for (usize i = 0; i < serial.baseColor.size(); ++i)
    {
        CHECK(serial.baseColor[i].data == parallel.baseColor[i].data);
        CHECK(serial.normal[i].data == parallel.normal[i].data);
        CHECK(serial.orm[i].data == parallel.orm[i].data);
    }
}
