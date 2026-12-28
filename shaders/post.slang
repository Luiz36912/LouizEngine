#include "screen.slangh"
#include "textures.slangh"

// Mesmo layout em engine/renderer/src/passes.cpp.
struct PostPush {
    uint source;
    uint smaller;
    float2 texel;
    float exposure;
    float bloom;
    float gamma; // da imagem pronta; menor que 1 clareia
};

[[vk::push_constant]] ConstantBuffer<PostPush> push;

float3 read(uint texture, float2 uv) {
    return colorTextures[texture].SampleLevel(clampSampler, float3(uv, 0), 0).rgb;
}

float brightest(float3 color) { return max(color.r, max(color.g, color.b)); }

// Só o que passa do branco, em metade da resolução. O peso evita que um pixel solto muito
// claro pisque quando a câmera anda.
[shader("fragment")]
float4 brightMain(ScreenVaryings input) : SV_Target {
    float3 sum = 0;
    float total = 0;
    for (int i = 0; i < 4; ++i) {
        const float2 offset = float2((i & 1) * 2 - 1, (i >> 1) * 2 - 1) * push.texel;
        const float3 color = read(push.source, input.uv + offset) * push.exposure;
        const float high = brightest(color);
        const float weight = 1 / (1 + high);
        sum += color * (max(high - 1, 0) / max(high, 1e-4)) * weight;
        total += weight;
    }
    return float4(min(sum / total, 30), 1);
}

// 13 leituras (Jimenez, 2014): reduz à metade sem tremer.
[shader("fragment")]
float4 shrinkMain(ScreenVaryings input) : SV_Target {
    const float2 t = push.texel;
    float3 sum = read(push.source, input.uv) * 0.125;
    for (int i = 0; i < 4; ++i) {
        const float2 corner = float2((i & 1) * 2 - 1, (i >> 1) * 2 - 1);
        const float2 side = i < 2 ? float2(i * 2 - 1, 0) : float2(0, i * 2 - 5);
        sum += read(push.source, input.uv + corner * t) * 0.125;
        sum += read(push.source, input.uv + corner * 2 * t) * 0.03125;
        sum += read(push.source, input.uv + side * 2 * t) * 0.0625;
    }
    return float4(sum, 1);
}

// Soma a imagem menor, ampliada e suavizada em 3x3.
[shader("fragment")]
float4 growMain(ScreenVaryings input) : SV_Target {
    float3 sum = 0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x)
            sum += read(push.smaller, input.uv + float2(x, y) * push.texel) * ((2 - abs(x)) * (2 - abs(y)));
    return float4(lerp(read(push.source, input.uv), sum / 16, 0.65), 1);
}

// Khronos PBR Neutral: mantém as cores escolhidas e só comprime o que passaria do branco.
float3 toScreen(float3 color) {
    const float start = 0.8 - 0.04;
    const float lowest = min(color.r, min(color.g, color.b));
    color -= lowest < 0.08 ? lowest - 6.25 * lowest * lowest : 0.04;
    const float peak = brightest(color);
    if (peak < start) return color;
    const float room = 1 - start;
    const float squeezed = 1 - room * room / (peak + room - start);
    color *= squeezed / peak;
    const float whiten = 1 - 1 / (0.15 * (peak - squeezed) + 1);
    return lerp(color, float3(squeezed), whiten);
}

[shader("fragment")]
float4 finishMain(ScreenVaryings input) : SV_Target {
    float3 color = colorTextures[push.source].Load(int4(int2(input.position.xy), 0, 0)).rgb * push.exposure;
    if (push.smaller != 0) color += read(push.smaller, input.uv) * push.bloom;
    color = toScreen(max(color, 0));
    // Um ruído menor que um degrau de cor evita faixas no céu.
    const float noise = frac(52.9829189 * frac(dot(floor(input.position.xy), float2(0.06711056, 0.00583715)))) - 0.5;
    float3 shown = linearToSrgb(color);
    if (push.gamma != 1) shown = pow(max(shown, 0), push.gamma);
    return float4(srgbToLinear(saturate(shown + noise / 255)), 1);
}
