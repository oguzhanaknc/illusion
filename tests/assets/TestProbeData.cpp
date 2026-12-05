// The `.probes` container (docs/adr/0073-reflection-and-irradiance-probes.md): round trips, every error on
// malformed bytes (also fuzzed), BC6H compression and the cook through AssetDatabase and cookAssets().

#include "AssetTestProject.hpp"

#include <illusion/assets/AssetCooker.hpp>
#include <illusion/assets/AssetDatabase.hpp>
#include <illusion/assets/ProbeData.hpp>
#include <illusion/assets/TextureCompression.hpp>
#include <illusion/core/Hash.hpp>
#include <illusion/core/JobSystem.hpp>

#include <doctest/doctest.h>
#include <glm/gtc/packing.hpp>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <random>
#include <vector>

using namespace illusion;

namespace
{

// A reflection probe of face size @p size with a smooth HDR gradient per face that darkens with the mip.
ProbeData makeProbe(u32 size = 16, u32 mips = 5)
{
    ProbeData data;
    data.position = Vec3(1.0f, 2.0f, -3.0f);
    data.rotation = glm::normalize(Quat(0.9f, 0.1f, 0.3f, 0.0f));
    data.size = Vec3(8.0f, 3.0f, 6.0f);
    data.nearPlane = 0.1f;
    data.captureLayers = 0x5u;
    data.faceSize = size;
    data.mipCount = mips;
    data.payload.resize(probePayloadBytes(ProbeFormat::Rgba16F, size, mips));
    usize offset = 0;
    for (u32 mip = 0; mip < mips; ++mip)
    {
        const u32 width = std::max(size >> mip, 1u);
        for (u32 face = 0; face < 6; ++face)
        {
            for (u32 y = 0; y < width; ++y)
            {
                for (u32 x = 0; x < width; ++x)
                {
                    const f32 u = (static_cast<f32>(x) + 0.5f) / static_cast<f32>(width);
                    const f32 v = (static_cast<f32>(y) + 0.5f) / static_cast<f32>(width);
                    // One hue per face (BC6H mode 11 fits a line through colour space per block).
                    const Vec3 hue(0.5f + 0.1f * static_cast<f32>(face), 0.4f,
                                   0.9f - 0.1f * static_cast<f32>(face));
                    const f32 brightness = (0.2f + 4.0f * u + 2.0f * v) / static_cast<f32>(mip + 1);
                    const u64 texel = glm::packHalf4x16(Vec4(hue * brightness, 1.0f));
                    std::memcpy(data.payload.data() + offset, &texel, sizeof(texel));
                    offset += sizeof(texel);
                }
            }
        }
    }
    return data;
}

std::vector<std::byte> encoded(const ProbeData& data)
{
    Expected<std::vector<std::byte>, ProbeDataError> bytes = encodeProbeData(data);
    REQUIRE(bytes.hasValue());
    return std::move(*bytes);
}

// Rewrites the checksum of @p bytes after a change.
void reseal(std::vector<std::byte>& bytes)
{
    const u64 checksum = xxhash64(std::span(bytes).first(bytes.size() - sizeof(u64)));
    std::memcpy(bytes.data() + bytes.size() - sizeof(u64), &checksum, sizeof(checksum));
}

// Byte offsets of the header fields written by encodeProbeData().
constexpr usize kVersionOffset = 8;
constexpr usize kKindOffset = 12;
constexpr usize kFormatOffset = 13;
constexpr usize kReservedOffset = 14;
constexpr usize kFaceSizeOffset = 64;
constexpr usize kMipCountOffset = 68;
constexpr usize kPayloadSizeOffset = 72;

template <class T>
void poke(std::vector<std::byte>& bytes, usize offset, T value)
{
    std::memcpy(bytes.data() + offset, &value, sizeof(T));
    reseal(bytes);
}

ProbeDataError errorOf(const std::vector<std::byte>& bytes)
{
    const Expected<ProbeData, ProbeDataError> data = decodeProbeData(bytes);
    REQUIRE_FALSE(data.hasValue());
    return data.error();
}

void checkSame(const ProbeData& a, const ProbeData& b)
{
    CHECK(a.kind == b.kind);
    CHECK(a.position == b.position);
    CHECK(a.rotation == b.rotation);
    CHECK(a.size == b.size);
    CHECK(a.nearPlane == b.nearPlane);
    CHECK(a.captureLayers == b.captureLayers);
    CHECK(a.faceSize == b.faceSize);
    CHECK(a.mipCount == b.mipCount);
    CHECK(a.format == b.format);
    CHECK(a.payload == b.payload);
}

} // namespace

