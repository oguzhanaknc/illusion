#pragma once

/// @file
/// Asynchronous asset loading: file reads on a dedicated I/O thread, cache verification, decoding and
/// importing on the Job System, results published on the calling thread by AssetStreamer::update().

#include <illusion/assets/AssetDatabase.hpp>
#include <illusion/assets/AssetFormat.hpp>
#include <illusion/core/Assert.hpp>
#include <illusion/core/AssetState.hpp>
#include <illusion/core/Base.hpp>
#include <illusion/core/EventBus.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace illusion
{

class JobSystem;
class VirtualFileSystem;

namespace detail
{

struct AssetSlotBase
{
    virtual ~AssetSlotBase() = default;
    AssetId id;
    AssetState state = AssetState::Loading; // written only on the thread that calls update()
    std::string error;                      // written by the loader before the slot is published
};

template <class T>
struct AssetSlot : AssetSlotBase
{
    std::optional<T> value; // written by the loader before the slot is published
};

} // namespace detail

/// Shared reference to an asynchronously loaded asset. Copies refer to the same asset; the data is freed
/// when the last handle is gone. Read it only on the thread that calls AssetStreamer::update().
template <class T>
class AssetHandle
{
public:
    /// An empty handle (state Failed, no data).
    AssetHandle() = default;

    /// Wraps a loader slot (used by AssetStreamer).
    explicit AssetHandle(std::shared_ptr<detail::AssetSlot<T>> slot) noexcept
        : m_slot(std::move(slot))
    {
    }

    /// Current state, as of the last AssetStreamer::update().
    [[nodiscard]] AssetState state() const noexcept { return m_slot ? m_slot->state : AssetState::Failed; }

    /// True once the asset is loaded.
    [[nodiscard]] bool ready() const noexcept { return state() == AssetState::Ready; }

    /// The loaded asset, or nullptr unless ready().
    [[nodiscard]] const T* get() const noexcept { return ready() ? &*m_slot->value : nullptr; }

    /// The loaded asset. The handle must be ready() (asserted); use get() when that is not known.
    [[nodiscard]] const T& value() const
    {
        ILL_ASSERT(ready(), "AssetHandle::value() on an asset that is not loaded");
        return *m_slot->value;
    }

    /// Why loading failed (empty otherwise).
    [[nodiscard]] const std::string& error() const noexcept
    {
        static const std::string kNone;
        return m_slot && m_slot->state == AssetState::Failed ? m_slot->error : kNone;
    }

    /// Id of the asset (empty for an empty handle).
    [[nodiscard]] AssetId id() const noexcept { return m_slot ? m_slot->id : AssetId{}; }

    /// True if the handle refers to an asset.
    [[nodiscard]] explicit operator bool() const noexcept { return m_slot != nullptr; }

    /// Handles are equal when they refer to the same request.
    friend bool operator==(const AssetHandle& a, const AssetHandle& b) noexcept
    {
        return a.m_slot == b.m_slot;
    }

private:
    std::shared_ptr<detail::AssetSlot<T>> m_slot;
};

/// Turns the bytes of a file into an asset of type T for AssetStreamer::loadFile(). Runs on the Job
/// System, so it must be safe to call from any thread. Returns std::nullopt (and sets @p error) on failure.
template <class T>
using AssetFileDecoder = std::function<std::optional<T>(std::vector<std::byte>&& bytes, std::string& error)>;

/// How AssetStreamer::reload() treats the import cache.
enum class AssetReloadMode : u8
{
    IfChanged, ///< Use cache entries whose sources (the file, its import settings sidecar) are unchanged.
    Reimport,  ///< Delete the cache entries of the file's current requests first, so it imports from source.
};

/// A file changed and was reloaded through AssetStreamer::reload(): caches that made assets from it request
/// them again (published on AssetStreamer::events()).
struct AssetReloadedEvent
{
    std::string path;                                  ///< Normalized virtual path of the file.
    AssetId asset;                                     ///< Id of the file (AssetId::fromPath(path)).
    AssetReloadMode mode = AssetReloadMode::IfChanged; ///< Reimport: caches also skip their derived entries
                                                       ///< (see AssetStreamer::loadCooked()).
};

/// Result of AssetStreamer::loadCooked().
struct CookedAsset
{
    std::optional<AssetFile> file; ///< The cache entry, when it exists and its sources are unchanged.
    /// On a miss, the current sources (the file and its import settings sidecar, with their content hashes)
    /// to record in the entry given to AssetStreamer::storeCooked(); empty if the file cannot be read.
    std::vector<AssetDependency> sources;
};

/// Creation parameters of an AssetStreamer.
struct AssetStreamerDesc
{
    std::string cacheMount = "cache"; ///< Mount for the import cache; empty disables caching.
    /// Check cached files against their sources (development). False trusts the cache, for shipped games
    /// that mount a cooked archive without sources.
    bool verifySources = true;
};

/// Loads images, models and fonts in the background through the import cache (see AssetDatabase).
///
/// File reads and cache writes run on one dedicated I/O thread, so Jobs never block on files. Cache
/// verification, deserialization and image imports run on the Job System. Model imports (only when a
/// model is not cached yet) run on the I/O thread because they read their buffers and images while
/// parsing. Request and update from one thread (typically the main thread).
class AssetStreamer : NonCopyable
{
public:
    /// Starts the I/O thread. @p files and @p jobs must outlive the streamer.
    AssetStreamer(VirtualFileSystem& files, JobSystem& jobs, AssetStreamerDesc desc = {});

    /// Stops the I/O thread and waits for running jobs; unfinished loads stay in the Loading state.
    ~AssetStreamer();

    /// Requests the image at @p virtualPath. Requests for the same path and settings share a handle.
    [[nodiscard]] AssetHandle<Image> loadImage(std::string_view virtualPath,
                                               const ImageImportSettings& settings = {});

    /// Requests the model (.gltf, .glb, .fbx) at @p virtualPath. Requests for the same path share a handle.
    [[nodiscard]] AssetHandle<ModelData> loadModel(std::string_view virtualPath);

    /// Requests the font at @p virtualPath (.ttf, .otf), baked with the settings of its import settings
    /// sidecar on the Job System unless the import cache has it. Requests for the same path share a handle.
    [[nodiscard]] AssetHandle<Font> loadFont(std::string_view virtualPath);

    /// Requests the file at @p virtualPath and turns it into a T with @p decode on the Job System, for
    /// asset types that other modules define (audio clips, for example). The import cache is not used.
    /// @p decoderName identifies the decoder, its settings and T: requests with the same path and name
    /// share a handle (and @p decode of later requests is not called).
    template <class T>
    [[nodiscard]] AssetHandle<T> loadFile(std::string_view virtualPath, std::string_view decoderName,
                                          AssetFileDecoder<T> decode)
    {
        auto slot = requestFile(
            virtualPath, decoderName, std::make_shared<detail::AssetSlot<T>>(),
            [decode = std::move(decode)](std::vector<std::byte>&& bytes, detail::AssetSlotBase& base) {
                auto& typed = static_cast<detail::AssetSlot<T>&>(base);
                typed.value = decode(std::move(bytes), typed.error);
                return typed.value.has_value();
            });
        return AssetHandle<T>(std::static_pointer_cast<detail::AssetSlot<T>>(std::move(slot)));
    }

    /// Requests the import cache entry of an asset that the caller makes from the file @p virtualPath itself,
    /// typically on the GPU (the renderer's baked environments): @p importKey names the maker, its version
    /// and settings (it must not contain '|'), @p type and @p version the payload. The handle becomes Ready
    /// with CookedAsset::file on a hit (sources verified as for imports), and Ready without a file but with
    /// the current CookedAsset::sources on a miss; make the asset and pass them to storeCooked(). It fails
    /// only for an invalid path. With AssetReloadMode::Reimport the entry is not used (always a miss, for a
    /// forced rebuild). Requests with the same path and key share a handle (Reimport requests never do).
    [[nodiscard]] AssetHandle<CookedAsset> loadCooked(std::string_view virtualPath,
                                                      std::string_view importKey, AssetType type, u32 version,
                                                      AssetReloadMode mode = AssetReloadMode::IfChanged);

    /// Writes @p file as the cache entry that loadCooked() finds for @p virtualPath and @p importKey, on the
    /// I/O thread. Ignored without a cache mount, for an invalid path or when @p file has no dependencies.
    void storeCooked(std::string_view virtualPath, std::string_view importKey, const AssetFile& file);

    /// Forgets the requests for the file @p virtualPath, whatever their import settings or decoder, so the
    /// next request reads the file again (and reimports it when the import cache is stale). Handles given
    /// out before keep their data. Returns the number of requests forgotten.
    u32 invalidate(std::string_view virtualPath);

    /// Calls invalidate() and publishes an AssetReloadedEvent on events(), so that caches holding assets made
    /// from the file request them again. Call it when a file or its import settings sidecar changed on disk;
    /// the editor does it for every file in its `asset.changed` event. With AssetReloadMode::Reimport the
    /// import cache entries of the file's current requests are deleted first (before any later load reads
    /// them), so the next requests import from source even though nothing changed. Returns false (and
    /// publishes nothing) for an invalid path.
    bool reload(std::string_view virtualPath, AssetReloadMode mode = AssetReloadMode::IfChanged);

    /// The streamer's events (AssetReloadedEvent), published on the thread that calls reload().
    [[nodiscard]] EventBus& events() noexcept;

    /// Publishes finished loads (their handles become Ready or Failed). Call once per frame. Returns the
    /// number of loads published.
    u32 update();

    /// Requests not yet published by update().
    [[nodiscard]] u32 pending() const noexcept;

    /// Calls update() until every request is published (for loading screens, tools and tests).
    void waitIdle();

    /// Cache hits, imports and cache writes so far.
    [[nodiscard]] AssetDatabaseStatistics statistics() const noexcept;

    /// The Job System the streamer runs on (for work that callers do on loaded assets).
    [[nodiscard]] JobSystem& jobs() const noexcept;

private:
    using FileDecoder = std::function<bool(std::vector<std::byte>&&, detail::AssetSlotBase&)>;

    std::shared_ptr<detail::AssetSlotBase> requestFile(std::string_view virtualPath,
                                                       std::string_view decoderName,
                                                       std::shared_ptr<detail::AssetSlotBase> slot,
                                                       FileDecoder decode);

    struct Impl;
    std::unique_ptr<Impl> m_impl;
};

} // namespace illusion
