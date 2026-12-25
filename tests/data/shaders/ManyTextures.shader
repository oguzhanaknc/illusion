// An unlit material for the renderer's tests (TestMaterialShaders.cpp) with as many textures as a shader may have:
// 4 x 4 cells over the UVs, each showing one of them, times a texture array that no test fills (white).

[ShadingModel("Unlit")]
struct Parameters
{
    [Texture("white", "color")] Texture2DSlot texture0;
    [Texture("white", "color")] Texture2DSlot texture1;
    [Texture("white", "color")] Texture2DSlot texture2;
    [Texture("white", "color")] Texture2DSlot texture3;
    [Texture("white", "color")] Texture2DSlot texture4;
    [Texture("white", "color")] Texture2DSlot texture5;
    [Texture("white", "color")] Texture2DSlot texture6;
    [Texture("white", "color")] Texture2DSlot texture7;
    [Texture("white", "color")] Texture2DSlot texture8;
    [Texture("white", "color")] Texture2DSlot texture9;
    [Texture("white", "color")] Texture2DSlot texture10;
    [Texture("white", "color")] Texture2DSlot texture11;
    [Texture("white", "color")] Texture2DSlot texture12;
    [Texture("white", "color")] Texture2DSlot texture13;
    [Texture("white", "color")] Texture2DSlot texture14;
    [Texture("black", "color")] Texture2DSlot texture15;
    [TextureArray("color")] Texture2DArraySlot layers;
};

Texture2DSlot cellTexture(Parameters p, uint cell)
{
    switch (cell)
    {
    case 0:
        return p.texture0;
    case 1:
        return p.texture1;
    case 2:
        return p.texture2;
    case 3:
        return p.texture3;
    case 4:
        return p.texture4;
    case 5:
        return p.texture5;
    case 6:
        return p.texture6;
    case 7:
        return p.texture7;
    case 8:
        return p.texture8;
    case 9:
        return p.texture9;
    case 10:
        return p.texture10;
    case 11:
        return p.texture11;
    case 12:
        return p.texture12;
    case 13:
        return p.texture13;
    case 14:
        return p.texture14;
    default:
        return p.texture15;
    }
}

SurfaceOutput surface(SurfaceInput input)
{
    const Parameters p = parameters(input);
    const uint2 cell = min(uint2(saturate(input.uv) * 4.0), uint2(3, 3));
    SurfaceOutput output = defaultSurface();
    output.baseColor = sampleTexture(input, cellTexture(p, cell.y * 4 + cell.x), input.uv).rgb *
                       sampleTextureArray(input, p.layers, input.uv, 0.0).rgb;
    return output;
}
