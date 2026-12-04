#include <illusion/core/Assert.hpp>
#include <illusion/core/Profiler.hpp>
#include <illusion/render/FramePacer.hpp>
#include <illusion/render/RenderDevice.hpp>

#include <algorithm>

namespace illusion
{

FramePacer::FramePacer(RenderDevice& device, u32 framesInFlight)
    : m_device(device.device())
    , m_framesInFlight(std::clamp(framesInFlight, 1u, kMaxFramesInFlight))
{
    ILL_ASSERT(framesInFlight >= 1 && framesInFlight <= kMaxFramesInFlight, "framesInFlight must be 1-4");
}

FramePacer::~FramePacer()
{
    for (u32 i = 0; i < m_count; ++i)
    {
        m_device->waitEventQuery(m_queries[(m_first + i) % kMaxFramesInFlight]);
    }
}

void FramePacer::beginFrame()
{
    ILL_PROFILE_SCOPE();
    while (m_count >= m_framesInFlight)
    {
        m_device->waitEventQuery(m_queries[m_first]);
        m_first = (m_first + 1) % kMaxFramesInFlight;
        --m_count;
    }
}

void FramePacer::endFrame()
{
    ILL_ASSERT(m_count < m_framesInFlight, "FramePacer::endFrame() without beginFrame()");
    nvrhi::EventQueryHandle& query = m_queries[(m_first + m_count) % kMaxFramesInFlight];
    if (query)
    {
        m_device->resetEventQuery(query);
    }
    else
    {
        query = m_device->createEventQuery();
    }
    m_device->setEventQuery(query, nvrhi::CommandQueue::Graphics);
    ++m_count;
}

} // namespace illusion
