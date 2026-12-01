// Reading data files through SceneService (ADR 0068, PLAY-8): whole files of the read-only game mounts go
// into the module's own buffer, from folders in Play mode and from packed archives in the player; every
// failure is returned with a reason, never asserted.

#include "TestSupport.hpp"

#include <illusion/ecs/World.hpp>
#include <illusion/platform/Archive.hpp>
#include <illusion/platform/FileSystem.hpp>
#include <illusion/runtime/SceneLoaderService.hpp>

#include <doctest/doctest.h>

#include <array>
#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

using namespace illusion;

namespace
{

constexpr std::string_view kTuning = R"({ "damage": 12 })";

std::vector<std::byte> bytesOf(std::string_view text)
{
    std::vector<std::byte> bytes(text.size());
    for (usize i = 0; i < text.size(); ++i)
    {
        bytes.at(i) = static_cast<std::byte>(text[i]);
    }
    return bytes;
}

std::string_view textOf(std::span<const std::byte> bytes, u64 size)
{
    return {reinterpret_cast<const char*>(bytes.data()), static_cast<usize>(size)};
}

// The mounts of Play mode: project folders, every one writable in the editor.
struct FolderFixture
{
    test::TempDirectory directory;
    World world;
    VirtualFileSystem files;
    SceneLoaderService service{world, files};
    SceneService& scenes = service;

    FolderFixture()
    {
        for (const char* mount : {"assets", "settings", "user", "cache", "editor"})
        {
            std::filesystem::create_directories(directory.path / mount);
            REQUIRE(files.mount(mount, directory.path / mount, MountAccess::ReadWrite) == FileError::None);
        }
        REQUIRE(files.writeText("assets:/data/tuning.json", kTuning) == FileError::None);
        REQUIRE(files.writeText("assets:/data/empty.json", "") == FileError::None);
        REQUIRE(files.writeText("settings:/game.json", "{}") == FileError::None);
        REQUIRE(files.writeText("user:/profile.json", "{}") == FileError::None);
        REQUIRE(files.writeText("cache:/cooked.bin", "{}") == FileError::None);
        REQUIRE(files.writeText("editor:/layout.json", "{}") == FileError::None);
    }
};

} // namespace

TEST_CASE("fileSize reports the size of files on the assets and settings mounts")
{
    FolderFixture f;
    CHECK(f.scenes.fileSize("assets:/data/tuning.json") == kTuning.size());
    CHECK(f.scenes.lastError().empty());
    CHECK(f.scenes.fileSize("assets:/data/empty.json") == 0u);
    CHECK(f.scenes.fileSize("settings:/game.json") == 2u);
}

TEST_CASE("readFile reads the whole file into a buffer of its size or larger")
{
    FolderFixture f;
    std::vector<std::byte> exact(kTuning.size());
    const std::optional<u64> read = f.scenes.readFile("assets:/data/tuning.json", exact);
    REQUIRE(read == kTuning.size());
    CHECK(textOf(exact, *read) == kTuning);
    CHECK(f.scenes.lastError().empty());

    std::array<std::byte, 64> larger{};
    REQUIRE(f.scenes.readFile("assets:/data/tuning.json", larger) == kTuning.size());
    CHECK(textOf(larger, kTuning.size()) == kTuning);
    CHECK(larger[kTuning.size()] == std::byte{0});

    CHECK(f.scenes.readFile("assets:/data/empty.json", std::span<std::byte>{}) == 0u);
    CHECK(f.scenes.readFile("settings:/game.json", larger) == 2u);
}

TEST_CASE("readFile refuses a buffer smaller than the file and leaves it untouched")
{
    FolderFixture f;
    std::vector<std::byte> small(kTuning.size() - 1, std::byte{0x5a});
    CHECK_FALSE(f.scenes.readFile("assets:/data/tuning.json", small));
    CHECK(f.scenes.lastError().find("tuning.json") != std::string_view::npos);
    CHECK(f.scenes.lastError().find("buffer") != std::string_view::npos);
    for (const std::byte b : small)
    {
        CHECK(b == std::byte{0x5a});
    }

    std::vector<std::byte> large(64);
    REQUIRE(f.scenes.readFile("assets:/data/tuning.json", large));
    CHECK(f.scenes.lastError().empty()); // a success clears the reason
}

