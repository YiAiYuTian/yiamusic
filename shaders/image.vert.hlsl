struct VI
{
    float2 pos : TEXCOORD0;
    float2 uv : TEXCOORD1;
};

cbuffer VUB : register(b0, space1)
{
    float2 u_resolution;
};

struct VO
{
    float4 position : SV_Position;
    float2 uv : TEXCOORD0;
};

VO main(VI input)
{
    VO o;
    float2 clip = input.pos / u_resolution * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);
    o.position = float4(clip, 0.0f, 1.0f);
    o.uv = input.uv;
    return o;
}
