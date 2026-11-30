// A decal shader for the renderer's tests (TestDecals.cpp) that writes emission only: a glowing ring.

[Decal("Emission")]
struct Parameters
{
    [Color(0.2, 1, 0.4, 1)] float3 glow;
    [Default(3)] float intensity;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const float radius = length(input.uv - 0.5) * 2.0;
    SurfaceOutput output = defaultSurface();
    output.emission = p.glow * p.intensity * input.color.rgb;
    output.opacity = step(0.6, radius) * step(radius, 0.9);
    return output;
}
