// The passes of material shaders (ADR 0063). ShaderCompiler compiles illusion/Surface.slang, the `.shader`
// source and this file once per variant, with the entry points vertexMain and fragmentMain and the defines
//   ILLUSION_PASS_FORWARD, ILLUSION_PASS_FORWARD_BINDLESS, ILLUSION_PASS_DEPTH_PREPASS,
//   ILLUSION_PASS_SHADOW_CASTER, ILLUSION_PASS_MOTION_VECTORS or ILLUSION_PASS_ENTITY_IDS: the pass;
//   ILLUSION_ALPHA_MASK or ILLUSION_ALPHA_BLEND: the alpha mode (neither: opaque);
//   ILLUSION_WORLD_OFFSET: the shader has worldOffset();
//   ILLUSION_MATERIAL_PARAMETERS: Parameters has fields;
//   ILLUSION_PARAMETER_PADDING: 32-bit words that pad Parameters to 256 bytes in a structured buffer;
//   ILLUSION_MATERIAL_TEXTURES: the textures a bound pass binds, 8 or 16 (MaterialTextures.slang);
//   ILLUSION_SHADING_MODEL: the ShadingModel value (ShaderAsset.hpp);
//   ILLUSION_TERRAIN: a terrain shader (ADR 0074): the vertex stage places CDLOD patch vertices on the tile's
//   heightmap instead of transforming the mesh's; its masked variants cut the tile's holes.
// Vertex input is the engine's Vertex plus the colour stream (MaterialVaryings.slang); the space-0 bindings are
// those of ForwardBindings.slang or, for shadow casters, the shadow pass's. Material bindings: bound passes take
// the parameter block at b0 and the textures of MaterialTextures.slang in space 1; bindless passes read the
// material's record from t11 of space 0 by the instance's material index, the textures from the descriptor array of
// space 1 and the texture arrays from the one of space 2, both indexed by texture slot. SceneRenderer.cpp and
// RenderResources.cpp must match. The opaque and masked
// variants of the prepasses write the receiver mask of decals (the instance's decal layers, ADR 0066) into the
// target after their others, which SceneRenderer leaves out when it draws no decals; their forward variants
// blend the decal buffer into the surface before it is lit.

#include "Surface.slang"
#include "MaterialVaryings.slang"

// The forward passes of the Water shading model (5, kShadingModelWater), the only ones that look behind a surface.
#if ILLUSION_SHADING_MODEL == 5 && (defined(ILLUSION_PASS_FORWARD) || defined(ILLUSION_PASS_FORWARD_BINDLESS))
#define ILLUSION_SHADES_WATER 1
#endif

#if defined(ILLUSION_PASS_SHADOW_CASTER)

struct ShadowPush
{
    uint instanceOffset;
    uint cascade; // shadow view: a cascade, or kMaxShadowCascades + 6 * point shadow slot + face
};

ConstantBuffer<ViewConstants> g_view : register(b0, space0);
StructuredBuffer<InstanceData> g_instances : register(t0, space0);
[[vk::push_constant]] ConstantBuffer<ShadowPush> g_push;

#else

#include "../ForwardLighting.slang"
#include "../ScreenSpaceReflections.slang"
#include "../ContactShadows.slang"
#if defined(ILLUSION_SHADES_WATER)
#include "../WaterShading.slang"
#endif

#endif

#if defined(ILLUSION_PASS_FORWARD_BINDLESS)

#if !defined(ILLUSION_PARAMETER_PADDING)
#error "the bindless pass needs ILLUSION_PARAMETER_PADDING"
#endif

// One record of 272 bytes per material: its sampler, then its parameters padded to 256 bytes.
struct MaterialRecord
{
    uint4 header; // x: index into g_materialSamplers (wrap modes)
#if defined(ILLUSION_MATERIAL_PARAMETERS)
    Parameters parameters;
#endif
#if ILLUSION_PARAMETER_PADDING > 0
    uint padding[ILLUSION_PARAMETER_PADDING];
#endif
};

StructuredBuffer<MaterialRecord> g_materialTable : register(t11, space0);
SamplerState g_materialSamplers[9] : register(s2, space0);
Texture2D g_textures[] : register(t0, space1);
Texture2DArray g_textureArrays[] : register(t0, space2);

// The material varies per instance inside one multi-draw, hence the non-uniform indexing.
float4 illusionSampleTexture(uint material, Texture2DSlot texture, float2 uv)
{
    const uint samplerIndex = g_materialTable[material].header.x;
    return g_textures[NonUniformResourceIndex(texture)].Sample(g_materialSamplers[NonUniformResourceIndex(samplerIndex)],
                                                               uv);
}

float4 illusionSampleTextureLevel(uint material, Texture2DSlot texture, float2 uv, float level)
{
    const uint samplerIndex = g_materialTable[material].header.x;
    return g_textures[NonUniformResourceIndex(texture)].SampleLevel(
        g_materialSamplers[NonUniformResourceIndex(samplerIndex)], uv, level);
}

float4 illusionLoadTexture(uint material, Texture2DSlot texture, int2 texel)
{
    return g_textures[NonUniformResourceIndex(texture)].Load(int3(texel, 0));
}

uint2 illusionTextureSize(uint material, Texture2DSlot texture)
{
    uint2 size;
    g_textures[NonUniformResourceIndex(texture)].GetDimensions(size.x, size.y);
    return size;
}

