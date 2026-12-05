#include <illusion/render/ProbeRefreshService.hpp>
#include <illusion/render/SceneRenderer.hpp>

#include <algorithm>

namespace illusion
{

void ProbeRefreshQueue::refreshAll() noexcept
{
    m_all = true;
    m_count = 0;
}

void ProbeRefreshQueue::refresh(Entity entity) noexcept
{
    if (m_all || std::ranges::find(entities(), entity) != entities().end())
    {
        return;
    }
    if (m_count == kCapacity)
    {
        refreshAll();
        return;
    }
    m_entities[m_count++] = entity;
}

void ProbeRefreshQueue::clear() noexcept
{
    m_all = false;
    m_count = 0;
}

void ProbeRefreshQueue::applyTo(SceneRenderer& renderer) const
{
    if (m_all)
    {
        renderer.refreshReflectionProbes();
        return;
    }
    for (const Entity entity : entities())
    {
        renderer.refreshReflectionProbe(entity);
    }
}

ProbeRefreshService::~ProbeRefreshService() = default;

void ProbeRefreshService::refreshReflectionProbes()
{
    m_queue.refreshAll();
}

void ProbeRefreshService::refreshReflectionProbe(Entity entity)
{
    m_queue.refresh(entity);
}

} // namespace illusion
