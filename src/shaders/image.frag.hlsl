Texture2D u_tex : register(t0, space2);
SamplerState u_samp : register(s0, space2);

cbuffer IUB : register(b0, space3)
{
    float4 u_params;
};

float4 main(float4 position : SV_Position, float2 uv : TEXCOORD0) : SV_Target
{
    float4 c = u_tex.Sample(u_samp, uv);
    float alpha = u_params.x;
    float corner = u_params.y;
    if (corner > 0.01)
    {
        float2 size = float2(u_params.z, u_params.w);
        float2 half_size = size * 0.5;
        float2 p = uv * size - half_size;
        float2 q = abs(p) - half_size + corner;
        float dist = length(max(q, 0.0)) + min(max(q.x, q.y), 0.0) - corner;
        alpha *= saturate(0.5 - dist);
    }
    return float4(c.rgb, c.a * alpha);
}