float4 illusionSampleTextureArray(uint material, Texture2DArraySlot texture, float3 uv)
{
    const uint samplerIndex = g_materialTable[material].header.x;
    return g_textureArrays[NonUniformResourceIndex(texture)].Sample(
        g_materialSamplers[NonUniformResourceIndex(samplerIndex)], uv);
}

float4 illusionSampleTextureArrayGrad(uint material, Texture2DArraySlot texture, float3 uv, float2 dx, float2 dy)
{
    const uint samplerIndex = g_materialTable[material].header.x;
    return g_textureArrays[NonUniformResourceIndex(texture)].SampleGrad(
        g_materialSamplers[NonUniformResourceIndex(samplerIndex)], uv, dx, dy);
}

#else

#if defined(ILLUSION_MATERIAL_PARAMETERS)
ConstantBuffer<Parameters> g_materialParameters : register(b0, space1);
#endif
#include "MaterialTextures.slang"

float4 illusionSampleTexture(uint material, Texture2DSlot texture, float2 uv)
{
    return g_materialTextures[min(texture, kMaxMaterialTextures - 1)].Sample(g_materialSampler, uv);
}

float4 illusionSampleTextureLevel(uint material, Texture2DSlot texture, float2 uv, float level)
{
    return g_materialTextures[min(texture, kMaxMaterialTextures - 1)].SampleLevel(g_materialSampler, uv, level);
}

float4 illusionLoadTexture(uint material, Texture2DSlot texture, int2 texel)
{
    return g_materialTextures[min(texture, kMaxMaterialTextures - 1)].Load(int3(texel, 0));
}

uint2 illusionTextureSize(uint material, Texture2DSlot texture)
{
    uint2 size;
    g_materialTextures[min(texture, kMaxMaterialTextures - 1)].GetDimensions(size.x, size.y);
    return size;
}

float4 illusionSampleTextureArray(uint material, Texture2DArraySlot texture, float3 uv)
{
    return g_materialTextureArrays[min(texture, kMaxMaterialTextureArrays - 1)].Sample(g_materialSampler, uv);
}

float4 illusionSampleTextureArrayGrad(uint material, Texture2DArraySlot texture, float3 uv, float2 dx, float2 dy)
{
    return g_materialTextureArrays[min(texture, kMaxMaterialTextureArrays - 1)].SampleGrad(g_materialSampler, uv, dx,
                                                                                           dy);
}

#endif

Parameters illusionMaterialParameters(uint material)
{
#if defined(ILLUSION_MATERIAL_PARAMETERS) && defined(ILLUSION_PASS_FORWARD_BINDLESS)
    return g_materialTable[material].parameters;
#elif defined(ILLUSION_MATERIAL_PARAMETERS)
    return g_materialParameters;
#else
    Parameters none;
    return none;
#endif
}

#if defined(ILLUSION_WORLD_OFFSET)
float3 materialOffset(InstanceData instance, float3 origin, float3 world, float3 normal, float2 uv, float time)
{
    WorldOffsetInput input;
    input.worldPosition = world;
    input.objectOrigin = origin;
    input.normal = normal;
    input.uv = uv;
    input.time = time;
    input.customData = instanceCustomData(instance);
    input.material = instance.extra.x;
    return worldOffset(input);
}
#endif

#if defined(ILLUSION_TERRAIN)
// Quads along the edge of the CDLOD patch (kTerrainPatchQuads in TerrainData.hpp).
static const float kTerrainPatchQuads = 32.0;

// Column @p c of the instance's normal matrix as SceneRenderer.cpp writes it for terrain nodes: 0 the tile's
// corner and size, 1 the height minimum, range, resolution and level, 2 the morph start, end and height.
float4 terrainColumn(InstanceData instance, uint c)
{
    return float4(instance.normalMatrix[0][c], instance.normalMatrix[1][c], instance.normalMatrix[2][c],
                  instance.normalMatrix[3][c]);
}

// Height (0 to 1, from red and green as the high and low byte) and normal (blue and alpha as X and Z) of one
// texel of a tile's height texture.
float4 terrainTexel(uint material, Texture2DSlot heights, int2 texel)
{
    const float4 raw = illusionLoadTexture(material, heights, texel);
    const float height = (round(raw.r * 255.0) * 256.0 + round(raw.g * 255.0)) / 65535.0;
    const float2 xz = raw.ba * 2.0 - 1.0;
    return float4(height, xz.x, sqrt(saturate(1.0 - dot(xz, xz))), xz.y);
}

