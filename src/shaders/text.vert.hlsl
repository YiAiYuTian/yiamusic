// 文字顶点着色器：像素坐标 -> 裁剪空间，透传纹理坐标
// 顶点布局：float3 position(xy 像素, z 图层) + float4 color + float3 uv(uv.xy + 图集层)

struct VertexInput
{
    float3 position : TEXCOORD0;
    float4 color    : TEXCOORD1;
    float3 uv       : TEXCOORD2;
};

struct VertexOutput
{
    float4 position : SV_Position;
    float4 color    : TEXCOORD0;
    float3 uv       : TEXCOORD1;
};

cbuffer TransformUB : register(b0, space1)
{
    float2 u_resolution;
    float2 u_padding;
};

VertexOutput main(VertexInput input)
{
    VertexOutput output;

    float2 normalized = input.position.xy / u_resolution;
    float2 clip = normalized * float2(2.0f, -2.0f) + float2(-1.0f, 1.0f);

    output.position = float4(clip, input.position.z, 1.0f);
    output.color = input.color;
    output.uv = input.uv;
    return output;
}
