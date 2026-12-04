#include "Budget.hpp"
#include "LightClusters.hpp"

#include <illusion/render/SceneRenderer.hpp>

#include <random>
#include <vector>

using namespace illusion;

// Budget roughly 5-10x a desktop result; see Budget.hpp.
ILL_BENCHMARK("render/light-clusters-1024", 2'000'000.0)
{
    // A street of lamps: 1024 lights of 3 to 12 m range spread over 200 x 400 m in front of the camera.
    std::mt19937 random(11);
    std::uniform_real_distribution<f32> across(-100.0f, 100.0f);
    std::uniform_real_distribution<f32> along(-400.0f, 0.0f);
    std::uniform_real_distribution<f32> range(3.0f, 12.0f);
    std::vector<Sphere> lights;
    for (u32 i = 0; i < SceneRenderer::kMaxLocalLights; ++i)
    {
        lights.push_back(Sphere{Vec3(across(random), 2.0f, along(random)), range(random)});
    }
    const Mat4 view = glm::lookAt(Vec3(0.0f, 1.7f, 5.0f), Vec3(0.0f, 1.5f, -10.0f), Vec3(0.0f, 1.0f, 0.0f));
    const Mat4 projection = perspectiveReversedZ(1.0471976f, 16.0f / 9.0f, 0.1f);
    LightClusterBuilder builder(SceneRenderer::kMaxLocalLights);
    bench.batch(1).unit("frame").run("cluster lists of 1024 point lights (32 x 18 x 32 clusters)", [&] {
        builder.build(view, projection, lights);
        ankerl::nanobench::doNotOptimizeAway(builder.indexCount());
    });
}
