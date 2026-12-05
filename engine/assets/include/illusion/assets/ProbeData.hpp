#pragma once

/// @file
/// Baked probe data and its `.probes` file (docs/adr/0073-reflection-and-irradiance-probes.md): the
/// prefiltered cube map of a ReflectionProbe as the editor's bake reads it back (RGBA16F), or as BC6H blocks
/// after cooking (cookAssets(), `illusion_pack --cook`), with the probe's box and capture fields at bake
/// time. Plain data and the container's encoder and decoder; no GPU code.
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

#include <cstddef>
#include <span>
#include <string_view>
#include <vector>

namespace illusion
{

/// File extension of baked probe data.
inline constexpr std::string_view kProbeDataExtension = ".probes";

/// Version of the `.probes` container that encodeProbeData() writes and decodeProbeData() reads.
inline constexpr u32 kProbeDataFormatVersion = 1;

/// Import key of the cooked (BC6H) `.probes` files in the import cache (AssetType::Probes): the key that
/// cookAssets() writes and the renderer looks up with AssetStreamer::loadCooked().
inline constexpr std::string_view kProbeDataCookKey = "probes:bc6h:1";

/// Largest face size of a baked reflection probe in texels.
inline constexpr u32 kMaxProbeFaceSize = 2048;

/// What a `.probes` file holds.
enum class ProbeKind : u8
{
    Reflection, ///< The prefiltered cube map of a ReflectionProbe.
};

/// How the texels of a reflection probe's cube map are stored.
enum class ProbeFormat : u8
{
    Rgba16F, ///< Half floats (glm::packHalf4x16), as the bake reads them back.
    BC6H,    ///< Unsigned BC6H blocks, after cooking.
};

/// The baked data of one probe.
///
/// The payload of a reflection probe holds every mip of every face: mips in order, faces in cube map order
/// (+x, -x, +y, -y, +z, -z), rows from the top; a face of mip `m` is `max(faceSize >> m, 1)` texels wide and
/// probeFaceBytes() long. Mip `m` is prefiltered for perceptual roughness `m / (mipCount - 1)`.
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
    std::vector<std::byte> payload;            ///< probePayloadBytes(format, faceSize, mipCount) bytes.
};

/// Why encodeProbeData() or decodeProbeData() rejected data.
enum class ProbeDataError : u8
{
    NotProbes, ///< The magic is missing.
    Version,   ///< Another container version.
    Truncated, ///< The file ends early or a size field is out of range.
    Checksum,  ///< The checksum does not match.
    Invalid,   ///< A value is out of range (kind, format, sizes, non-finite box) or bytes follow the data.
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

/// True when @p data is consistent: a known kind and format, a power-of-two face size up to
/// kMaxProbeFaceSize, a mip count within its chain, a finite box and the payload size these give.
[[nodiscard]] bool isValidProbeData(const ProbeData& data) noexcept;

/// Writes @p data as a `.probes` file: magic `ILPROBES`, version, kind, format, box, fields, payload and an
/// xxhash64 checksum. Fails with ProbeDataError::Invalid when isValidProbeData() is false.
[[nodiscard]] Expected<std::vector<std::byte>, ProbeDataError> encodeProbeData(const ProbeData& data);

/// Reads a `.probes` file written by encodeProbeData(). Never asserts on malformed bytes.
[[nodiscard]] Expected<ProbeData, ProbeDataError> decodeProbeData(std::span<const std::byte> bytes);

} // namespace illusion
