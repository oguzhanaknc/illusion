// Clears a rectangle of a shadow map: a triangle over the whole target at the farthest depth, cut by the scissor.

[shader("vertex")]
float4 vertexMain(uint vertexId: SV_VertexID) : SV_Position
{
    const float2 clip = float2(float((vertexId << 1) & 2), float(vertexId & 2)) * 2.0 - 1.0;
    return float4(clip, 1.0, 1.0);
}
