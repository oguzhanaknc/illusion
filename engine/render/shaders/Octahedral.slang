// Octahedral maps of unit directions onto [-1, 1] squared (Cigolle et al. 2014): z is folded onto the outer
// triangles.

#pragma once

float2 octahedralSignNotZero(float2 v)
{
    return float2(v.x >= 0.0 ? 1.0 : -1.0, v.y >= 0.0 ? 1.0 : -1.0);
}

// Octahedral coordinates in [-1, 1] of the unit direction @p v.
float2 octahedralEncode(float3 v)
{
    const float2 p = v.xy / (abs(v.x) + abs(v.y) + abs(v.z));
    return v.z >= 0.0 ? p : (1.0 - abs(p.yx)) * octahedralSignNotZero(p);
}

// The unit direction of the octahedral coordinates @p e in [-1, 1].
float3 octahedralDecode(float2 e)
{
    float3 v = float3(e, 1.0 - abs(e.x) - abs(e.y));
    if (v.z < 0.0)
    {
        v.xy = (1.0 - abs(v.yx)) * octahedralSignNotZero(v.xy);
    }
    return normalize(v);
}
