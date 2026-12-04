#include "FrameLog.hpp"

#include <format>
#include <iterator>

namespace illusion::detail
{

const char* FrameLog::header() noexcept
{
    return "frame,cpu_ms,gpu_valid,gpu_shadows_ms,gpu_depth_ms,gpu_ambient_occlusion_ms,gpu_shading_ms,"
           "gpu_post_ms,gpu_skinning_ms,gpu_decals_ms,draw_calls,triangles";
}

bool FrameLog::open(const std::filesystem::path& path)
{
    m_file.open(path, std::ios::binary | std::ios::trunc);
    if (!m_file)
    {
        return false;
    }
    m_rows = std::make_unique<FrameLogRow[]>(kBufferRows);
    m_count = 0;
    m_line.reserve(256);
    m_file << header() << '\n';
    return static_cast<bool>(m_file);
}

void FrameLog::add(const FrameLogRow& row)
{
    if (!m_file.is_open())
    {
        return;
    }
    if (m_count == kBufferRows)
    {
        flush();
    }
    m_rows[m_count++] = row;
}

void FrameLog::flush()
{
    for (usize i = 0; i < m_count; ++i)
    {
        const FrameLogRow& row = m_rows[i];
        const RenderGpuTimings& gpu = row.gpu;
        m_line.clear();
        std::format_to(std::back_inserter(m_line),
                       "{},{:.3f},{},{:.3f},{:.3f},{:.3f},{:.3f},{:.3f},{:.3f},{:.3f},{},{}\n", row.frame,
                       row.cpuMs, gpu.valid ? 1 : 0, gpu.shadows, gpu.depth, gpu.ambientOcclusion,
                       gpu.shading, gpu.post, gpu.skinning, gpu.decals, row.drawCalls, row.triangles);
        m_file << m_line;
    }
    m_count = 0;
}

bool FrameLog::close()
{
    if (!m_file.is_open())
    {
        return true;
    }
    flush();
    const bool written = static_cast<bool>(m_file);
    m_file.close();
    return written;
}

} // namespace illusion::detail
