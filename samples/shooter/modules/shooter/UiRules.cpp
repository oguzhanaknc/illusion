#include "Ui.hpp"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace shooter
{

namespace
{

constexpr f32 kRadiansToDegrees = 180.0f / std::numbers::pi_v<f32>;

} // namespace

f32 healthFraction(const Health& health) noexcept
{
    return health.max > 0.0f ? std::clamp(health.current / health.max, 0.0f, 1.0f) : 0.0f;
}

f32 compassHeading(const Vec3& forward) noexcept
{
    if (std::abs(forward.x) < 1e-5f && std::abs(forward.z) < 1e-5f)
    {
        return 0.0f;
    }
    f32 degrees = std::atan2(forward.x, -forward.z) * kRadiansToDegrees;
    if (degrees < 0.0f)
    {
        degrees += 360.0f;
    }
    return degrees >= 360.0f ? 0.0f : degrees;
}

u32 compassPoint(f32 heading) noexcept
{
    return static_cast<u32>(std::floor((heading + 22.5f) / 45.0f)) % 8;
}

f32 damageAngle(const Vec3& forward, const Vec3& position, const Vec3& from) noexcept
{
    const f32 forwardLength = std::hypot(forward.x, forward.z);
    const f32 toLength = std::hypot(from.x - position.x, from.z - position.z);
    if (forwardLength < 1e-5f || toLength < 1e-5f)
    {
        return 0.0f;
    }
    const f32 fx = forward.x / forwardLength;
    const f32 fz = forward.z / forwardLength;
    const f32 tx = (from.x - position.x) / toLength;
    const f32 tz = (from.z - position.z) / toLength;
    return std::atan2(tx * -fz + tz * fx, tx * fx + tz * fz);
}

f32 damageOpacity(f32 seconds) noexcept
{
    return std::clamp(1.0f - seconds / kDamageFadeSeconds, 0.0f, 1.0f);
}

bool wantsCursorCapture(const Ui& ui, bool inGame) noexcept
{
    return inGame && ui.screen == Screen::None && !ui.loadingShown && !ui.completeShown && !ui.changing &&
           !ui.leavingToMenu;
}

} // namespace shooter