// The bilinear height and normal of the tile at texel position @p position; the split height is never
// filtered by the sampler. Whole texel positions read their texel unchanged, so that nodes sharing a vertex
// agree to the bit.
float4 terrainSample(uint material, Texture2DSlot heights, float2 position, float resolution)
{
    const float last = resolution - 1.0;
    const float2 base = clamp(floor(position), 0.0, last);
    const float2 f = saturate(position - base);
    const int2 texel = int2(base);
    const int2 next = int2(min(base + 1.0, last));
    const float4 a = terrainTexel(material, heights, texel);
    const float4 b = terrainTexel(material, heights, int2(next.x, texel.y));
    const float4 c = terrainTexel(material, heights, int2(texel.x, next.y));
    const float4 d = terrainTexel(material, heights, next);
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

struct TerrainVertex
{
    float3 world;
    float3 normal;
    float2 uv;
};

// The terrain vertex stage (ADR 0074): the patch vertex at @p patch (X and Z in [0, 1]) of the node placed by
// the instance's world matrix, morphed towards the next coarser grid by its distance to @p camera, on the
// tile's heightmap. Vertices are placed by their texel position in the tile, so that a vertex shared by two
// nodes (or a node and its fully morphed neighbour) lands on the same point.
TerrainVertex terrainVertex(InstanceData instance, float3 patch, float3 camera)
{
    const float4 tile = terrainColumn(instance, 0);
    const float4 range = terrainColumn(instance, 1);
    const float4 morph = terrainColumn(instance, 2);
    const float3 origin = mul(instance.world, float4(0.0, 0.0, 0.0, 1.0)).xyz;
    const float size = length(mul(instance.world, float4(1.0, 0.0, 0.0, 0.0)).xyz);
    const uint material = instance.extra.x;
    const Texture2DSlot heights = illusionMaterialParameters(material).heights;
    const float last = range.z - 1.0;
    const float spacing = max(tile.w, 1e-6) / last;
    const float2 nodeTexel = round((origin.xz - tile.xz) / spacing);
    const float step = round(size / spacing) / kTerrainPatchQuads;
    float2 grid = round(patch.xz * kTerrainPatchQuads);
    float2 texel = nodeTexel + grid * step;
    // terrainLodDistance() in TerrainLod.hpp: horizontal, with the camera's height above the terrain's range.
    const float2 offset = camera.xz - (tile.xz + texel * spacing);
    const float lodDistance = sqrt(dot(offset, offset) + morph.z * morph.z);
    const float k = saturate((lodDistance - morph.x) / max(morph.y - morph.x, 1e-3));
    // Odd grid vertices slide onto their even neighbours: fully morphed, the patch is the next level's grid.
    grid -= frac(grid * 0.5) * 2.0 * k;
    texel = nodeTexel + grid * step;
    const float4 sample = terrainSample(material, heights, texel, range.z);
    TerrainVertex vertex;
    vertex.world = float3(tile.x + texel.x * spacing, tile.y + range.x + sample.x * range.y, tile.z + texel.y * spacing);
    vertex.normal = normalize(sample.yzw);
    vertex.uv = texel / last;
    return vertex;
}

#if defined(ILLUSION_ALPHA_MASK)
// True if tile UV @p uv lies on a hole: the holes texture has one texel per quad, black at holes. The UV is the
// texel position over the quads per edge, so the quad is its whole part at the texture's size.
bool terrainHole(uint material, float2 uv)
{
    const Texture2DSlot holes = illusionMaterialParameters(material).holes;
    const float2 size = float2(illusionTextureSize(material, holes));
    const int2 quad = int2(clamp(floor(uv * size), 0.0, size - 1.0));
    return illusionLoadTexture(material, holes, quad).r < 0.5;
}
#endif
#endif

[shader("vertex")]
VertexOutput vertexMain(VertexInput input, uint vertexId: SV_VertexID, uint instanceId: SV_InstanceID,
                        uint firstInstance: SV_StartInstanceLocation)
{
#if defined(ILLUSION_PASS_SHADOW_CASTER)
    const InstanceData instance = g_instances[g_push.instanceOffset + instanceId];
    const float3 previousPosition = input.position;
#else
    // Multi-draw indirect passes each draw's draw-list offset as its first instance; single draws pass it as a
    // push constant. Skinned draws bind their vertices at an offset and start at vertex 0, so the vertex ID is
    // the vertex's index in the instance's range.
    const InstanceData instance = g_instances[g_drawList[g_push.instanceOffset + firstInstance + instanceId]];
    const float3 previousPosition = (g_push.flags & kForwardSkinned) != 0u
                                        ? g_previousPositions[g_push.previousVertex + vertexId].xyz
                                        : input.position;
#endif
#if defined(ILLUSION_TERRAIN)
    // Terrain does not move: the previous position is the current one, and motion comes from the camera.
    const TerrainVertex terrain = terrainVertex(instance, input.position, g_view.cameraPosition.xyz);
    float4 world = float4(terrain.world, 1.0);
    float4 previousWorld = world;
    const float3 normal = terrain.normal;
#else
    float4 world = mul(instance.world, float4(input.position, 1.0));
    float4 previousWorld = mul(instance.previousWorld, float4(previousPosition, 1.0));
    const float3 normal = mul((float3x3)instance.normalMatrix, input.normal);
#endif
#if defined(ILLUSION_WORLD_OFFSET)
    // Every pass moves the vertices alike, so depth, shadows and motion vectors agree with the colour.
    const float3 origin = mul(instance.world, float4(0.0, 0.0, 0.0, 1.0)).xyz;
    const float3 previousOrigin = mul(instance.previousWorld, float4(0.0, 0.0, 0.0, 1.0)).xyz;
    world.xyz += materialOffset(instance, origin, world.xyz, normal, input.uv, g_view.windGusts.w);
    previousWorld.xyz +=
        materialOffset(instance, previousOrigin, previousWorld.xyz, normal, input.uv, g_view.windHistory.x);
#endif
    VertexOutput output;
#if defined(ILLUSION_PASS_SHADOW_CASTER)
    if (g_push.cascade < kMaxShadowCascades)
    {
        output.position = mul(g_view.cascades[g_push.cascade].viewProjection, world);
    }
    else
    {
        const uint face = g_push.cascade - kMaxShadowCascades;
        output.position = mul(g_view.pointShadows[face / kPointShadowFaces].faces[face % kPointShadowFaces], world);
    }
#else
    output.position = mul(g_view.viewProjection, world);
#endif
    output.worldPosition = world.xyz;
    output.normal = normal;
#if defined(ILLUSION_TERRAIN)
    output.tangent = float4(normalize(float3(1.0, 0.0, 0.0) - normal * normal.x), 1.0);
    output.uv = terrain.uv;
    output.color = float4(1.0, 1.0, 1.0, 1.0);
    output.customData = float4(0.0, 0.0, 0.0, 0.0);
#else
    output.tangent = float4(mul((float3x3)instance.world, input.tangent.xyz), input.tangent.w);
    output.uv = input.uv;
    output.color = input.color;
    output.customData = instanceCustomData(instance);
#endif
    output.material = instance.extra.x;
    output.entity = instance.extra.yz;
    output.lod = instance.extra.w;
    output.currentClip = mul(g_view.unjitteredViewProjection, world);
    output.previousClip = mul(g_view.previousViewProjection, previousWorld);
    return output;
}

// The surface function's input for one pixel; tangents come from screen-space derivatives without vertex
// tangents.
SurfaceInput surfaceInput(VertexOutput input, bool frontFace)
{
    float3 n = normalize(input.normal);
    if (!frontFace)
    {
        n = -n;
    }
    float3 t;
    float3 b;
    if (input.tangent.w != 0.0)
    {
        t = normalize(input.tangent.xyz - n * dot(n, input.tangent.xyz));
        b = cross(n, t) * input.tangent.w;
    }
    else
    {
        const float3 dp1 = ddx(input.worldPosition);
        const float3 dp2 = ddy(input.worldPosition);
        const float2 duv1 = ddx(input.uv);
        const float2 duv2 = ddy(input.uv);
        const float3 dp2perp = cross(dp2, n);
        const float3 dp1perp = cross(n, dp1);
        t = dp2perp * duv1.x + dp1perp * duv2.x;
        b = dp2perp * duv1.y + dp1perp * duv2.y;
        const float invMax = rsqrt(max(max(dot(t, t), dot(b, b)), 1e-12));
        t *= invMax;
        b *= -invMax; // UV origin is top-left
#if defined(ILLUSION_SHADES_WATER)
        // Ripples need a frame on meshes without UVs too: world X, or Z where the surface faces along X.
        if (dot(cross(t, b), cross(t, b)) < 1e-8)
        {
            const float3 axis = abs(n.x) < 0.9 ? float3(1.0, 0.0, 0.0) : float3(0.0, 0.0, 1.0);
            t = normalize(axis - n * dot(n, axis));
            b = cross(n, t);
        }
#endif
    }
    SurfaceInput surface;
    surface.worldPosition = input.worldPosition;
    surface.normal = n;
    surface.tangent = t;
    surface.bitangent = b;
    surface.uv = input.uv;
    surface.color = input.color;
    surface.viewDirection = g_view.effects.z > 0.5 ? -g_view.cameraForward.xyz
                                                   : normalize(g_view.cameraPosition.xyz - input.worldPosition);
    surface.time = g_view.windGusts.w;
    surface.customData = input.customData;
    surface.frontFace = frontFace;
#if defined(ILLUSION_SHADES_WATER)
    surface.waterDepth = frontFace ? waterDepthAt(input.worldPosition, n, input.position.xy) : kNoWaterBed;
#else
    surface.waterDepth = kNoWaterBed;
#endif
    surface.material = input.material;
    return surface;
}

// True if the pixel is not drawn: cut by the alpha mask (on terrain: on a hole of its tile, whatever the
// opacity), or left to the other level of a cross-fade.
bool discarded(VertexOutput input, SurfaceOutput surface)
{
#if defined(ILLUSION_ALPHA_MASK) && defined(ILLUSION_TERRAIN)
    if (terrainHole(input.material, input.uv))
    {
        return true;
    }
#elif defined(ILLUSION_ALPHA_MASK)
    if (surface.opacity < surface.opacityMask)
    {
        return true;
    }
#endif
    return lodFadeDiscard(input.lod, input.position.xy);
}

// discarded() in the passes that do not shade: terrain cuts its holes without running surface().
bool prepassDiscarded(VertexOutput input, bool frontFace)
{
#if defined(ILLUSION_TERRAIN)
    return discarded(input, defaultSurface());
#else
    return discarded(input, surface(surfaceInput(input, frontFace)));
#endif
}

#if defined(ILLUSION_PASS_FORWARD) || defined(ILLUSION_PASS_FORWARD_BINDLESS)

// The world-space normal of @p output in the tangent frame of @p surfaceIn.
float3 shadingNormal(SurfaceInput surfaceIn, SurfaceOutput output)
{
    return normalize(surfaceIn.tangent * output.normal.x + surfaceIn.bitangent * output.normal.y +
                     surfaceIn.normal * output.normal.z);
}

#if !defined(ILLUSION_ALPHA_BLEND)
// Blends the decals of pixel @p position into @p output and the world normal @p normal (ADR 0066). The depth
// test, equal to the prepass, makes the decal buffer's pixel this surface's.
void applyDecals(float2 position, inout SurfaceOutput output, inout float3 normal)
{
    const int3 pixel = int3(int2(position), 0);
    const float4 baseColor = g_decalBaseColor.Load(pixel);
    const float4 decalNormal = g_decalNormal.Load(pixel);
    const float4 orm = g_decalOrm.Load(pixel);
    output.baseColor = output.baseColor * baseColor.a + baseColor.rgb;
    const float cover = 1.0 - decalNormal.a;
    if (cover > 0.5 / 255.0)
    {
        const float3 decoded = (decalNormal.rgb / cover) * 2.0 - 1.0;
        normal = normalize(lerp(normal, decoded, cover));
    }
    output.occlusion = output.occlusion * orm.a + orm.r;
    output.roughness = output.roughness * orm.a + orm.g;
    output.metallic = output.metallic * orm.a + orm.b;
}
#endif

#if defined(ILLUSION_SHADES_WATER)
// The light that reaches the viewer from behind the water surface, and how much of it the surface lets through.
struct WaterLight
{
    WaterColumn column;
    float3 radiance; // from what lies behind, and scattered by the water; the lights add theirs
    float share;     // of it that passes the surface
    float3 bed;      // the part of what lies behind that the lights reach through the water, for the caustics
    float3 bedPosition;
    float bedLuminance; // of what lies there, before the water takes its part
    float direct;    // luminance of the light on the bed that ripples can gather: that of the brightest sun, unshadowed
    float around;    // and of all other light
    uint sun;        // that sun's index
};

float waterLuminance(float3 color)
{
    return dot(color, float3(0.2126, 0.7152, 0.0722));
}

// Counts the light of the sun @p i of irradiance @p irradiance on the bed. Of several only the brightest is gathered;
// the shadows do not count for which that is, or the lines would jump at their edges.
void countSun(inout WaterLight water, float3 side, uint i, float3 toLight, float3 irradiance)
{
    const float light = waterLuminance(irradiance) * saturate(dot(side, toLight));
    if (light > water.direct)
    {
        water.around += water.direct;
        water.direct = light;
        water.sun = i;
    }
    else
    {
        water.around += light;
    }
}

// Prepares @p surface (whose albedo becomes the foam's) and @p output's water for the frame's lights and returns the
// light of the surroundings on the surface: what it mirrors and the lit foam.
float3 waterSurroundings(VertexOutput input, SurfaceInput surfaceIn, SurfaceOutput output, float roughness,
                         inout Surface surface, out WaterLight water)
{
    const float3 side = surfaceIn.normal;
    const float3 view = surface.view;
    const float2 pixel = input.position.xy;
    const float foam = saturate(output.foam);
    // Ripples that would mirror the view into the water lean back until they mirror the horizon.
    const float3 mirrored = aboveSurface(reflect(-view, surface.normal), side);
    surface.normal = normalize(mirrored + view);
    surface.bentNormal = surface.normal;
    surface.albedo *= foam;
    surface.f0 = kWaterF0.xxx;
    const float cosine = max(dot(surface.normal, view), 1e-3);
    const float3 ambient = waterAmbient(surface.position, side, view);
    water.bed = float3(0.0, 0.0, 0.0);
    water.bedPosition = surface.position;
    water.bedLuminance = 0.0;
    water.direct = 0.0;
    water.around = kPi * waterLuminance(ambient);
    water.sun = 0u;
    const float4 reflection = waterReflection(surface.position, side, mirrored, roughness, pixel);

    water.column.scattering = max(output.scattering, 0.0);
    water.column.extinction = max(output.absorption, 0.0) + water.column.scattering;
    if (!surfaceIn.frontFace)
    {
        // From below: the world above within a cone of 49 degrees, and around it the water, mirrored.
        water.column.distance = 0.0;
        water.column.viewCosine = 0.0;
        const float3 outside = refract(-view, surface.normal, kWaterIor);
        const float reflectance = reflectanceFromBelow(cosine, -dot(outside, surface.normal));
        WaterColumn depths = water.column;
        depths.distance = kNoWaterBed;
        depths.viewCosine = 0.5;
        const float3 below = 2.0 * kPi * ambient * waterScatter(depths, 0.6);
        water.radiance = lerp(below, reflection.rgb, reflection.a) * reflectance;
        if (reflectance < 1.0)
        {
            water.radiance += lookThrough(surface.position, side, outside, kWaterLookup, pixel).radiance * (1.0 - reflectance);
        }
        water.share = 1.0 - foam;
        return surface.albedo * ambient;
    }

    const float3 bent = refract(-view, surface.normal, 1.0 / kWaterIor);
    const float3 direction = normalize(lerp(-view, bent, saturate(output.refraction)));
    const float down = max(-dot(direction, side), 0.05);
    const WaterView seen =
        lookThrough(surface.position, side, direction, min(surfaceIn.waterDepth / down, kWaterLookup), pixel);
    water.column.distance = seen.distance;
    water.column.viewCosine = down;
    // Light passes the water twice, down to the bed and up along the view.
    water.bed = seen.radiance * exp(-water.column.extinction * seen.distance * (1.0 + down));
    water.bedPosition = seen.position;
    water.bedLuminance = waterLuminance(seen.radiance);
    // The sky over the whole hemisphere, as one light at its mean height.
    water.radiance = 2.0 * kPi * ambient * waterScatter(water.column, 0.6);
    const float2 brdf = g_brdfLut.SampleLevel(g_clampSampler, float2(cosine, roughness), 0.0).xy;
    water.share = (1.0 - kWaterF0 * brdf.x - brdf.y) * (1.0 - foam);
    return environmentLighting(surface, roughness, 1.0, reflection);
}
#endif

// Lit colour of @p output with the world normal @p normal: image-based light, the frame's lights and shadows,
// then emission, a debug view (ViewConstants::effects.y) and, for blended surfaces, the fog.
float3 shadeSurface(VertexOutput input, SurfaceInput surfaceIn, SurfaceOutput output, float3 normal)
{
    const float metallic = saturate(output.metallic);
    const float roughness = clamp(output.roughness, 0.045, 1.0);
    const float3 baseColor = max(output.baseColor, 0.0);
    const float3 emission = max(output.emission, 0.0);
    Surface surface;
    surface.albedo = baseColor * (1.0 - metallic);
    surface.f0 = lerp(float3(0.04, 0.04, 0.04), baseColor, metallic);
    surface.alpha = roughness * roughness;
    surface.normal = normal;
    surface.view = surfaceIn.viewDirection;
    surface.position = input.worldPosition;
    // The thinner the surface, the more light passes to its other side (TwoSidedFoliage) or wraps around it
    // (Subsurface), tinted by the subsurface colour.
    const float transmission = saturate(1.0 - output.thickness);
    surface.transmission = float4(saturate(output.subsurfaceColor) * transmission, transmission);
    surface.scatter = float4(saturate(output.subsurfaceColor), transmission);
    surface.coat = float4(surfaceIn.normal, saturate(output.clearCoat));
    surface.coatRoughness = clamp(output.clearCoatRoughness, 0.045, 1.0);
    // Light reaches translucent surfaces from behind too, which moves their shadow test to the lit side.
    const bool translucent =
        (kShadingModel == kShadingModelTwoSidedFoliage || kShadingModel == kShadingModelSubsurface) &&
        transmission > 0.0;
    float ambientOcclusion = saturate(output.occlusion);
    surface.bentNormal = normal;
    surface.irradianceAverage = 0.0;
    if ((g_push.flags & 1u) != 0u && g_view.effects.x > 0.5)
    {
        const float4 screenOcclusion = g_ambientOcclusion.Load(int3(int2(input.position.xy), 0));
        ambientOcclusion *= screenOcclusion.w;
        if (dot(screenOcclusion.xyz, screenOcclusion.xyz) > 0.25)
        {
            // Fades to the normal as the visibility reaches one, so that unoccluded light is not occluded.
            surface.bentNormal = normalize(lerp(normal, normalize(screenOcclusion.xyz), 1.0 - screenOcclusion.w));
        }
    }
    float3 color;
    if (kShadingModel == kShadingModelUnlit)
    {
        color = baseColor;
    }
    else
    {
        float4 reflection = float4(0.0, 0.0, 0.0, 0.0);
        if ((g_push.flags & 1u) != 0u)
        {
            reflection =
                screenSpaceReflection(input.worldPosition, surface.normal, surface.view, roughness, input.position.xy);
        }
#if defined(ILLUSION_SHADES_WATER)
        WaterLight water;
        color = waterSurroundings(input, surfaceIn, output, roughness, surface, water);
#else
        color = environmentLighting(surface, roughness, ambientOcclusion, reflection);
#endif
        // Contact shadows read the depth copy of opaque surfaces, which blended ones are not part of.
        const bool contactShadows = (g_push.flags & 1u) != 0u && g_view.contactShadows.x > 0.5;
        const uint shadowedLight = uint(g_view.shadow.y);
        for (uint i = 0; i < g_view.directionalCount; ++i)
        {
            const DirectionalLightData light = g_view.directional[i];
            float visibility = 1.0;
            if (i == shadowedLight)
            {
                visibility = shadowVisibility(input.worldPosition,
                                              receiverNormal(surfaceIn.normal, -light.direction.xyz, translucent),
                                              input.position.xy);
            }
            if (contactShadows && light.direction.w > 0.5 && visibility > 0.0 &&
                dot(surfaceIn.normal, -light.direction.xyz) > 0.0)
            {
                visibility *= directionalContactShadow(input.worldPosition, surfaceIn.normal, -light.direction.xyz,
                                                       input.position.xy);
            }
            color += shade(surface, -light.direction.xyz, light.color.rgb * visibility);
#if defined(ILLUSION_SHADES_WATER)
            water.radiance += waterScatteredLight(water.column, surfaceIn.normal, -light.direction.xyz,
                                                  light.color.rgb * visibility);
            countSun(water, surfaceIn.normal, i, -light.direction.xyz, light.color.rgb);
#endif
        }
        const float viewDepth = dot(input.worldPosition - g_view.cameraPosition.xyz, g_view.cameraForward.xyz);
        const uint2 list =
            clusterLights(g_lightGrid, clusterIndex(input.position.xy * g_view.fogScreen.xy, viewDepth));
        for (uint k = 0; k < list.y; ++k)
        {
            const LocalLightData light = g_localLights[g_lightGrid[list.x + k]];
            float3 toLight;
            float attenuation = localLightAttenuation(light, input.worldPosition, 1e-4, toLight);
            const uint shadowSlot = uint(light.color.w);
            if (shadowSlot > 0u && attenuation > 0.0)
            {
                attenuation *= pointShadowVisibility(shadowSlot - 1u, input.worldPosition,
                                                     receiverNormal(surfaceIn.normal, toLight, translucent),
                                                     input.position.xy);
            }
            if (attenuation > 0.0)
            {
                const float lightDistance = sqrt(max(dot(toLight, toLight), 1e-8));
                const float3 direction = toLight / lightDistance;
                if (contactShadows && light.params.y > 0.5 && dot(surfaceIn.normal, direction) > 0.0)
                {
                    attenuation *=
                        contactShadow(input.worldPosition, surfaceIn.normal, direction, lightDistance, input.position.xy);
                }
                color += shade(surface, direction, light.color.rgb * attenuation);
#if defined(ILLUSION_SHADES_WATER)
                water.radiance += waterScatteredLight(water.column, surfaceIn.normal, direction,
                                                      light.color.rgb * attenuation);
                water.around += waterLuminance(light.color.rgb * attenuation) * saturate(dot(surfaceIn.normal, direction));
#endif
            }
        }
#if defined(ILLUSION_SHADES_WATER)
        const float pixelSize = max(length(ddx(input.worldPosition)), length(ddy(input.worldPosition)));
        if (output.caustics > 0.0 && water.direct > 0.0)
        {
            const float3 toSun = -g_view.directional[water.sun].direction.xyz;
            // The bed may lie in a shadow that the surface above it is not in.
            const float sunlight =
                water.direct *
                (water.sun == shadowedLight ? shadowVisibility(water.bedPosition, surfaceIn.normal, input.position.xy)
                                            : 1.0);
            const float light = bedCaustics(water.bedPosition, input.worldPosition, surfaceIn.normal, toSun,
                                            output.causticsSize, output.causticsTime, pixelSize);
            // What is brighter than white under this light glows by itself.
            const float reflected =
                saturate((sunlight + water.around) / max(kPi * water.bedLuminance, 1e-4));
            water.bed *= max(1.0 + output.caustics * reflected * sunlight / max(sunlight + water.around, 1e-4) *
                                       (light - 1.0),
                             0.0);
        }
        color += (water.radiance + water.bed) * water.share;
#endif
    }
    color += emission;

    switch (uint(g_view.effects.y))
    {
    case 1: color = baseColor + emission; break;
    case 2: color = baseColor; break;
    case 3: color = surface.normal * 0.5 + 0.5; break;
    case 4: color = roughness.xxx; break;
    case 5: color = metallic.xxx; break;
    case 6: color = ambientOcclusion.xxx; break;
    case 7:
    {
        const float distance = dot(input.worldPosition - g_view.cameraPosition.xyz, g_view.cameraForward.xyz);
        const float3 colors[4] = {float3(1, 0.2, 0.2), float3(0.2, 1, 0.2), float3(0.2, 0.2, 1), float3(1, 1, 0.2)};
        color = float3(0.2, 0.2, 0.2);
        for (uint c = 0; c < uint(g_view.shadow.x); ++c)
        {
            if (distance <= g_view.cascades[c].params.x)
            {
                color = colors[c];
                break;
            }
        }
        break;
    }
    case 8: color = float3(motionVector(input) * 8.0 + 0.5, 0.5); break;
    case 9:
    {
        const float3 levels[4] = {float3(0.2, 0.9, 0.2), float3(0.95, 0.9, 0.2), float3(1.0, 0.55, 0.1),
                                  float3(0.95, 0.15, 0.15)};
        color = levels[min((input.lod >> kLodFadeLevelShift) & 0xFu, 3u)] * (0.35 + 0.65 * baseColor);
        break;
    }
    case 11:
    {
        // Lights in the cluster: black none, then blue, green, yellow, red at 32 or more.
        const float viewDepth = dot(input.worldPosition - g_view.cameraPosition.xyz, g_view.cameraForward.xyz);
        const float count = float(
            clusterLights(g_lightGrid, clusterIndex(input.position.xy * g_view.fogScreen.xy, viewDepth)).y);
        const float t = saturate(count / 32.0);
        color = count < 0.5 ? float3(0.0, 0.0, 0.0)
                            : saturate(float3(t * 2.0 - 0.5, 1.5 - abs(t * 2.0 - 1.0) * 2.0, 1.0 - t * 2.0)) *
                                  (0.25 + 0.75 * saturate(dot(surface.normal, float3(0.3, 0.8, 0.5)) * 0.5 + 0.5));
        break;
    }
    case 12:
    {
        // Reflection probes covering the point: dark grey none, green one, yellow two, red three or more.
        uint covering = 0u;
        for (uint probeIndex = 0; probeIndex < uint(g_view.probes.x); ++probeIndex)
        {
            const ReflectionProbeData probe = g_reflectionProbes[probeIndex];
            const float3 local = mul(probe.worldToBox, float4(input.worldPosition, 1.0)).xyz;
            const float3 toFaces = probe.halfSize.xyz - abs(local);
            covering += min(toFaces.x, min(toFaces.y, toFaces.z)) > 0.0 ? 1u : 0u;
        }
        const float3 levels[4] = {float3(0.15, 0.15, 0.15), float3(0.2, 0.9, 0.3), float3(0.95, 0.9, 0.2),
                                  float3(0.95, 0.2, 0.2)};
        color = levels[min(covering, 3u)] * (0.35 + 0.65 * saturate(dot(surface.normal, float3(0.3, 0.8, 0.5)) * 0.5 + 0.5));
        break;
    }
    case 13:
    {
        // The irradiance volumes' light along the normal; magenta where no volume covers the point.
        VolumeIrradiance volumes;
        volumes.coverage = 0.0;
        if (g_view.volumes.x > 0.5)
        {
            volumes = irradianceVolumes(input.worldPosition, surface.normal, surface.view);
        }
        const float3 volumeLight = volumes.coverage > 0.0 ? irradianceFromTexels(volumes.texels, surface.normal) / kPi
                                                          : float3(0.0, 0.0, 0.0);
        color = volumeLight + float3(0.4, 0.0, 0.4) * (1.0 - volumes.coverage);
        break;
    }
    }
    if ((g_push.flags & 2u) != 0u && uint(g_view.effects.y) == 0u)
    {
        const float viewDepth = dot(input.worldPosition - g_view.cameraPosition.xyz, g_view.cameraForward.xyz);
        const float4 fog =
            sampleFog(g_fogVolume, g_clampSampler, g_view.fog, input.position.xy * g_view.fogScreen.xy, viewDepth);
        color = color * fog.a + fog.rgb;
    }
    return color;
}

[shader("fragment")]
float4 fragmentMain(VertexOutput input, bool frontFace: SV_IsFrontFace) : SV_Target
{
    const SurfaceInput surfaceIn = surfaceInput(input, frontFace);
    SurfaceOutput output = surface(surfaceIn);
    if (discarded(input, output))
    {
        discard;
    }
#if !defined(ILLUSION_ALPHA_BLEND)
    if ((g_push.flags & kForwardBackFaceMask) != 0u && !frontFace)
    {
        return float4(0.0, 0.0, 0.0, -1.0);
    }
#endif
    float3 normal = shadingNormal(surfaceIn, output);
#if !defined(ILLUSION_ALPHA_BLEND)
    if (g_view.decals != 0u)
    {
        applyDecals(input.position.xy, output, normal);
    }
#endif
    const float3 color = shadeSurface(input, surfaceIn, output, normal);
#if defined(ILLUSION_ALPHA_BLEND)
    return float4(color, saturate(output.opacity));
#else
    return float4(color, output.opacity);
#endif
}

#elif defined(ILLUSION_PASS_DEPTH_PREPASS) || defined(ILLUSION_PASS_SHADOW_CASTER)

[shader("fragment")]
void fragmentMain(VertexOutput input, bool frontFace: SV_IsFrontFace)
{
#if defined(ILLUSION_ALPHA_MASK)
    if (prepassDiscarded(input, frontFace))
    {
        discard;
    }
#else
    if (lodFadeDiscard(input.lod, input.position.xy))
    {
        discard;
    }
#endif
}

#elif defined(ILLUSION_PASS_MOTION_VECTORS)

struct PrepassMotion
{
    float2 motion : SV_Target0;
    uint mask : SV_Target1; // receiver mask of decals
};

[shader("fragment")]
PrepassMotion fragmentMain(VertexOutput input, bool frontFace: SV_IsFrontFace)
{
#if defined(ILLUSION_ALPHA_MASK)
    if (prepassDiscarded(input, frontFace))
    {
        discard;
    }
#else
    if (lodFadeDiscard(input.lod, input.position.xy))
    {
        discard;
    }
#endif
    PrepassMotion output;
    output.motion = motionVector(input);
    output.mask = input.lod >> kDecalLayerShift;
    return output;
}

#elif defined(ILLUSION_PASS_ENTITY_IDS) && defined(ILLUSION_ALPHA_BLEND)

// Transparent picking treats any nonzero coverage as pickable.
[shader("fragment")]
uint2 fragmentMain(VertexOutput input, bool frontFace: SV_IsFrontFace) : SV_Target0
{
    if (surface(surfaceInput(input, frontFace)).opacity <= 0.0 || lodFadeDiscard(input.lod, input.position.xy))
    {
        discard;
    }
    return input.entity;
}

#elif defined(ILLUSION_PASS_ENTITY_IDS)

struct PrepassIds
{
    float2 motion : SV_Target0;
    uint2 entity : SV_Target1;
    uint mask : SV_Target2; // receiver mask of decals
};

[shader("fragment")]
PrepassIds fragmentMain(VertexOutput input, bool frontFace: SV_IsFrontFace)
{
#if defined(ILLUSION_ALPHA_MASK)
    if (prepassDiscarded(input, frontFace))
    {
        discard;
    }
#else
    if (lodFadeDiscard(input.lod, input.position.xy))
    {
        discard;
    }
#endif
    PrepassIds output;
    output.motion = motionVector(input);
    output.entity = input.entity;
    output.mask = input.lod >> kDecalLayerShift;
    return output;
}

#endif
