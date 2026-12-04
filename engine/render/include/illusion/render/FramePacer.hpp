#pragma once

/// @file
/// Frame pacing for loops that render without a Swapchain (the headless editor, offscreen tools).

#include <illusion/core/Base.hpp>

#include <nvrhi/nvrhi.h>

#include <array>

namespace illusion
{

class RenderDevice;

/// Keeps at most a few frames of GPU work in flight. NVRHI keeps a version of a volatile constant buffer
/// for every submitted frame the GPU has not finished (at most 16 per buffer), so a loop that submits
/// without ever waiting runs out of them. Swapchain::beginFrame() paces windowed loops the same way.
class FramePacer : NonCopyable
{
public:
    /// Most frames in flight a pacer allows.
    static constexpr u32 kMaxFramesInFlight = 4;

    /// Paces @p device with @p framesInFlight frames in flight (1 to kMaxFramesInFlight).
    FramePacer(RenderDevice& device, u32 framesInFlight = 2);
    ~FramePacer();

    /// Call before recording a frame: waits until the GPU finished the frame framesInFlight frames ago.
    void beginFrame();
    /// Call after the frame's command lists were executed: marks the end of its GPU work.
    void endFrame();

    /// Frames ended whose GPU work may still run.
    [[nodiscard]] u32 pending() const noexcept { return m_count; }

private:
    nvrhi::IDevice* m_device;
    u32 m_framesInFlight;
    std::array<nvrhi::EventQueryHandle, kMaxFramesInFlight> m_queries{};
    u32 m_first = 0; // oldest pending frame
    u32 m_count = 0;
};

} // namespace illusion