TEST_CASE("probe data round-trips through its file in both formats")
{
    const ProbeData probe = makeProbe();
    REQUIRE(isValidProbeData(probe));
    const std::vector<std::byte> bytes = encoded(probe);
    CHECK(bytes.size() == probe.payload.size() + kPayloadSizeOffset + 2 * sizeof(u64));
    const Expected<ProbeData, ProbeDataError> read = decodeProbeData(bytes);
    REQUIRE(read.hasValue());
    checkSame(*read, probe);

    const std::optional<ProbeData> compressed = compressProbeData(probe);
    REQUIRE(compressed.has_value());
    CHECK(compressed->format == ProbeFormat::BC6H);
    CHECK(compressed->payload.size() == probePayloadBytes(ProbeFormat::BC6H, 16, 5));
    const Expected<ProbeData, ProbeDataError> readCompressed = decodeProbeData(encoded(*compressed));
    REQUIRE(readCompressed.hasValue());
    checkSame(*readCompressed, *compressed);

    // The smallest probe: one texel, one mip.
    const ProbeData tiny = makeProbe(1, 1);
    const Expected<ProbeData, ProbeDataError> readTiny = decodeProbeData(encoded(tiny));
    REQUIRE(readTiny.hasValue());
    checkSame(*readTiny, tiny);
}

TEST_CASE("probe payload sizes follow the face size, mips and format")
{
    CHECK(probeFaceBytes(ProbeFormat::Rgba16F, 16, 0) == 16u * 16u * 8u);
    CHECK(probeFaceBytes(ProbeFormat::Rgba16F, 16, 4) == 8u);
    CHECK(probeFaceBytes(ProbeFormat::Rgba16F, 16, 40) == 8u);
    CHECK(probeFaceBytes(ProbeFormat::BC6H, 16, 0) == 16u * 16u);
    CHECK(probeFaceBytes(ProbeFormat::BC6H, 16, 3) == 16u); // 2x2 still takes a block
    CHECK(probePayloadBytes(ProbeFormat::Rgba16F, 4, 3) == 6u * (16u + 4u + 1u) * 8u);
    CHECK(probePayloadBytes(ProbeFormat::BC6H, 4, 3) == 6u * 3u * 16u);
    CHECK(probePayloadBytes(ProbeFormat::BC6H, 4, 0) == 0u);
}

TEST_CASE("encodeProbeData rejects inconsistent data")
{
    const auto rejects = [](const ProbeData& data) {
        CHECK_FALSE(isValidProbeData(data));
        const Expected<std::vector<std::byte>, ProbeDataError> bytes = encodeProbeData(data);
        REQUIRE_FALSE(bytes.hasValue());
        CHECK(bytes.error() == ProbeDataError::Invalid);
    };
    rejects(ProbeData{});
    ProbeData data = makeProbe(4, 3);
    data.payload.pop_back();
    rejects(data);
    data = makeProbe(4, 3);
    data.mipCount = 4;
    rejects(data);
    data = makeProbe(4, 3);
    data.faceSize = 3;
    rejects(data);
    data = makeProbe(4, 3);
    data.position.y = std::nanf("");
    rejects(data);
    data = makeProbe(4, 3);
    data.rotation.w = INFINITY;
    rejects(data);
    data = makeProbe(4, 3);
    data.nearPlane = -INFINITY;
    rejects(data);
    data = makeProbe(4, 3);
    data.format = static_cast<ProbeFormat>(7);
    rejects(data);
    data = makeProbe(4, 3);
    data.kind = static_cast<ProbeKind>(3);
    rejects(data);
    data = makeProbe(4, 3);
    data.faceSize = kMaxProbeFaceSize * 2;
    rejects(data);
}

