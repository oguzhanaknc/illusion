#include <illusion/core/Profiler.hpp>
#include <illusion/ecs/Hierarchy.hpp>
#include <illusion/ecs/Transform.hpp>
#include <illusion/ecs/World.hpp>
#include <illusion/render/DecalPool.hpp>

#include <algorithm>
#include <cmath>
#include <vector>

namespace illusion
{

namespace
{

constexpr u32 kNone = ~0u;
constexpr f32 kPi = 3.14159265f;

[[nodiscard]] bool finite(f32 value) noexcept
{
    return std::isfinite(value);
}

[[nodiscard]] bool finite(Vec3 value) noexcept
{
    return std::isfinite(value.x) && std::isfinite(value.y) && std::isfinite(value.z);
}

[[nodiscard]] bool finite(Vec4 value) noexcept
{
    return finite(Vec3(value)) && std::isfinite(value.w);
}

[[nodiscard]] bool finite(const Mat4& value) noexcept
{
    return finite(value[0]) && finite(value[1]) && finite(value[2]) && finite(value[3]);
}

[[nodiscard]] bool within(f32 value, f32 low, f32 high) noexcept
{
    return value >= low && value <= high;
}

[[nodiscard]] bool validSpawn(const DecalSpawn& decal) noexcept
{
    const Vec4 rotation(decal.rotation.x, decal.rotation.y, decal.rotation.z, decal.rotation.w);
    return finite(decal.position) && finite(rotation) && glm::dot(rotation, rotation) > 1e-12f &&
           finite(decal.size) && decal.size.x > 0.0f && decal.size.y > 0.0f && decal.size.z > 0.0f &&
           finite(decal.color) && within(decal.opacity, 0.0f, 1.0f) && finite(decal.lifetime) &&
           decal.lifetime >= 0.0f && finite(decal.fadeInSeconds) && decal.fadeInSeconds >= 0.0f &&
           finite(decal.fadeOutSeconds) && decal.fadeOutSeconds >= 0.0f &&
           within(decal.angleFadeStart, 0.0f, kPi) && within(decal.angleFadeEnd, decal.angleFadeStart, kPi) &&
           within(decal.depthFade, 0.0f, 1.0f);
}

// The weight of @p decal's fades at its current age.
[[nodiscard]] f32 fadeWeight(const PooledDecal& decal) noexcept
{
    const f32 in = decal.fadeInSeconds > 0.0f ? std::min(decal.age / decal.fadeInSeconds, 1.0f) : 1.0f;
    f32 out = 1.0f;
    if (decal.fadingOut)
    {
        out = decal.fadeOutSeconds > 0.0f
                  ? std::clamp(1.0f - (decal.age - decal.fadeOutAge) / decal.fadeOutSeconds, 0.0f, 1.0f)
                  : 0.0f;
    }
    return in * out;
}

} // namespace

struct DecalPool::Impl
{
    Impl(World& owner, const DecalPoolDesc& desc)
        : world(owner)
        , slots(std::clamp(desc.capacity, 1u, kMaxDecalPoolCapacity))
        , previous(slots.size(), kNone)
        , next(slots.size(), kNone)
        , freeSlots(slots.size())
        , resolved(std::clamp(desc.materialCapacity, 1u, kMaxDecalPoolMaterials))
    {
        materials.reserve(resolved.size());
        // Free slots are taken from the back: slot 0 first.
        const auto count = static_cast<u32>(slots.size());
        for (u32 i = 0; i < count; ++i)
        {
            freeSlots[i] = count - 1 - i;
        }
        freeCount = count;
    }

    // The slot index of @p handle while its decal is live.
    [[nodiscard]] u32 find(DecalHandle handle) const noexcept
    {
        if (handle.slot == 0 || handle.slot > slots.size())
        {
            return kNone;
        }
        const PooledDecal& decal = slots[handle.slot - 1];
        return decal.alive && decal.handle.generation == handle.generation ? handle.slot - 1 : kNone;
    }

    void link(u32 slot) noexcept
    {
        previous[slot] = tail;
        next[slot] = kNone;
        if (tail != kNone)
        {
            next[tail] = slot;
        }
        else
        {
            head = slot;
        }
        tail = slot;
    }

    void unlink(u32 slot) noexcept
    {
        if (previous[slot] != kNone)
        {
            next[previous[slot]] = next[slot];
        }
        else
        {
            head = next[slot];
        }
        if (next[slot] != kNone)
        {
            previous[next[slot]] = previous[slot];
        }
        else
        {
            tail = previous[slot];
        }
        previous[slot] = kNone;
        next[slot] = kNone;
    }

