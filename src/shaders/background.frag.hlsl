// 背景像素着色器：近黑暖调渐变 + 星空（三层视差闪烁） + 底部暖色地平线微光 + 暗角 + 噪点抗条带

struct PixelInput
{
    float4 position : SV_Position;
    float2 uv       : TEXCOORD0;
};

cbuffer BackgroundUB : register(b0, space3)
{
    float3 u_color_top;
    float u_glow;        // 0..1，来自 FFT 能量
    float3 u_color_bottom;
    float u_time;        // 秒
    float4 u_params;     // x=密度 0..1, y=闪烁 0..1, z=漂移速度 0..3, w=亮度 0..2
    float4 u_params2;    // x=流星 0..1, y=星云 0..1, z/w 预留
};

float hash(float2 value)
{
    return frac(sin(dot(value, float2(127.1f, 311.7f))) * 43758.5453123f);
}

// 二维值噪声（星云用）
float noise2(float2 p)
{
    float2 i = floor(p);
    float2 f = frac(p);
    f = f * f * (3.0f - 2.0f * f);
    float a = hash(i);
    float b = hash(i + float2(1.0f, 0.0f));
    float c = hash(i + float2(0.0f, 1.0f));
    float d = hash(i + float2(1.0f, 1.0f));
    return lerp(lerp(a, b, f.x), lerp(c, d, f.x), f.y);
}

// 流星：每 4.5 秒一颗，前 34% 时间沿对角线划过（带拖尾）
float meteor_layer(float2 uv, float t, float amount)
{
    if (amount <= 0.001f)
    {
        return 0.0f;
    }
    float period = 4.5f;
    float slice = floor(t / period);
    float local = frac(t / period);
    float active = 1.0f - smoothstep(0.22f, 0.34f, local);
    float2 start = float2(hash(float2(slice, 2.3f)) * 0.8f + 0.1f,
                          hash(float2(slice, 7.7f)) * 0.22f + 0.04f);
    float2 dir = normalize(float2(0.88f, 0.48f));
    float2 head = start + dir * local * 1.4f;
    float2 delta = uv - head;
    float along = dot(delta, dir);
    float across = abs(dot(delta, float2(-dir.y, dir.x)));
    float tail = saturate(1.0f + along / 0.22f) * smoothstep(0.007f, 0.0f, across) * step(along, 0.0f);
    float core = smoothstep(0.010f, 0.0f, length(delta));
    return (core * 2.2f + tail * 0.9f) * active * amount;
}

// 一层星空：网格哈希布星，逐星闪烁，drift 为缓慢漂移（视差用）
float star_layer(float2 uv, float cells_y, float drift_speed, float t, float glow)
{
    float density = saturate(u_params.x);
    float twinkle_amount = saturate(u_params.y);
    float speed = max(u_params.z, 0.0f);
    float2 drift = float2(t * drift_speed * speed, t * drift_speed * 0.35f * speed);
    float2 grid = (uv + drift) * float2(cells_y * 1.8f, cells_y);

    float2 cell = floor(grid);
    float2 local = frac(grid);

    float seed = hash(cell);
    float2 star_pos = float2(hash(cell + 17.17f), hash(cell + 31.31f)) * 0.7f + 0.15f;
    float dist = length(local - star_pos);

    float twinkle = 0.55f + 0.45f * sin(t * (0.8f + seed * 2.6f) + seed * 61.0f);
    twinkle = lerp(1.0f, twinkle, twinkle_amount);
    float present = step(1.0f - (0.12f + 0.40f * density), seed);
    float core = smoothstep(0.085f, 0.0f, dist);
    float halo = smoothstep(0.22f, 0.0f, dist) * 0.25f;

    float brightness = (core + halo * 1.6f) * twinkle * present;
    return brightness * (0.50f + 0.50f * glow);            // 音乐越响星星越亮
}

float4 main(PixelInput input) : SV_Target
{
    float2 uv = input.uv;
    float t = u_time;

    // 基础垂直渐变（亮度由主题决定：深色 0.55，浅色 1.0）
    float bg_scale = u_params2.z > 0.001f ? u_params2.z : 0.55f;
    float3 color = lerp(u_color_top, u_color_bottom, uv.y) * bg_scale;

    // 星空：远 / 中 / 近三层视差（密度/闪烁/速度/亮度可调）
    float star_brightness = max(u_params.w, 0.0f);
    float stars = star_layer(uv, 34.0f, 0.0022f, t, u_glow) * 0.75f;
    stars += star_layer(uv, 22.0f, 0.0048f, t * 1.3f, u_glow) * 1.15f;
    stars += star_layer(uv, 12.0f, 0.0090f, t * 1.7f, u_glow) * 1.6f;
    stars *= star_brightness;

    float sky_mask = saturate(1.15f - uv.y * 0.9f);
    float3 star_color = lerp(float3(1.0f, 0.96f, 0.88f), float3(0.85f, 0.90f, 1.0f), hash(uv * 913.7f));
    color += star_color * stars * sky_mask * (1.2f + 1.8f * u_glow);

    // 星云：低频噪声做的暗色云带（极克制，衬托星空层次）
    float nebula_amount = saturate(u_params2.y);
    if (nebula_amount > 0.001f)
    {
        float neb = noise2(uv * float2(2.2f, 1.4f) + float2(t * 0.004f, -t * 0.003f));
        neb *= noise2(uv * float2(4.7f, 3.1f) - float2(t * 0.002f, 0.0f));
        neb = smoothstep(0.18f, 0.80f, neb) * nebula_amount;
        color += u_color_bottom * neb * 1.35f;
    }

    // 流星：一颗即可，短暂划过，带拖尾
    float meteor = meteor_layer(uv, t, saturate(u_params2.x));
    color += float3(0.82f, 0.90f, 1.0f) * meteor * (0.7f + 0.5f * u_glow);

    // 底部暖色地平线微光（随能量呼吸，代替彩色极光带）
    float glow_mask = pow(1.0f - uv.y, 2.6f);
    color += u_color_bottom * glow_mask * (0.35f + 1.1f * u_glow);

    // 四角暗角，视线聚焦中心
    float2 vignette_uv = uv - 0.5f;
    float vignette = 1.0f - dot(vignette_uv, vignette_uv) * 0.85f;
    color *= saturate(vignette);

    // 噪点抖动，消除渐变条带
    float noise = hash(input.position.xy + float2(frac(t) * 61.7f, frac(t) * 23.3f));
    color += (noise - 0.5f) * (1.5f / 255.0f);

    return float4(saturate(color), 1.0f);
}
