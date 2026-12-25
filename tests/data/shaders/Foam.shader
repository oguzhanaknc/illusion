// A water material whose surface is covered with foam, for the renderer's tests (TestWater.cpp).

[ShadingModel("Water")]
struct Parameters
{
    [Default(1)] [Range(0, 1)] float cover;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    SurfaceOutput output = defaultSurface();
    output.baseColor = float3(0.7, 0.2, 0.2);
    output.roughness = 0.6;
    output.foam = p.cover;
    return output;
}
