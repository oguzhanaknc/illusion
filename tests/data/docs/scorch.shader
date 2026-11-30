// A scorch mark: a ragged patch of soot with embers that glow and cool as the decal ages.
[Decal("BaseColor ORM Emission")]
struct Parameters
{
    [Color(0.05, 0.04, 0.035, 1)] float4 soot;
    [Color(1, 0.35, 0.08, 1)] float3 ember;
    [Default(3)] [Range(0, 10)] float heat;
    [Default(4)] [Range(0.1, 60)] float coolSeconds;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const float2 centered = input.uv * 2.0 - 1.0;
    const float grain = valueNoise(float3(centered * 5.0, float(decalVariant(input))));
    const float body = saturate((1.0 - length(centered)) * 3.0 + (grain - 0.5) * 1.5);
    const float cooling = saturate(1.0 - decalAge(input) / p.coolSeconds);
    SurfaceOutput output = defaultSurface();
    output.baseColor = p.soot.rgb * (0.6 + 0.4 * grain);
    output.occlusion = 1.0 - 0.5 * body;
    output.roughness = 0.85;
    output.emission = p.ember * p.heat * cooling * body * body;
    output.opacity = body * p.soot.a * input.color.a;
    return output;
}
