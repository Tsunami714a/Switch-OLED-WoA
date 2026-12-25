struct VSOut { float4 pos : SV_POSITION; float4 col : COLOR0; float2 uv : TEXCOORD0; };
VSOut main(uint id : SV_VertexID)
{
    float2 p[3] = { float2(-1.0, -1.0), float2(3.0, -1.0), float2(-1.0, 3.0) };
    VSOut o;
    o.pos = float4(p[id], 0.0, 1.0);
    o.col = float4(0.25, 0.5, 0.75, 1.0);
    o.uv = p[id] * 0.5 + 0.5;
    return o;
}