    void release(u32 slot) noexcept
    {
        unlink(slot);
        slots[slot].alive = false;
        slots[slot].hidden = false;
        freeSlots[freeCount++] = slot;
        --alive;
    }

    // Places an attached decal on its Entity; false when the Entity or its Transform is gone.
    [[nodiscard]] bool follow(PooledDecal& decal) const
    {
        if (!world.isAlive(decal.attachTo))
        {
            return false;
        }
        const Transform* transform = world.tryGet<Transform>(decal.attachTo);
        if (transform == nullptr)
        {
            return false;
        }
        decal.hidden = world.has<Inactive>(decal.attachTo);
        if (!decal.hidden)
        {
            decal.world = transform->matrix() * decal.attachment;
        }
        return true;
    }

    World& world;
    std::vector<PooledDecal> slots;
    std::vector<u32> previous; // spawn-order list of live slots
    std::vector<u32> next;
    std::vector<u32> freeSlots; // stack; the first freeCount entries are free
    u32 freeCount = 0;
    u32 head = kNone; // oldest live slot
    u32 tail = kNone; // newest live slot
    u32 alive = 0;
    std::vector<AssetRef> materials;
    std::vector<MaterialHandle> resolved; // per material table entry
    u64 spawned = 0;
    u64 evicted = 0;
    u64 retired = 0;
};

DecalPool::DecalPool(World& world, const DecalPoolDesc& desc)
    : m_impl(std::make_unique<Impl>(world, desc))
{
}

DecalPool::~DecalPool() = default;

Expected<DecalMaterial, DecalError> DecalPool::material(const AssetRef& material)
{
    if (material.empty())
    {
        return unexpected(DecalError::InvalidMaterial);
    }
    Impl& impl = *m_impl;
    const auto found = std::find(impl.materials.begin(), impl.materials.end(), material);
    if (found != impl.materials.end())
    {
        return DecalMaterial{static_cast<u32>(found - impl.materials.begin()) + 1};
    }
    if (impl.materials.size() == impl.resolved.size())
    {
        return unexpected(DecalError::TooManyMaterials);
    }
    impl.materials.push_back(material);
    return DecalMaterial{static_cast<u32>(impl.materials.size())};
}

Expected<DecalHandle, DecalError> DecalPool::spawn(const DecalSpawn& decal)
{
    ILL_PROFILE_SCOPE();
    Impl& impl = *m_impl;
    if (decal.material.index == 0 || decal.material.index > impl.materials.size())
    {
        return unexpected(DecalError::UnknownMaterial);
    }
    if (!validSpawn(decal))
    {
        return unexpected(DecalError::InvalidSpawn);
    }
    const Quat rotation = glm::normalize(decal.rotation);
    Mat4 placement = glm::mat4_cast(rotation);
    placement[3] = Vec4(decal.position, 1.0f);
    Mat4 attachment(1.0f);
    if (!decal.attachTo.isNull())
    {
        const Transform* transform =
            impl.world.isAlive(decal.attachTo) ? impl.world.tryGet<Transform>(decal.attachTo) : nullptr;
        if (transform == nullptr)
        {
            return unexpected(DecalError::InvalidAttachment);
        }
        attachment = glm::inverse(transform->matrix()) * placement;
        if (!finite(attachment))
        {
            return unexpected(DecalError::InvalidAttachment);
        }
    }

    if (impl.freeCount == 0)
    {
        impl.release(impl.head);
        ++impl.evicted;
    }
    const u32 slot = impl.freeSlots[--impl.freeCount];
    PooledDecal& target = impl.slots[slot];
    const u32 generation = target.handle.generation + 1;
    target = PooledDecal{};
    target.handle = DecalHandle{slot + 1, generation};
    target.alive = true;
    target.sequence = ++impl.spawned;
    target.material = decal.material;
    target.world = placement;
    target.size = decal.size;
    target.color = decal.color;
    target.opacity = decal.opacity;
    target.lifetime = decal.lifetime;
    target.fadeInSeconds = decal.fadeInSeconds;
    target.fadeOutSeconds = decal.fadeOutSeconds;
    target.sortOrder = decal.sortOrder;
    target.receiverLayers = decal.receiverLayers & kAllDecalLayers;
    target.angleFadeStart = decal.angleFadeStart;
    target.angleFadeEnd = decal.angleFadeEnd;
    target.depthFade = decal.depthFade;
    target.variant = decal.variant;
    target.attachTo = decal.attachTo;
    target.attachment = attachment;
    target.fade = fadeWeight(target);
    if (!target.attachTo.isNull())
    {
        static_cast<void>(impl.follow(target));
    }
    impl.link(slot);
    ++impl.alive;
    return target.handle;
}

Expected<void, DecalError> DecalPool::fadeOut(DecalHandle decal, f32 seconds)
{
    Impl& impl = *m_impl;
    const u32 slot = impl.find(decal);
    if (slot == kNone)
    {
        return unexpected(DecalError::NotFound);
    }
    if (!finite(seconds) || seconds < 0.0f)
    {
        return unexpected(DecalError::InvalidSpawn);
    }
    PooledDecal& target = impl.slots[slot];
    // Continues from the current fade-out weight, so that a second call does not make it jump.
    f32 remaining = 1.0f;
    if (target.fadingOut)
    {
        remaining =
            target.fadeOutSeconds > 0.0f
                ? std::clamp(1.0f - (target.age - target.fadeOutAge) / target.fadeOutSeconds, 0.0f, 1.0f)
                : 0.0f;
    }
    target.fadingOut = true;
    target.fadeOutSeconds = seconds;
    target.fadeOutAge = target.age - (1.0f - remaining) * seconds;
    return {};
}

Expected<void, DecalError> DecalPool::remove(DecalHandle decal)
{
    Impl& impl = *m_impl;
    const u32 slot = impl.find(decal);
    if (slot == kNone)
    {
        return unexpected(DecalError::NotFound);
    }
    impl.release(slot);
    ++impl.retired;
    return {};
}

void DecalPool::clear() noexcept
{
    Impl& impl = *m_impl;
    while (impl.head != kNone)
    {
        impl.release(impl.head);
        ++impl.retired;
    }
}

void DecalPool::update(f32 deltaSeconds)
{
    ILL_PROFILE_SCOPE();
    Impl& impl = *m_impl;
    const f32 step = std::isfinite(deltaSeconds) ? std::max(deltaSeconds, 0.0f) : 0.0f;
    u32 slot = impl.head;
    while (slot != kNone)
    {
        const u32 following = impl.next[slot];
        PooledDecal& decal = impl.slots[slot];
        decal.age += step;
        if (!decal.fadingOut && decal.lifetime > 0.0f && decal.age >= decal.lifetime)
        {
            decal.fadingOut = true;
            decal.fadeOutAge = decal.lifetime;
        }
        decal.fade = fadeWeight(decal);
        const bool finished = decal.fadingOut && decal.fade <= 0.0f;
        if (finished || (!decal.attachTo.isNull() && !impl.follow(decal)))
        {
            impl.release(slot);
            ++impl.retired;
        }
        slot = following;
    }
}

bool DecalPool::isAlive(DecalHandle decal) const noexcept
{
    return m_impl->find(decal) != kNone;
}

u32 DecalPool::aliveCount() const noexcept
{
    return m_impl->alive;
}

u32 DecalPool::capacity() const noexcept
{
    return static_cast<u32>(m_impl->slots.size());
}

std::span<const PooledDecal> DecalPool::slots() const noexcept
{
    return m_impl->slots;
}

std::span<const AssetRef> DecalPool::materials() const noexcept
{
    return m_impl->materials;
}

MaterialHandle DecalPool::resolvedMaterial(DecalMaterial material) const noexcept
{
    const Impl& impl = *m_impl;
    return material.index != 0 && material.index <= impl.materials.size() ? impl.resolved[material.index - 1]
                                                                          : MaterialHandle{};
}

void DecalPool::setResolvedMaterial(DecalMaterial material, MaterialHandle handle) noexcept
{
    Impl& impl = *m_impl;
    if (material.index != 0 && material.index <= impl.materials.size())
    {
        impl.resolved[material.index - 1] = handle;
    }
}

DecalPoolStatistics DecalPool::statistics() const noexcept
{
    const Impl& impl = *m_impl;
    return DecalPoolStatistics{.alive = impl.alive,
                               .materials = static_cast<u32>(impl.materials.size()),
                               .spawned = impl.spawned,
                               .evicted = impl.evicted,
                               .retired = impl.retired};
}

} // namespace illusion
