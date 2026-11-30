// A decal shader for the renderer's tests (TestDecals.cpp) that writes occlusion, roughness and metallic only: a
// polished metal square.

[Decal("ORM")]
struct Parameters
{
    [Default(0.1)] float roughness;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    SurfaceOutput output = defaultSurface();
    output.occlusion = 0.6;
    output.roughness = p.roughness;
    output.metallic = 1.0;
    return output;
}
