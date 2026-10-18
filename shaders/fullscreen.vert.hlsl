// 全屏三角形顶点着色器（背景渐变用）
// 输入：按全屏三角形顺序硬编码，无需顶点缓冲

struct VertexOutput
{
    float4 position : SV_Position;
    float2 uv       : TEXCOORD0;
};

VertexOutput main(uint vertex_id : SV_VertexID)
{
    VertexOutput output;

    // 全屏大三角形
    float2 positions[3] =
    {
        float2(-1.0f, -1.0f),
        float2( 3.0f, -1.0f),
        float2(-1.0f,  3.0f)
    };

    float2 pos = positions[vertex_id];
    output.position = float4(pos, 0.0f, 1.0f);
    output.uv = pos * float2(0.5f, -0.5f) + 0.5f;
    return output;
}
