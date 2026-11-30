#include <illusion/render/DecalPoolService.hpp>

namespace illusion
{

DecalPoolService::~DecalPoolService() = default;

Expected<DecalMaterial, DecalError> DecalPoolService::material(const AssetRef& material)
{
    return m_decals.material(material);
}

Expected<DecalHandle, DecalError> DecalPoolService::spawn(const DecalSpawn& decal)
{
    return m_decals.spawn(decal);
}

Expected<void, DecalError> DecalPoolService::fadeOut(DecalHandle decal, f32 seconds)
{
    return m_decals.fadeOut(decal, seconds);
}

Expected<void, DecalError> DecalPoolService::remove(DecalHandle decal)
{
    return m_decals.remove(decal);
}

void DecalPoolService::clear()
{
    m_decals.clear();
}

bool DecalPoolService::isAlive(DecalHandle decal) const
{
    return m_decals.isAlive(decal);
}

u32 DecalPoolService::aliveCount() const
{
    return m_decals.aliveCount();
}

u32 DecalPoolService::capacity() const
{
    return m_decals.capacity();
}

} // namespace illusion
