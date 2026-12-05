#pragma once

/// @file
/// The host's implementation of ProbeService: a queue of the captures game code asked for, which the host
/// gives to its renderers once per frame.
///
/// @code
/// illusion::ProbeRefreshQueue refreshes;
/// illusion::ProbeRefreshService probeService(refreshes);
/// services.provide<illusion::ProbeService>(probeService);
/// // each frame, after the modules updated and before render():
/// refreshes.applyTo(renderer);
/// refreshes.clear();
/// @endcode

#include <illusion/core/Base.hpp>
#include <illusion/ecs/Entity.hpp>
#include <illusion/render/ProbeService.hpp>

#include <array>
#include <span>

namespace illusion
{

class SceneRenderer;

/// The captures of ReflectionProbes asked for since the last clear(): every probe, or up to kCapacity
/// entities (more than that asks for every probe). No allocation.
class ProbeRefreshQueue
{
public:
    /// Entities the queue remembers before it asks for every probe.
    static constexpr u32 kCapacity = 64;

    /// Asks for every probe.
    void refreshAll() noexcept;
    /// Asks for the probe of @p entity.
    void refresh(Entity entity) noexcept;
    /// Forgets every request.
    void clear() noexcept;

    /// Whether every probe was asked for.
    [[nodiscard]] bool all() const noexcept { return m_all; }
    /// The entities asked for (empty when every probe was).
    [[nodiscard]] std::span<const Entity> entities() const noexcept { return {m_entities.data(), m_count}; }
    /// Whether nothing was asked for.
    [[nodiscard]] bool empty() const noexcept { return !m_all && m_count == 0; }

    /// Asks @p renderer to capture what was asked for (SceneRenderer::refreshReflectionProbes() and
    /// refreshReflectionProbe()); the queue keeps its requests, so other renderers can be served too.
    void applyTo(SceneRenderer& renderer) const;

private:
    std::array<Entity, kCapacity> m_entities{};
    u32 m_count = 0;
    bool m_all = false;
};

/// ProbeService that records every call in a ProbeRefreshQueue, which must outlive it. Created by the host; a
/// shared module that constructs one fails to link, since only the host has the library's code (ADR 0041).
class ProbeRefreshService final : public ProbeService
{
public:
    /// Serves @p queue.
    explicit ProbeRefreshService(ProbeRefreshQueue& queue) noexcept
        : m_queue(queue)
    {
    }
    /// Leaves the queue as it is.
    ~ProbeRefreshService() override;

    /// The queue it serves.
    [[nodiscard]] ProbeRefreshQueue& queue() const noexcept { return m_queue; }

    /// @name ProbeService
    /// @{
    void refreshReflectionProbes() override;
    void refreshReflectionProbe(Entity entity) override;
    /// @}

private:
    ProbeRefreshQueue& m_queue;
};

} // namespace illusion