TEST_CASE("decodeProbeData names what is wrong with malformed bytes")
{
    const std::vector<std::byte> good = encoded(makeProbe(4, 3));
    REQUIRE(decodeProbeData(good).hasValue());

    CHECK(errorOf({}) == ProbeDataError::NotProbes);
    std::vector<std::byte> bytes = good;
    bytes[3] = std::byte{'X'};
    CHECK(errorOf(bytes) == ProbeDataError::NotProbes);
    CHECK(errorOf(std::vector<std::byte>(good.begin(), good.begin() + 8)) == ProbeDataError::Truncated);

    bytes = good;
    poke(bytes, kVersionOffset, kProbeDataFormatVersion + 1);
    CHECK(errorOf(bytes) == ProbeDataError::Version);

    bytes = good;
    bytes[bytes.size() / 2] ^= std::byte{0x40};
    CHECK(errorOf(bytes) == ProbeDataError::Checksum);
    bytes = good;
    bytes.back() ^= std::byte{1};
    CHECK(errorOf(bytes) == ProbeDataError::Checksum);

    // Every cut short of the whole file is truncated (the checksum comes last).
    for (usize size = 12; size < good.size(); size += std::max<usize>(1, size / 7))
    {
        CAPTURE(size);
        CHECK(
            errorOf(std::vector<std::byte>(good.begin(), good.begin() + static_cast<std::ptrdiff_t>(size))) ==
            ProbeDataError::Truncated);
    }
    bytes = good;
    bytes.push_back(std::byte{0});
    CHECK(errorOf(bytes) == ProbeDataError::Invalid);

    bytes = good;
    poke(bytes, kKindOffset, u8{1});
    CHECK(errorOf(bytes) == ProbeDataError::Invalid);
    bytes = good;
    poke(bytes, kFormatOffset, u8{2});
    CHECK(errorOf(bytes) == ProbeDataError::Invalid);
    bytes = good;
    poke(bytes, kReservedOffset, u16{1});
    CHECK(errorOf(bytes) == ProbeDataError::Invalid);
    bytes = good;
    poke(bytes, kFaceSizeOffset, u32{8}); // the payload no longer matches
    CHECK(errorOf(bytes) == ProbeDataError::Invalid);
    bytes = good;
    poke(bytes, kFaceSizeOffset, u32{0});
    CHECK(errorOf(bytes) == ProbeDataError::Invalid);
    bytes = good;
    poke(bytes, kMipCountOffset, u32{9});
    CHECK(errorOf(bytes) == ProbeDataError::Invalid);
    bytes = good;
    poke(bytes, kPayloadSizeOffset, u64{1} << 60);
    CHECK(errorOf(bytes) == ProbeDataError::Truncated);
    bytes = good;
    poke(bytes, 16, std::nanf("")); // position.x
    CHECK(errorOf(bytes) == ProbeDataError::Invalid);

    CHECK(probeDataErrorName(ProbeDataError::NotProbes) == "NotProbes");
    CHECK(probeDataErrorName(ProbeDataError::Version) == "Version");
    CHECK(probeDataErrorName(ProbeDataError::Truncated) == "Truncated");
    CHECK(probeDataErrorName(ProbeDataError::Checksum) == "Checksum");
    CHECK(probeDataErrorName(ProbeDataError::Invalid) == "Invalid");
}

TEST_CASE("decodeProbeData survives random corruption and accepts only consistent data")
{
    const std::vector<std::byte> good = encoded(makeProbe(8, 4));
    std::mt19937 random(0x9e3779b9u);
    for (int round = 0; round < 2000; ++round)
    {
        std::vector<std::byte> bytes = good;
        const auto edits = 1 + random() % 4;
        for (u32 edit = 0; edit < edits; ++edit)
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
            if (bytes.empty())
            {
                break;
            }
        }
        // Half of the cases carry a valid checksum, so the checks behind it are reached too.
        if (round % 2 == 0 && bytes.size() >= sizeof(u64))
        {
            reseal(bytes);
        }
        const Expected<ProbeData, ProbeDataError> data = decodeProbeData(bytes);
        if (data)
        {
            CHECK(isValidProbeData(*data));
            CHECK(encoded(*data) == bytes);
        }
    }
}

