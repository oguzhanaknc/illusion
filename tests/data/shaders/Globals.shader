// Shows value 0 of the scene's ShaderGlobals as its colour and moves by value 7.
[ShadingModel("Unlit")]
struct Parameters
{
};

float3 worldOffset(WorldOffsetInput input)
{
    return shaderGlobal(7).xyz;
}

SurfaceOutput surface(SurfaceInput input)
{
    SurfaceOutput output = defaultSurface();
    output.baseColor = shaderGlobal(0).rgb;
    return output;
}