TEST_CASE("fileSize and readFile report missing files, directories and malformed paths")
{
    FolderFixture f;
    std::array<std::byte, 16> buffer{};
    for (const std::string_view path :
         {"assets:/data/missing.json", "assets:/data", "assets:/../user/profile.json",
          "assets:\\data\\tuning.json", "assets", "", "settings:/missing.json"})
    {
        INFO(path);
        CHECK_FALSE(f.scenes.fileSize(path));
        CHECK_FALSE(f.scenes.lastError().empty());
        CHECK_FALSE(f.scenes.readFile(path, buffer));
        CHECK_FALSE(f.scenes.lastError().empty());
    }
    CHECK_FALSE(f.scenes.fileSize("assets:/data/missing.json"));
    CHECK(f.scenes.lastError().find("NotFound") != std::string_view::npos);
    CHECK_FALSE(f.scenes.fileSize("assets:/data"));
    CHECK(f.scenes.lastError().find("directory") != std::string_view::npos);
}

TEST_CASE("fileSize and readFile refuse the user, cache, editor and unknown mounts")
{
    FolderFixture f;
    std::array<std::byte, 16> buffer{};
    for (const std::string_view path : {"user:/profile.json", "cache:/cooked.bin", "editor:/layout.json",
                                        "game:/tuning.json", "assetsx:/data/tuning.json"})
    {
        INFO(path);
        CHECK_FALSE(f.scenes.fileSize(path));
        CHECK(f.scenes.lastError().find("assets: and settings:") != std::string_view::npos);
        CHECK_FALSE(f.scenes.readFile(path, buffer));
        CHECK(f.scenes.lastError().find("assets: and settings:") != std::string_view::npos);
    }
}

TEST_CASE("fileSize and readFile read the packed archives of the player")
{
    test::TempDirectory directory;
    const std::vector<ArchiveInput> assets{{"data/tuning.json", bytesOf(kTuning)}, {"data/empty.json", {}}};
    const std::vector<ArchiveInput> settings{{"game.json", bytesOf("{}")}};
    REQUIRE(writeArchive(directory.path / "assets.illpak", assets) == FileError::None);
    REQUIRE(writeArchive(directory.path / "settings.illpak", settings) == FileError::None);
    REQUIRE(writeArchive(directory.path / "cache.illpak", settings) == FileError::None);

    World world;
    VirtualFileSystem files;
    REQUIRE(files.mountArchive("assets", directory.path / "assets.illpak") == FileError::None);
    REQUIRE(files.mountArchive("settings", directory.path / "settings.illpak") == FileError::None);
    REQUIRE(files.mountArchive("cache", directory.path / "cache.illpak") == FileError::None);
    SceneLoaderService service(world, files);
    SceneService& scenes = service;

    CHECK(scenes.fileSize("assets:/data/tuning.json") == kTuning.size());
    std::array<std::byte, 64> buffer{};
    const std::optional<u64> read = scenes.readFile("assets:/data/tuning.json", buffer);
    REQUIRE(read == kTuning.size());
    CHECK(textOf(buffer, *read) == kTuning);
    CHECK(scenes.readFile("assets:/data/empty.json", buffer) == 0u);
    CHECK(scenes.readFile("settings:/game.json", buffer) == 2u);

    std::array<std::byte, 4> small{};
    CHECK_FALSE(scenes.readFile("assets:/data/tuning.json", small));
    CHECK(scenes.lastError().find("buffer") != std::string_view::npos);
    CHECK_FALSE(scenes.fileSize("assets:/data"));
    CHECK(scenes.lastError().find("directory") != std::string_view::npos);
    CHECK_FALSE(scenes.readFile("assets:/data/missing.json", buffer));
    CHECK(scenes.lastError().find("NotFound") != std::string_view::npos);
    CHECK_FALSE(scenes.readFile("cache:/game.json", buffer));
    CHECK(scenes.lastError().find("assets: and settings:") != std::string_view::npos);
}

TEST_CASE("fileSize and readFile return every failure without asserting")
{
    World world;
    VirtualFileSystem files; // nothing mounted
    SceneLoaderService service(world, files);
    SceneService& scenes = service;
    const test::ScopedAssertCatcher catcher;
    std::array<std::byte, 8> buffer{};
    for (const std::string_view path :
         {"assets:/data/tuning.json", "settings:/game.json", "user:/a", ":", "::/", "assets:/", "assets:"})
    {
        INFO(path);
        std::optional<u64> size;
        CHECK_NOTHROW(size = scenes.fileSize(path));
        CHECK_FALSE(size);
        CHECK_NOTHROW(size = scenes.readFile(path, buffer));
        CHECK_FALSE(size);
        CHECK_FALSE(scenes.lastError().empty());
    }
}
