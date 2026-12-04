// The exported shooter (samples/shooter built by illusion_add_game() as shooter_game) on its packed data: it
// starts in its main menu, runs fixed frames and writes its screenshot, with the sounds, sprites and decal
// materials of its presentation in the packed assets.

#include <illusion/assets/Image.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/platform/Process.hpp>

#include <doctest/doctest.h>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

using namespace illusion;

namespace
{

std::string fileText(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    std::ostringstream buffer;
    buffer << file.rdbuf();
    return buffer.str();
}

std::string text(const std::filesystem::path& path)
{
    const std::u8string utf8 = path.u8string();
    return std::string(utf8.begin(), utf8.end());
}

} // namespace

TEST_CASE("the exported shooter runs its main menu for fixed frames and writes its screenshot")
{
    const std::filesystem::path screenshot = utf8Path(SHOOTER_GAME_CAPTURE);
    const std::filesystem::path user = screenshot.parent_path() / "shooter-user";
    std::error_code code;
    std::filesystem::remove(screenshot, code);
    std::filesystem::remove_all(user, code);
    std::filesystem::create_directories(screenshot.parent_path());

    ProcessOptions options;
    options.executable = utf8Path(SHOOTER_GAME);
    options.arguments = {"--windowed",  "--size",   "480x270",      "--fixed-step",
                         "--frames",    "120",      "--screenshot", text(screenshot),
                         "--user-data", text(user), "--no-dialogs"};
    options.captureOutput = false;
    options.captureError = false;
    Expected<Process, std::string> process = Process::spawn(options);
    REQUIRE_MESSAGE(process.hasValue(), (process ? std::string() : process.error()));
    const std::optional<i32> exit = process->wait(std::chrono::minutes(10));
    REQUIRE(exit.has_value());
    CHECK(*exit == 0);

    const std::string log = fileText(user / "player.log");
    INFO(log);
    // A runner without a sound device logs the audio backend's failed probes; the game runs silent then.
    std::istringstream lines(log);
    for (std::string line; std::getline(lines, line);)
    {
        if (line.find("[ERROR]") != std::string::npos && line.find("[Audio]") == std::string::npos)
        {
            FAIL_CHECK(line);
        }
    }
    std::ifstream file(screenshot, std::ios::binary);
    std::ostringstream buffer;
    buffer << file.rdbuf();
    const std::string bytes = buffer.str();
    std::vector<std::byte> png(bytes.size());
    for (usize i = 0; i < bytes.size(); ++i)
    {
        png[i] = static_cast<std::byte>(bytes[i]);
    }
    const std::optional<Image> image = decodeImage(png, true);
    REQUIRE(image.has_value());
    CHECK(image->width() == 480);
    CHECK(image->height() == 270);
    // The menu draws over the scene: the picture is not one colour.
    const std::span<const std::byte> pixels = image->mip(0);
    usize differing = 0;
    for (usize i = 4; i < pixels.size(); i += 4)
    {
        differing +=
            pixels[i] != pixels[0] || pixels[i + 1] != pixels[1] || pixels[i + 2] != pixels[2] ? 1u : 0u;
    }
    CHECK(differing > pixels.size() / 40);
}

// The frame-time budget of the outpost for a software rasterizer (lavapipe) in a Debug build at this
// size, about three times the 1.3 s CI measured with the level art; a real GPU in Release runs the
// mission at 1080p in about 3 ms (docs/content/en/manual/editor/shooter.md).
constexpr f64 kOutpostMedianBudgetMs = 4000.0;

TEST_CASE("the exported shooter renders the outpost within its frame-time budget while its assets stream")
{
    const std::filesystem::path user = utf8Path(SHOOTER_GAME_CAPTURE).parent_path() / "shooter-frames";
    std::error_code code;
    std::filesystem::remove_all(user, code);

    ProcessOptions options;
    options.executable = utf8Path(SHOOTER_GAME);
    options.arguments = {"--windowed",
                         "--size",
                         "480x270",
                         "--scene",
                         "assets:/scenes/outpost.scene",
                         "--frames",
                         "120",
                         "--frame-stats",
                         "--user-data",
                         text(user),
                         "--frame-log",
                         text(user / "frames.csv"),
                         "--no-dialogs"};
    options.captureOutput = false;
    options.captureError = false;
    Expected<Process, std::string> process = Process::spawn(options);
    REQUIRE_MESSAGE(process.hasValue(), (process ? std::string() : process.error()));
    const std::optional<i32> exit = process->wait(std::chrono::minutes(10));
    REQUIRE(exit.has_value());
    CHECK(*exit == 0);

    const std::string log = fileText(user / "player.log");
    const usize stats = log.find("frame times over 120 frames:");
    REQUIRE_MESSAGE(stats != std::string::npos, log);
    const std::string line = log.substr(stats, log.find('\n', stats) - stats);
    MESSAGE(line);
    const usize median = line.find("median ");
    REQUIRE(median != std::string::npos);
    CHECK(std::stod(line.substr(median + 7)) <= kOutpostMedianBudgetMs);

    // The frame log has its header and one row per frame.
    const std::string frames = fileText(user / "frames.csv");
    CHECK(frames.starts_with("frame,cpu_ms,"));
    CHECK(std::count(frames.begin(), frames.end(), '\n') == 121);
}
