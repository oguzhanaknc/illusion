#pragma once

// The player's --frame-log: one CSV row per frame with its CPU time and the GPU pass times of the renderer.

#include <illusion/core/Base.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <filesystem>
#include <fstream>
#include <memory>
#include <string>

namespace illusion::detail
{

// One frame of the log. GPU times are the renderer's latest complete measurement (a few frames old).
struct FrameLogRow
{
    u64 frame = 0;
    f64 cpuMs = 0.0;
    RenderGpuTimings gpu;
    u32 drawCalls = 0;
    u64 triangles = 0;
};

// Rows are kept in a fixed buffer and written when it fills and at close(), so a frame never allocates.
class FrameLog
{
public:
    static constexpr usize kBufferRows = 1024;

    // Opens (truncates) the file and writes the header; false if it cannot be opened.
    [[nodiscard]] bool open(const std::filesystem::path& path);
    [[nodiscard]] bool isOpen() const noexcept { return m_file.is_open(); }
    void add(const FrameLogRow& row);
    // Writes the buffered rows and closes the file; false if a write failed.
    [[nodiscard]] bool close();

    // The CSV header line, without a line break.
    [[nodiscard]] static const char* header() noexcept;

private:
    void flush();

    std::ofstream m_file;
    std::unique_ptr<FrameLogRow[]> m_rows;
    std::string m_line;
    usize m_count = 0;
};

} // namespace illusion::detail
