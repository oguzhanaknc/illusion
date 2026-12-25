#include "Budget.hpp"

#include <illusion/render/Shadows.hpp>

#include <random>
#include <vector>

using namespace illusion;

// Budget roughly 5-10x a desktop result; see Budget.hpp.
ILL_BENCHMARK("render/shadow-caster-volumes-10k", 2'000'000.0)
{
    // Four cascades and a lamp for one view, then every caster of a town against all of them.
    std::mt19937 random(11);
    std::uniform_real_distribution<f32> across(-100.0f, 100.0f);
    std::uniform_real_distribution<f32> radius(0.2f, 4.0f);
    std::vector<Sphere> casters;
    for (u32 i = 0; i < 10'000; ++i)
    {
        casters.push_back(
            Sphere{Vec3(across(random), 0.1f * across(random), across(random)), radius(random)});
    }
    const Mat4 view = glm::lookAt(Vec3(0.0f, 1.7f, 5.0f), Vec3(0.0f, 1.5f, -10.0f), Vec3(0.0f, 1.0f, 0.0f));
    const Mat4 projection = perspectiveReversedZ(1.0471976f, 16.0f / 9.0f, 0.1f);
    const Vec3 sun = glm::normalize(Vec3(0.4f, -0.7f, 0.3f));
    const ShadowSettings settings;
    bench.batch(1).unit("frame").run("caster volumes of 4 cascades and a lamp, 10k casters", [&] {
        const ShadowCascades cascades = computeShadowCascades(view, projection, sun, settings);
        const ShadowCasterVolume lamp = pointCasterVolume(view, projection, Vec3(0.3f, 1.4f, 4.3f), 13.0f);
        u32 kept = 0;
        for (u32 c = 0; c < cascades.count; ++c)
        {
            const ShadowCasterVolume volume = directionalCasterVolume(
                view, projection, cascades.cascades[c].splitNear, cascades.cascades[c].splitFar, sun);
            for (const Sphere& caster : casters)
            {
                kept += volume.intersects(caster, 0.1f) ? 1u : 0u;
            }
        }
        for (const Sphere& caster : casters)
        {
            kept += lamp.intersects(caster, 0.1f) ? 1u : 0u;
        }
        ankerl::nanobench::doNotOptimizeAway(kept);
    });
}
