#include <illusion/assets/Image.hpp>
#include <illusion/assets/ProbeData.hpp>
#include <illusion/core/Hash.hpp>
#include <illusion/core/Serialization.hpp>

#include <array>
#include <bit>
#include <cmath>
#include <cstring>

namespace illusion
{
namespace
{

constexpr std::array<char, 8> kMagic{'I', 'L', 'P', 'R', 'O', 'B', 'E', 'S'};
constexpr usize kChecksumSize = sizeof(u64);
constexpr u32 kVersionWithoutSurfaces = 2; // its u16 of surfaceTexels was reserved, zero

bool finite(f32 value) noexcept
{
    return std::isfinite(value);
}

bool finiteVec3(const Vec3& value) noexcept
{
    return finite(value.x) && finite(value.y) && finite(value.z);
}

} // namespace

usize probeFaceBytes(ProbeFormat format, u32 faceSize, u32 mip) noexcept
{
    const u32 width = mip < 32 && (faceSize >> mip) > 0 ? faceSize >> mip : 1u;
    return format == ProbeFormat::BC6H ? imageLevelSize(ImageFormat::BC6H, width, width)
                                       : static_cast<usize>(width) * width * 8u;
}

usize probePayloadBytes(ProbeFormat format, u32 faceSize, u32 mipCount) noexcept
{
    usize bytes = 0;
    for (u32 mip = 0; mip < mipCount; ++mip)
    {
        bytes += 6u * probeFaceBytes(format, faceSize, mip);
    }
    return bytes;
}

u32 irradianceProbeCount(const std::array<u32, 3>& counts) noexcept
{
    for (const u32 count : counts)
    {
        if (count < kMinIrradianceProbesPerAxis || count > kMaxIrradianceProbesPerAxis)
        {
            return 0;
        }
    }
    const u32 probes = counts[0] * counts[1] * counts[2];
    return probes <= kMaxIrradianceProbes ? probes : 0;
}

usize irradiancePayloadBytes(u32 probes, u32 surfaceTexels) noexcept
{
    constexpr usize kProbeBytes = kIrradianceShTexels * 8u + static_cast<usize>(kIrradianceDistanceTexels) *
                                                                 kIrradianceDistanceTexels * 4u;
    return static_cast<usize>(probes) *
           (kProbeBytes + static_cast<usize>(surfaceTexels) * surfaceTexels * sizeof(ProbeSurface));
}

usize probeDataPayloadBytes(const ProbeData& data) noexcept
{
    return data.kind == ProbeKind::Irradiance
               ? irradiancePayloadBytes(irradianceProbeCount(data.probeCounts), data.surfaceTexels)
               : probePayloadBytes(data.format, data.faceSize, data.mipCount);
}

bool isValidProbeData(const ProbeData& data) noexcept
{
    if (data.format != ProbeFormat::Rgba16F && data.format != ProbeFormat::BC6H)
    {
        return false;
    }
    if (data.kind == ProbeKind::Reflection)
    {
        if (data.faceSize == 0 || data.faceSize > kMaxProbeFaceSize || !std::has_single_bit(data.faceSize) ||
            data.mipCount == 0 || data.mipCount > fullMipCount(data.faceSize, data.faceSize) ||
            data.probeCounts != std::array<u32, 3>{0, 0, 0} || data.surfaceTexels != 0)
        {
            return false;
        }
    }
    else if (data.kind == ProbeKind::Irradiance)
    {
        if (data.format != ProbeFormat::Rgba16F || data.faceSize != kIrradianceDistanceTexels ||
            data.mipCount != 1 || irradianceProbeCount(data.probeCounts) == 0 ||
            (data.surfaceTexels != 0 && data.surfaceTexels != kIrradianceSurfaceTexels))
        {
            return false;
        }
    }
    else
    {
        return false;
    }
    if (!finiteVec3(data.position) || !finiteVec3(data.size) || !finite(data.nearPlane) ||
        !finite(data.rotation.x) || !finite(data.rotation.y) || !finite(data.rotation.z) ||
        !finite(data.rotation.w))
    {
        return false;
    }
    return data.payload.size() == probeDataPayloadBytes(data);
}

Expected<std::vector<std::byte>, ProbeDataError> encodeProbeData(const ProbeData& data)
{
    if (!isValidProbeData(data))
    {
        return unexpected(ProbeDataError::Invalid);
    }
    std::vector<std::byte> bytes;
    bytes.reserve(data.payload.size() + 128);
    BinaryWriter writer(bytes);
    writer.writeBytes(std::as_bytes(std::span(kMagic)));
    writer.write(kProbeDataFormatVersion);
    writer.write(static_cast<u8>(data.kind));
    writer.write(static_cast<u8>(data.format));
    writer.write(static_cast<u16>(data.surfaceTexels));
    writer.write(data.position.x);
    writer.write(data.position.y);
    writer.write(data.position.z);
    writer.write(data.rotation.x);
    writer.write(data.rotation.y);
    writer.write(data.rotation.z);
    writer.write(data.rotation.w);
    writer.write(data.size.x);
    writer.write(data.size.y);
    writer.write(data.size.z);
    writer.write(data.nearPlane);
    writer.write(data.captureLayers);
    writer.write(data.faceSize);
    writer.write(data.mipCount);
    for (const u32 count : data.probeCounts)
    {
        writer.write(count);
    }
    writer.write(static_cast<u64>(data.payload.size()));
    writer.writeBytes(data.payload);
    writer.write(xxhash64(bytes));
    return bytes;
}

Expected<ProbeData, ProbeDataError> decodeProbeData(std::span<const std::byte> bytes)
{
    if (bytes.size() < kMagic.size() || std::memcmp(bytes.data(), kMagic.data(), kMagic.size()) != 0)
    {
        return unexpected(ProbeDataError::NotProbes);
    }
    BinaryReader reader(bytes.subspan(kMagic.size()));
    u32 version = 0;
    if (!reader.read(version))
    {
        return unexpected(ProbeDataError::Truncated);
    }
    if (version != kProbeDataFormatVersion && version != kVersionWithoutSurfaces)
    {
        return unexpected(ProbeDataError::Version);
    }
    ProbeData data;
    u8 kind = 0;
    u8 format = 0;
    u16 surfaceTexels = 0;
    u64 payloadSize = 0;
    reader.read(kind);
    reader.read(format);
    reader.read(surfaceTexels);
    reader.read(data.position.x);
    reader.read(data.position.y);
    reader.read(data.position.z);
    reader.read(data.rotation.x);
    reader.read(data.rotation.y);
    reader.read(data.rotation.z);
    reader.read(data.rotation.w);
    reader.read(data.size.x);
    reader.read(data.size.y);
    reader.read(data.size.z);
    reader.read(data.nearPlane);
    reader.read(data.captureLayers);
    reader.read(data.faceSize);
    reader.read(data.mipCount);
    for (u32& count : data.probeCounts)
    {
        reader.read(count);
    }
    if (!reader.read(payloadSize) || payloadSize > reader.remaining())
    {
        return unexpected(ProbeDataError::Truncated);
    }
    const std::span<const std::byte> payload = reader.view(static_cast<usize>(payloadSize));
    if (reader.remaining() < kChecksumSize)
    {
        return unexpected(ProbeDataError::Truncated);
    }
    if (reader.remaining() > kChecksumSize)
    {
        return unexpected(ProbeDataError::Invalid);
    }
    u64 checksum = 0;
    reader.read(checksum);
    if (checksum != xxhash64(bytes.first(bytes.size() - kChecksumSize)))
    {
        return unexpected(ProbeDataError::Checksum);
    }
    if ((version == kVersionWithoutSurfaces && surfaceTexels != 0) ||
        kind > static_cast<u8>(ProbeKind::Irradiance) || format > static_cast<u8>(ProbeFormat::BC6H))
    {
        return unexpected(ProbeDataError::Invalid);
    }
    data.kind = static_cast<ProbeKind>(kind);
    data.format = static_cast<ProbeFormat>(format);
    data.surfaceTexels = surfaceTexels;
    // Sizes are checked before the payload is copied, so a corrupted size cannot allocate.
    if (data.kind == ProbeKind::Reflection &&
        (data.faceSize == 0 || data.faceSize > kMaxProbeFaceSize || !std::has_single_bit(data.faceSize) ||
         data.mipCount == 0 || data.mipCount > fullMipCount(data.faceSize, data.faceSize)))
    {
        return unexpected(ProbeDataError::Invalid);
    }
    if (data.kind == ProbeKind::Irradiance &&
        (irradianceProbeCount(data.probeCounts) == 0 || data.surfaceTexels > kIrradianceSurfaceTexels))
    {
        return unexpected(ProbeDataError::Invalid);
    }
    if (payloadSize != probeDataPayloadBytes(data))
    {
        return unexpected(ProbeDataError::Invalid);
    }
    data.payload.assign(payload.begin(), payload.end());
    if (!isValidProbeData(data))
    {
        return unexpected(ProbeDataError::Invalid);
    }
    return data;
}

} // namespace illusion
