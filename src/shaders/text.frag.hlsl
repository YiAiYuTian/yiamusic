// 文字像素着色器：R8 多页图集（2D 纹理数组，z = 图集层）位图作为覆盖度，颜色由顶点色提供
Texture2DArray u_texture : register(t0, space2);
SamplerState u_sampler : register(s0, space2);

struct PixelInput
{
    float4 position : SV_Position;
    float4 color    : TEXCOORD0;
    float3 uv       : TEXCOORD1;
};

float4 main(PixelInput input) : SV_Target
{
    float alpha = u_texture.Sample(u_sampler, input.uv).r;

    // 边缘略微锐化，小字号下更清晰
    alpha = saturate(alpha * 1.35f);

    return float4(input.color.rgb, input.color.a * alpha);
}
