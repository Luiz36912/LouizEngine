#include "frame.slangh"
#include "screen.slangh"
#include "textures.slangh"

// Mesmo layout em engine/renderer/src/passes.cpp.
struct OcclusionPush {
    FrameData* frame;
    uint depth;
    uint source;
    float2 size;
};

[[vk::push_constant]] ConstantBuffer<OcclusionPush> push;

static const float kPi = 3.14159265;
static const uint kSamples = 12;
static const float kTurns = 5; // da espiral; sem fator comum com kSamples
static const float kRadius = 1.2; // em unidades do mundo
static const float kStrength = 1.6;

float depthAt(int2 pixel) {
    const int2 inside = clamp(pixel, 0, int2(push.size) - 1);
    return push.frame->eye.w / max(depthTextures[push.depth].Load(int4(inside, 0, 0)), 1e-7);
}

// Posição vista da câmera: x para a direita, y para cima, z à frente.
float3 placeAt(int2 pixel, float depth) {
    const float2 screen = (float2(pixel) + 0.5) / push.size * float2(2, -2) + float2(-1, 1);
    return float3(screen * float2(length(push.frame->right.xyz), length(push.frame->up.xyz)) * depth, depth);
}
float3 placeAt(int2 pixel) { return placeAt(pixel, depthAt(pixel)); }

// Das duas vizinhas, a mais próxima costuma ser da mesma superfície.
float3 slope(float3 before, float3 center, float3 after) {
    return abs(after.z - center.z) < abs(center.z - before.z) ? after - center : center - before;
}

[shader("fragment")]
float4 gatherMain(ScreenVaryings input) : SV_Target {
    const int2 pixel = int2(input.position.xy);
    const float3 center = placeAt(pixel);
    // Raio na tela. Longe demais, a diferença não se vê.
    const float reach = min(kRadius / (center.z * length(push.frame->up.xyz)) * push.size.y * 0.5, push.size.y * 0.2);
    if (reach < 1.5) return 1;

    const float3 across = slope(placeAt(pixel - int2(1, 0)), center, placeAt(pixel + int2(1, 0)));
    const float3 along = slope(placeAt(pixel - int2(0, 1)), center, placeAt(pixel + int2(0, 1)));
    float3 normal = normalize(cross(across, along));
    if (dot(normal, center) > 0) normal = -normal;

    // Cada pixel de um bloco de 4x4 gira a espiral de um jeito; blurMain faz a média do bloco.
    static const uint kOrder[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    const float turn = kOrder[(pixel.y & 3) * 4 + (pixel.x & 3)] / 16.0;
    float sum = 0;
    for (uint i = 0; i < kSamples; ++i) {
        const float step = (i + 0.5 + turn * 0.5) / (kSamples + 0.5);
        const float angle = (step * kTurns + turn) * 2 * kPi;
        const float3 offset = placeAt(pixel + int2(round(float2(cos(angle), sin(angle)) * step * reach))) - center;
        const float squared = dot(offset, offset);
        const float raised = max(dot(offset, normal) - 0.01 - 0.002 * max(center.z - push.frame->focus, 0), 0) / sqrt(squared + 1e-4);
        const float near = saturate(1 - squared / (kRadius * kRadius));
        sum += raised * near;
    }
    const float open = saturate(1 - sum * (2 * kStrength / kSamples));
    return lerp(1, open, smoothstep(1.5, 4, reach));
}

[shader("fragment")]
float4 blurMain(ScreenVaryings input) : SV_Target {
    const int2 pixel = int2(input.position.xy);
    const float center = depthAt(pixel);
    float sum = 0;
    float total = 0;
    for (int y = -2; y < 2; ++y)
        for (int x = -2; x < 2; ++x) {
            const int2 place = clamp(pixel + int2(x, y), 0, int2(push.size) - 1);
            const float weight = saturate(1 - abs(depthAt(place) - center) / (0.05 * max(center - push.frame->focus, 0) + 0.1)) + 1e-3;
            sum += colorTextures[push.source].Load(int4(place, 0, 0)).r * weight;
            total += weight;
        }
    return sum / total;
}
