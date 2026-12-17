#include <illusion/assets/AppIcon.hpp>
#include <illusion/assets/TerrainData.hpp>
#include <illusion/assets/TerrainLayerPack.hpp>
#include <illusion/core/Profiler.hpp>

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstring>

namespace illusion
{
namespace
{

constexpr u32 kMinLayerSize = 4;

u8 unitByte(f32 value) noexcept
{
    return static_cast<u8>(std::lround(std::clamp(value, 0.0f, 1.0f) * 255.0f));
}

u8 srgbByte(f32 linear) noexcept
{
    const f32 c = std::clamp(linear, 0.0f, 1.0f);
    const f32 encoded = c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1.0f / 2.4f) - 0.055f;
    return unitByte(encoded);
}

// Level 0 of @p source at @p size x @p size in an 8-bit format (its own, RGBA8 for float images), or a
// solid @p fallback image without a source.
Image levelAtSize(const Image* source, u32 size, Vec4 fallback)
{
    if (source == nullptr || !source->isValid())
    {
        return makeSolidImage(size, size, fallback, ImageFormat::RGBA8);
    }
    std::optional<Image> decoded;
    const Image* pixels = source;
    if (isBlockCompressed(source->format))
    {
        decoded = decompressImage(*source);
        if (!decoded)
        {
            return makeSolidImage(size, size, fallback, ImageFormat::RGBA8);
        }
        pixels = &*decoded;
    }
    Image level;
    level.format = pixels->format == ImageFormat::RGBA32F ? ImageFormat::RGBA8 : pixels->format;
    const u32 width = pixels->width();
    const u32 height = pixels->height();
    level.mips.push_back(ImageMip{.width = width, .height = height, .offset = 0, .size = 0});
    level.data.resize(static_cast<usize>(width) * height * 4);
    level.mips[0].size = level.data.size();
    if (pixels->format == ImageFormat::RGBA32F)
    {
        for (u32 y = 0; y < height; ++y)
        {
            for (u32 x = 0; x < width; ++x)
            {
                const Vec4 pixel = readPixel(*pixels, x, y);
                std::byte* out = level.data.data() + (static_cast<usize>(y) * width + x) * 4;
                for (u32 c = 0; c < 4; ++c)
                {
                    out[c] = static_cast<std::byte>(unitByte(pixel[static_cast<int>(c)]));
                }
            }
        }
    }
    else
    {
        std::memcpy(level.data.data(), pixels->data.data() + pixels->mips[0].offset, level.data.size());
    }
    if (width == size && height == size)
    {
        return level;
    }
    return resizeImage(level, size, size);
}

std::byte* texel(Image& image, usize index) noexcept
{
    return image.data.data() + index * 4;
}

void finish(Image& image, TextureCompression compression, bool compress, JobSystem* jobs)
{
    generateMips(image);
    if (!compress)
    {
        return;
    }
    if (std::optional<Image> compressed = compressImage(image, compression, TextureQuality::Normal, jobs))
    {
        image = std::move(*compressed);
    }
}

} // namespace

u32 terrainLayerArraySize(std::span<const TerrainLayerSource> layers, u32 maxSize) noexcept
{
    const u32 limit = std::max(std::bit_floor(std::max(maxSize, kMinLayerSize)), kMinLayerSize);
    u32 largest = kMinLayerSize;
    for (const TerrainLayerSource& layer : layers.first(std::min<usize>(layers.size(), kMaxTerrainLayers)))
    {
        for (const Image* image : {layer.baseColor, layer.normal, layer.metallicRoughness, layer.occlusion})
        {
            if (image != nullptr && image->isValid())
            {
                largest = std::max({largest, image->width(), image->height()});
            }
        }
    }
    return std::min(std::bit_ceil(largest), limit);
}

TerrainLayerArrays packTerrainLayers(std::span<const TerrainLayerSource> layers, u32 maxSize, bool compress,
                                     JobSystem* jobs)
{
    ILL_PROFILE_SCOPE();
    TerrainLayerArrays arrays;
    const std::span<const TerrainLayerSource> used =
        layers.first(std::min<usize>(layers.size(), kMaxTerrainLayers));
    if (used.empty())
    {
        return arrays;
    }
    const u32 size = terrainLayerArraySize(used, maxSize);
    arrays.size = size;
    const usize texels = static_cast<usize>(size) * size;
    for (const TerrainLayerSource& layer : used)
    {
        const Image base = levelAtSize(layer.baseColor, size, Vec4(1.0f));
        const Image normal = levelAtSize(layer.normal, size, Vec4(0.5f, 0.5f, 1.0f, 1.0f));
        const Image metallicRoughness = levelAtSize(layer.metallicRoughness, size, Vec4(1.0f));
        const Image occlusion = levelAtSize(layer.occlusion, size, Vec4(1.0f));
        const bool hasBase = layer.baseColor != nullptr && layer.baseColor->isValid();

        Image baseOut = makeSolidImage(size, size, Vec4(1.0f), ImageFormat::RGBA8Srgb);
        Image normalOut = makeSolidImage(size, size, Vec4(1.0f), ImageFormat::RGBA8);
        Image ormOut = makeSolidImage(size, size, Vec4(1.0f), ImageFormat::RGBA8);
        for (usize i = 0; i < texels; ++i)
        {
            const u32 x = static_cast<u32>(i % size);
            const u32 y = static_cast<u32>(i / size);
            const Vec4 color = readPixel(base, x, y);
            const f32 height = hasBase ? 0.2126f * color.x + 0.7152f * color.y + 0.0722f * color.z : 0.5f;
            std::byte* b = texel(baseOut, i);
            b[0] = static_cast<std::byte>(srgbByte(color.x * layer.baseColorFactor.x));
            b[1] = static_cast<std::byte>(srgbByte(color.y * layer.baseColorFactor.y));
            b[2] = static_cast<std::byte>(srgbByte(color.z * layer.baseColorFactor.z));

            const std::byte* n = normal.data.data() + i * 4;
            std::byte* nOut = texel(normalOut, i);
            nOut[0] = n[0];
            nOut[1] = n[1];

            const f32 occluded = readPixel(occlusion, x, y).x;
            const Vec4 mr = readPixel(metallicRoughness, x, y);
            std::byte* o = texel(ormOut, i);
            o[0] = static_cast<std::byte>(unitByte(1.0f + layer.occlusionStrength * (occluded - 1.0f)));
            o[1] = static_cast<std::byte>(unitByte(mr.y * layer.roughnessFactor));
            o[2] = static_cast<std::byte>(unitByte(mr.z * layer.metallicFactor));
            o[3] = static_cast<std::byte>(unitByte(height));
        }
        finish(baseOut, TextureCompression::BC7, compress, jobs);
        finish(normalOut, TextureCompression::BC5, compress, jobs);
        finish(ormOut, TextureCompression::BC7, compress, jobs);
        arrays.baseColor.push_back(std::move(baseOut));
        arrays.normal.push_back(std::move(normalOut));
        arrays.orm.push_back(std::move(ormOut));
    }
    return arrays;
}

} // namespace illusion
