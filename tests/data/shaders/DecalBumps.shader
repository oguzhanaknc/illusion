// A decal shader for the renderer's tests (TestDecals.cpp) that writes the normal only: ridges along the decal's
// u axis over the whole box.

[Decal("Normal")]
struct Parameters
{
    [Default(6)] float ridges;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const float slope = sin(input.uv.x * p.ridges * 6.2831853) * 0.8;
    SurfaceOutput output = defaultSurface();
    output.normal = normalize(float3(slope, 0.0, 1.0));
    return output;
}
