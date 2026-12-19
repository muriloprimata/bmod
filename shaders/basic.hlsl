cbuffer Frame : register(b0) { float4x4 viewProj; float4 sunDir; float4 eye; };
cbuffer Obj   : register(b1) { float4x4 world; };
cbuffer Mat   : register(b2) { float4 baseColor; float4 flags; }; // x=alpha mask, y=alpha blend
struct VSIn  { float3 pos : POSITION; float3 nrm : NORMAL; float2 uv : TEXCOORD0; };
struct VSOut { float4 sv : SV_POSITION; float3 n : TEXCOORD1; float2 uv : TEXCOORD0; };
Texture2D tex : register(t0);
SamplerState smp : register(s0);
VSOut VS(VSIn i) {
    VSOut o;
    float4 w = mul(world, float4(i.pos, 1));
    o.sv = mul(viewProj, w);
    o.n = mul((float3x3)world, i.nrm);
    o.uv = i.uv;
    return o;
}
float4 PS(VSOut i, bool front : SV_IsFrontFace) : SV_Target {
    float4 c = tex.Sample(smp, i.uv) * baseColor;
    if (flags.x > 0.5 && c.a < 0.5) discard;
    float3 n = normalize(i.n);
    if (!front) n = -n;
    float l = saturate(dot(n, -sunDir.xyz));
    float3 lit = c.rgb * (0.35 + 0.75 * l);
    return float4(lit, flags.y > 0.5 ? c.a : 1.0);
}
