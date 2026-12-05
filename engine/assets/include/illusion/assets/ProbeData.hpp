#pragma once

/// @file
/// Baked probe data and its `.probes` file (docs/adr/0073-reflection-and-irradiance-probes.md): the
/// prefiltered cube map of a ReflectionProbe as the editor's bake reads it back (RGBA16F), or as BC6H blocks
/// after cooking (cookAssets(), `illusion_pack --cook`), or the probe grid of an IrradianceVolume (SH and
/// distance maps), with the box and capture fields at bake time. Plain data and the container's encoder and
/// decoder; no GPU code.
///
/// @code
/// const auto data = illusion::decodeProbeData(bytes);
/// if (!data)
/// {
///     ILL_LOG_WARN("Game", "bad probe file: {}", illusion::probeDataErrorName(data.error()));
/// }
/// @endcode

#include <illusion/core/Base.hpp>
#include <illusion/core/Expected.hpp>
#include <illusion/core/Math.hpp>

#include <array>
#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace illusion
{

/// File extension of baked probe data.
inline constexpr std::string_view kProbeDataExtension = ".probes";

/// Version of the `.probes` container that encodeProbeData() writes and decodeProbeData() reads.
inline constexpr u32 kProbeDataFormatVersion = 2;

/// Import key of the cooked (BC6H) `.probes` files in the import cache (AssetType::Probes): the key that
/// cookAssets() writes and the renderer looks up with AssetStreamer::loadCooked().
inline constexpr std::string_view kProbeDataCookKey = "probes:bc6h:1";

/// Largest face size of a baked reflection probe in texels.
inline constexpr u32 kMaxProbeFaceSize = 2048;

/// RGBA16F texels of one irradiance probe's SH: 27 floats of nine RGB coefficients and its live flag.
inline constexpr u32 kIrradianceShTexels = 7;
/// Side in texels of one irradiance probe's octahedral distance map, its one-texel border included.
inline constexpr u32 kIrradianceDistanceTexels = 16;
/// Fewest probes along one axis of an irradiance volume.
inline constexpr u32 kMinIrradianceProbesPerAxis = 2;
/// Most probes along one axis of an irradiance volume.
inline constexpr u32 kMaxIrradianceProbesPerAxis = 32;
/// Most probes of one irradiance volume.
inline constexpr u32 kMaxIrradianceProbes = 8192;

/// What a `.probes` file holds.
enum class ProbeKind : u8
{
    Reflection, ///< The prefiltered cube map of a ReflectionProbe.
    Irradiance, ///< The probe grid of an IrradianceVolume.
};

/// How the texels of a reflection probe's cube map are stored.
enum class ProbeFormat : u8
{
    Rgba16F, ///< Half floats (glm::packHalf4x16), as the bake reads them back.
    BC6H,    ///< Unsigned BC6H blocks, after cooking.
};

/// The baked data of one probe or probe grid.
///
/// The payload of a reflection probe holds every mip of every face: mips in order, faces in cube map order
/// (+x, -x, +y, -y, +z, -z), rows from the top; a face of mip `m` is `max(faceSize >> m, 1)` texels wide and
/// probeFaceBytes() long. Mip `m` is prefiltered for perceptual roughness `m / (mipCount - 1)`.
///
/// The payload of an irradiance volume (format Rgba16F, faceSize kIrradianceDistanceTexels, one mip) holds,
/// for every probe with x fastest, then y, then z, kIrradianceShTexels RGBA16F texels: the nine RGB L2 SH
/// coefficients convolved with the cosine lobe (the order of ShIrradiance) as 27 floats, then 1 for a live
/// probe or 0 for a dead one (inside geometry); then for every probe in the same order its octahedral map of
/// the mean and the mean squared distance in metres to what it sees (RG16F, kIrradianceDistanceTexels
/// square with a one-texel border, rows from the top). Probes sit at the corners of the grid cells of the
/// box; their directions are in world space.
struct ProbeData
{
    ProbeKind kind = ProbeKind::Reflection; ///< What the payload holds.
    Vec3 position{0.0f};                    ///< World position of the box centre (the capture point).
    Quat rotation{1.0f, 0.0f, 0.0f, 0.0f};  ///< World rotation of the box.
    Vec3 size{0.0f};                        ///< Box size in metres (ReflectionProbe::size times the scale).
    f32 nearPlane = 0.05f;                  ///< Near plane of the capture views in metres.
    u32 captureLayers = ~0u;                ///< RenderMesh layer bits the capture drew.
    u32 faceSize = 0;                       ///< Face size of mip 0: a power of two up to kMaxProbeFaceSize.
    u32 mipCount = 0;                       ///< Mips, 1 to the full chain of faceSize.
    ProbeFormat format = ProbeFormat::Rgba16F; ///< How `payload` stores the texels.
    /// Irradiance: probes along x, y and z, each kMinIrradianceProbesPerAxis to kMaxIrradianceProbesPerAxis,
    /// at most kMaxIrradianceProbes in all. Reflection: zero.
    std::array<u32, 3> probeCounts{0, 0, 0};
    std::vector<std::byte> payload; ///< probeDataPayloadBytes() bytes.
};

/// Why encodeProbeData() or decodeProbeData() rejected data.
enum class ProbeDataError : u8
{
    NotProbes, ///< The magic is missing.
    Version,   ///< Another container version.
    Truncated, ///< The file ends early or a size field is out of range.
    Checksum,  ///< The checksum does not match.
    Invalid,   ///< A value is out of range (kind, format, sizes, counts, non-finite box) or bytes follow the
               ///< data.
};

/// Stable name of @p error, e.g. "Checksum".
[[nodiscard]] constexpr std::string_view probeDataErrorName(ProbeDataError error) noexcept
{
    switch (error)
    {
    case ProbeDataError::NotProbes:
        return "NotProbes";
    case ProbeDataError::Version:
        return "Version";
    case ProbeDataError::Truncated:
        return "Truncated";
    case ProbeDataError::Checksum:
        return "Checksum";
    case ProbeDataError::Invalid:
        return "Invalid";
    }
    return "Invalid";
}

/// Bytes of one face of mip @p mip of a cube map with face size @p faceSize in @p format.
[[nodiscard]] usize probeFaceBytes(ProbeFormat format, u32 faceSize, u32 mip) noexcept;

/// Bytes of every face of every mip of a cube map with face size @p faceSize and @p mipCount mips.
[[nodiscard]] usize probePayloadBytes(ProbeFormat format, u32 faceSize, u32 mipCount) noexcept;

/// Probes of an irradiance volume with @p counts probes per axis (0 when a count is out of range or there
/// are more than kMaxIrradianceProbes).
[[nodiscard]] u32 irradianceProbeCount(const std::array<u32, 3>& counts) noexcept;

/// Bytes of the payload of an irradiance volume of @p probes probes: its SH texels and its distance maps.
[[nodiscard]] usize irradiancePayloadBytes(u32 probes) noexcept;

/// Bytes the payload of @p data must have for its kind, format and sizes.
[[nodiscard]] usize probeDataPayloadBytes(const ProbeData& data) noexcept;

/// True when @p data is consistent: a known kind and format, a finite box and the payload size its fields
/// give. Reflection: a power-of-two face size up to kMaxProbeFaceSize, a mip count within its chain and zero
/// probe counts. Irradiance: Rgba16F, face size kIrradianceDistanceTexels, one mip and probe counts in range.
[[nodiscard]] bool isValidProbeData(const ProbeData& data) noexcept;

/// True when @p data is in its cooked form (cookAssets()): BC6H for a reflection probe, as baked for an
/// irradiance volume.
[[nodiscard]] inline bool isCookedProbeData(const ProbeData& data) noexcept
{
    return data.kind == ProbeKind::Irradiance || data.format == ProbeFormat::BC6H;
}

/// Writes @p data as a `.probes` file: magic `ILPROBES`, version, kind, format, box, fields, payload and an
/// xxhash64 checksum. Fails with ProbeDataError::Invalid when isValidProbeData() is false.
[[nodiscard]] Expected<std::vector<std::byte>, ProbeDataError> encodeProbeData(const ProbeData& data);

/// Reads a `.probes` file written by encodeProbeData(). Never asserts on malformed bytes.
[[nodiscard]] Expected<ProbeData, ProbeDataError> decodeProbeData(std::span<const std::byte> bytes);

} // namespace illusion
