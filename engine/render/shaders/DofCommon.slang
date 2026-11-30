// Shared definitions of the depth of field passes (docs/adr/0067-cinematic-post-effects.md): the thin-lens
// circle of confusion in dioptres, as circleOfConfusion() in CinematicEffects.cpp computes it, and the
// bokeh sample pattern of the gather. Circles of confusion are signed radii in full-resolution pixels:
// negative in front of the focus, positive behind it.

#include "PostCommon.slang"

// The focus is never closer than this multiple of the focal length (kMinFocusOverFocalLength).
static const float kMinFocusOverFocalLength = 1.01;
// Side of a tile of the largest circles of confusion, in full-resolution pixels.
static const uint kDofTileSize = 16;

// Inverse view distance of the pixel at `uv` with reversed-Z depth `depth`: 0 for the sky.
float dioptresAt(float2 uv, float depth)
{
    const float4 position = mul(g_post.inverseProjection, float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, depth, 1.0));
    return max(-position.w / position.z, 0.0);
}

// Focus distance `dioptres` kept beyond the focal length.
float clampFocusDioptres(float dioptres)
{
    return min(max(dioptres, 0.0), 1.0 / (g_post.dofLens.x * kMinFocusOverFocalLength));
}

// Signed circle of confusion radius in pixels at `depthDioptres` for the focus at `focusDioptres`, before
// the near and far scales.
float circleOfConfusionPixels(float focusDioptres, float depthDioptres)
{
    const float focal = g_post.dofLens.x;
    const float scale = focal * focal / (2.0 * g_post.dofLens.z * g_post.dofLens.y);
    return scale * (focusDioptres - depthDioptres) / (1.0 - focal * focusDioptres) * g_post.dofLens.w;
}

// Point of the gather pattern at grid cell (i, j) of a (2 rings + 1)^2 grid: Shirley's concentric map onto
// the unit disc, then onto the aperture polygon and stretched by the bokeh aspect. `radius` returns the
// cell's ring as a fraction of the outer one: the sample counts when its blur reaches that far.
float2 bokehPoint(int i, int j, float rings, out float radius)
{
    const float a = float(i) / rings;
    const float b = float(j) / rings;
    float r = 0.0;
    float phi = 0.0;
    if (abs(a) > abs(b))
    {
        r = a;
        phi = kPi * 0.25 * (b / a);
    }
    else if (b != 0.0)
    {
        r = b;
        phi = kPi * 0.5 - kPi * 0.25 * (a / b);
    }
    radius = abs(r);
    float2 point = r * float2(cos(phi), sin(phi));
    const float blades = g_post.dofBokeh.x;
    if (blades >= 3.0 && radius > 0.0)
    {
        // Pull the circle in to the polygon inscribed in it, its corners on the circle.
        const float segment = 2.0 * kPi / blades;
        const float theta = atan2(point.y, point.x) - g_post.dofBokeh.y;
        const float t = theta - segment * floor(theta / segment) - segment * 0.5;
        point *= cos(kPi / blades) / cos(t);
    }
    const float aspect = g_post.dofBokeh.z;
    if (aspect >= 1.0)
    {
        point.y /= aspect;
    }
    else
    {
        point.x *= aspect;
    }
    return point;
}
