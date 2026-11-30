// A decal shader for the renderer's tests (TestDecals.cpp) that writes base colour only: a disc of `paint` whose
// coverage falls off towards the box's edge.

[Decal("BaseColor")]
struct Parameters
{
    [Color(0.9, 0.1, 0.1, 1)] float3 paint;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const float radius = length(input.uv - 0.5) * 2.0;
    SurfaceOutput output = defaultSurface();
    output.baseColor = p.paint * input.color.rgb;
    output.opacity = saturate((1.0 - radius) * 4.0);
    return output;
}
