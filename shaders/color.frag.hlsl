// 颜色像素着色器：直接输出插值颜色

struct PixelInput
{
    float4 position : SV_Position;
    float4 color    : TEXCOORD0;
};

float4 main(PixelInput input) : SV_Target
{
    return input.color;
}