TEST_CASE("probe data compresses to BC6H within the error bound, the same on any worker count")
{
    constexpr f64 kMeanRelativeError = 0.03;
    constexpr f64 kWorstRelativeError = 0.2;
    const ProbeData probe = makeProbe(16, 5);
    CHECK_FALSE(decompressProbeData(probe).has_value());
    JobSystem jobs(JobSystemDesc{3, 256});
    const std::optional<ProbeData> compressed = compressProbeData(probe, TextureQuality::Normal, &jobs);
    REQUIRE(compressed.has_value());
    CHECK(compressed->payload == compressProbeData(probe)->payload);
    CHECK_FALSE(compressProbeData(*compressed).has_value());
    CHECK(compressed->position == probe.position);
    CHECK(compressed->captureLayers == probe.captureLayers);

    const std::optional<ProbeData> decoded = decompressProbeData(*compressed);
    REQUIRE(decoded.has_value());
    CHECK(decoded->format == ProbeFormat::Rgba16F);
    REQUIRE(decoded->payload.size() == probe.payload.size());
    f64 worst = 0.0;
    f64 sum = 0.0;
    const usize texels = probe.payload.size() / 8;
    for (usize i = 0; i < texels; ++i)
    {
        u64 expectedBits = 0;
        u64 actualBits = 0;
        std::memcpy(&expectedBits, probe.payload.data() + i * 8, 8);
        std::memcpy(&actualBits, decoded->payload.data() + i * 8, 8);
        const Vec4 expected = glm::unpackHalf4x16(expectedBits);
        const Vec4 actual = glm::unpackHalf4x16(actualBits);
        // BC6H shares endpoints across channels: errors are relative to the brightest channel of the texel.
        const f32 scale = std::max({expected.r, expected.g, expected.b});
        for (int c = 0; c < 3; ++c)
        {
            const f64 error = static_cast<f64>(std::abs(actual[c] - expected[c]) / scale);
            worst = std::max(worst, error);
            sum += error;
        }
        CHECK(actual.a == 1.0f);
    }
    INFO("mean ", sum / static_cast<f64>(texels * 3), " worst ", worst);
    CHECK(sum / static_cast<f64>(texels * 3) <= kMeanRelativeError);
    CHECK(worst <= kWorstRelativeError);

    // Negative, infinite and NaN texels do not turn into bright blocks.
    ProbeData odd = makeProbe(4, 1);
    const u64 negative = glm::packHalf4x16(Vec4(-5.0f, -0.0f, -1.0f, 1.0f));
    std::memcpy(odd.payload.data(), &negative, 8);
    const u16 infinity = 0x7C00;
    const u16 nan = 0x7E00;
    std::memcpy(odd.payload.data() + 8, &infinity, 2);
    std::memcpy(odd.payload.data() + 10, &nan, 2);
    const std::optional<ProbeData> oddDecoded = decompressProbeData(*compressProbeData(odd));
    REQUIRE(oddDecoded.has_value());
    for (usize i = 0; i < 2; ++i)
    {
        u64 bits = 0;
        std::memcpy(&bits, oddDecoded->payload.data() + i * 8, 8);
        const Vec4 texel = glm::unpackHalf4x16(bits);
        CHECK(std::isfinite(texel.r));
        CHECK(texel.r <= 65504.0f);
        CHECK(texel.g < 10.0f);
    }

    ProbeData broken = *compressed;
    broken.payload.pop_back();
    CHECK_FALSE(decompressProbeData(broken).has_value());
}

TEST_CASE("the asset database and cookAssets cook probe files to BC6H and serve them from the cache")
{
    test::AssetProject project;
    const ProbeData probe = makeProbe(8, 4);
    REQUIRE(project.files.writeFile("game:/probes/hall.probes", encoded(probe)) == FileError::None);
    REQUIRE(project.files.writeFile("game:/probes/broken.probes", std::vector<std::byte>(16)) ==
            FileError::None);

    AssetDatabase database(project.files, "cache");
    std::string error;
    const std::optional<ProbeData> cooked = database.loadProbes("game:/probes/hall.probes", &error);
    INFO(error);
    REQUIRE(cooked.has_value());
    CHECK(cooked->format == ProbeFormat::BC6H);
    CHECK(cooked->payload == compressProbeData(probe)->payload);
    CHECK(database.statistics().imports == 1);
    CHECK(database.statistics().cacheWrites == 1);
    const std::optional<ProbeData> again = database.loadProbes("game:/probes/hall.probes");
    REQUIRE(again.has_value());
    CHECK(again->payload == cooked->payload);
    CHECK(database.statistics().cacheHits == 1);

    CHECK_FALSE(database.loadProbes("game:/probes/broken.probes", &error).has_value());
    CHECK(error.find("NotProbes") != std::string::npos);
    CHECK_FALSE(database.loadProbes("game:/probes/missing.probes", &error).has_value());
    CHECK_FALSE(database.loadProbes("not a path", &error).has_value());

    // A changed file is cooked again.
    ProbeData brighter = probe;
    brighter.captureLayers = 1;
    REQUIRE(project.files.writeFile("game:/probes/hall.probes", encoded(brighter)) == FileError::None);
    const std::optional<ProbeData> recooked = database.loadProbes("game:/probes/hall.probes");
    REQUIRE(recooked.has_value());
    CHECK(recooked->captureLayers == 1);

    test::AssetProject cookedProject;
    REQUIRE(cookedProject.files.writeFile("game:/probes/hall.probes", encoded(probe)) == FileError::None);
    const CookResult result = cookAssets(cookedProject.files, "game:/", "cache");
    CHECK(result.probes == 1);
    AssetDatabase shipped(cookedProject.files, "cache", false);
    REQUIRE(shipped.loadProbes("game:/probes/hall.probes").has_value());
    CHECK(shipped.statistics().cacheHits == 1);
}
