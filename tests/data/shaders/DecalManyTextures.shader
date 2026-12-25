// A decal shader for the renderer's tests (TestDecals.cpp) with more than eight textures: it paints the sum of all,
// of which only the last is not black by default.

[Decal("BaseColor")]
struct Parameters
{
    [Texture("black", "color")] Texture2DSlot texture0;
    [Texture("black", "color")] Texture2DSlot texture1;
    [Texture("black", "color")] Texture2DSlot texture2;
    [Texture("black", "color")] Texture2DSlot texture3;
    [Texture("black", "color")] Texture2DSlot texture4;
    [Texture("black", "color")] Texture2DSlot texture5;
    [Texture("black", "color")] Texture2DSlot texture6;
    [Texture("black", "color")] Texture2DSlot texture7;
    [Texture("white", "color")] Texture2DSlot texture8;
};

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    SurfaceOutput output = defaultSurface();
    output.baseColor = sampleTexture(input, p.texture0, input.uv).rgb +
                       sampleTexture(input, p.texture1, input.uv).rgb +
                       sampleTexture(input, p.texture2, input.uv).rgb +
                       sampleTexture(input, p.texture3, input.uv).rgb +
                       sampleTexture(input, p.texture4, input.uv).rgb +
                       sampleTexture(input, p.texture5, input.uv).rgb +
                       sampleTexture(input, p.texture6, input.uv).rgb +
                       sampleTexture(input, p.texture7, input.uv).rgb +
                       sampleTexture(input, p.texture8, input.uv).rgb;
    return output;
}
