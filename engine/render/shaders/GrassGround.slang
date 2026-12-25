// Draws the ground of a Grass from straight above into its maps (ADR 0076): the height of its uppermost surface,
// and that surface's normal and density of grass. Must match GroundPush in GrassRenderer.cpp.

// Position and normal of the engine's Vertex and the colour stream (white without vertex colours).
struct GroundInput
{
    float3 position : POSITION;
    float3 normal : NORMAL;
    float4 color : COLOR0;
};

struct GroundPush
{
    float4x4 world;
    float4 area;     // xy: smallest X and Z, zw: 1 / size in metres
    float2 height;   // x: lowest height, y: 1 / height range
    uint density;    // GrassDensity: 0 uniform, 1 to 4 the vertex colour channel plus one
    uint padding;
};

[[vk::push_constant]] ConstantBuffer<GroundPush> g_push;

struct GroundVertex
{
    float4 position : SV_Position;
    float height : HEIGHT;
    float density : DENSITY;
    float3 normal : NORMAL;
};

struct GroundTexel
{
    float height : SV_Target0;  // metres
    float4 surface : SV_Target1; // xy: normal X and Z (0.5: none), z: density, w: 1 where there is ground
};

[shader("vertex")]
GroundVertex vertexMain(GroundInput input)
{
    const float3 world = mul(g_push.world, float4(input.position, 1.0)).xyz;
    const float2 uv = (world.xz - g_push.area.xy) * g_push.area.zw;
    GroundVertex output;
    // Texture rows follow Z; the highest surface has the largest depth and wins.
    output.position =
        float4(uv.x * 2.0 - 1.0, 1.0 - uv.y * 2.0, (world.y - g_push.height.x) * g_push.height.y, 1.0);
    output.height = world.y;
    output.density = g_push.density == 0u ? 1.0 : input.color[min(g_push.density - 1u, 3u)];
    // The cofactors of the matrix turn normals like its inverse transpose, whatever its scale; its determinant's
    // sign keeps them outside of mirrored meshes.
    const float3 x = float3(g_push.world[0][0], g_push.world[1][0], g_push.world[2][0]);
    const float3 y = float3(g_push.world[0][1], g_push.world[1][1], g_push.world[2][1]);
    const float3 z = float3(g_push.world[0][2], g_push.world[1][2], g_push.world[2][2]);
    const float side = dot(cross(x, y), z) < 0.0 ? -1.0 : 1.0;
    output.normal =
        side * (cross(y, z) * input.normal.x + cross(z, x) * input.normal.y + cross(x, y) * input.normal.z);
    return output;
}

[shader("fragment")]
GroundTexel fragmentMain(GroundVertex input)
{
    const float3 normal = normalize(input.normal);
    GroundTexel output;
    output.height = input.height;
    // The underside of an open surface carries nothing.
    output.surface = float4(normal.xz * 0.5 + 0.5, normal.y > 0.0 ? saturate(input.density) : 0.0, 1.0);
    return output;
}
