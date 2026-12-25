#include "Budget.hpp"
#include "GrassPlacement.hpp"

#include <cmath>

using namespace illusion;

// Budget roughly 5-10x a desktop result; see Budget.hpp.
ILL_BENCHMARK("render/grass-placement-64", 50'000.0)
{
    // What the CPU does for the grass of a frame: 64 patches of ground around a turning camera.
    const Mat4 projection = perspectiveReversedZ(1.0471976f, 16.0f / 9.0f, 0.1f);
    f32 yaw = 0.0f;
    bench.batch(1).unit("frame").run("64 grounds around a turning camera", [&] {
        yaw += 0.01f;
        const Vec3 eye(3.0f, 1.7f, -2.0f);
        const Mat4 view =
            glm::lookAt(eye, eye + Vec3(std::cos(yaw), -0.1f, std::sin(yaw)), Vec3(0.0f, 1.0f, 0.0f));
        u64 cells = 0;
        f32 expected = 0.0f;
        for (u32 i = 0; i < 64; ++i)
        {
            const Vec2 corner(static_cast<f32>(i % 8) * 20.0f - 80.0f,
                              static_cast<f32>(i / 8) * 20.0f - 80.0f);
            const GrassArea ground{corner, corner + Vec2(20.0f)};
            const f32 reach = grassReach(12.0f, 60.0f);
            expected += grassInView(12.0f, 15.0f, reach, ground.area(), ground.distance(Vec2(eye.x, eye.z)),
                                    grassBehind(projection, eye.y));
            const GrassGrid grid =
                grassGrid(grassViewArea(view, projection, eye, reach, 0.5f).intersection(ground),
                          1.0f / std::sqrt(12.0f));
            cells += u64{grid.count.x} * grid.count.y;
        }
        ankerl::nanobench::doNotOptimizeAway(cells);
        ankerl::nanobench::doNotOptimizeAway(grassRoomFactor(expected, 131072));
    });
}
