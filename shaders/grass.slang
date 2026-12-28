// Capim: cada folha é calculada aqui, a partir do número dela, sem ocupar memória nem passar pela CPU.
#include "frame.slangh"
#include "terrain.slangh"

static const float kPatchSize = 8; // em unidades; o mesmo em terrain_pass.cpp

struct Patch {
    float2 corner; // em relação ao centro do terreno
    uint seed;
    uint reserved;
};

struct PushConstants {
    FrameData* frame;
    Terrain* terrain;
    Patch* patches;
    uint color; // no pé e na ponta
    uint tipColor;
    float height;
    float width;
    float distance;
    float sway;
    uint channel; // de 0 a 3
    uint blades;  // por pedaço, com todo o detalhe
    uint drawn;   // por pedaço, neste desenho: as primeiras
    uint segments; // por folha
};

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

#include "textures.slangh"
#include "lighting.slangh"

struct Varyings {
    float4 position : SV_Position;
    // De longe, a folha é menor que um pixel: sem centroid, os valores sairiam dos limites dela.
    centroid float3 world : WORLD;
    centroid float3 normal : NORMAL;
    centroid float3 color : COLOR;
};

uint scramble(uint h) {
    h = (h ^ h >> 16) * 0x7FEB352D;
    h = (h ^ h >> 15) * 0x846CA68B;
    return h ^ h >> 16;
}

struct Ground {
    float height;
    float amount; // de capim, de 0 a 1
    float3 normal;
};

// flat: em relação ao centro, dentro do terreno.
Ground groundAt(float2 flat) {
    let terrain = push.terrain;
    const float2 grid = flat / terrain.cell + terrain.side * 0.5;
    const uint2 corner = min(uint2(grid), terrain.side - 1);
    const float2 part = grid - corner;
    const uint first = pointIndex(terrain, corner), below = first + terrain.side + 1;
    const float4 heights = float4(terrain.heights[first], terrain.heights[first + 1], terrain.heights[below], terrain.heights[below + 1]);
    const uint shift = push.channel * 8;
    const float4 amounts = float4((uint4(terrain.plants[first], terrain.plants[first + 1], terrain.plants[below], terrain.plants[below + 1]) >> shift) & 255) / 255;
    // Os mesmos dois triângulos do chão.
    const float2 slope = part.x >= part.y ? float2(heights.y - heights.x, heights.w - heights.y) : float2(heights.w - heights.z, heights.z - heights.x);
    const float2 smoothSlope = float2(lerp(heights.y - heights.x, heights.w - heights.z, part.y), lerp(heights.z - heights.x, heights.w - heights.y, part.x));
    Ground result;
    result.height = heights.x + dot(slope, part);
    result.amount = lerp(lerp(amounts.x, amounts.y, part.x), lerp(amounts.z, amounts.w, part.x), part.y);
    result.normal = normalize(float3(-smoothSlope.x, terrain.cell, -smoothSlope.y));
    return result;
}

[shader("vertex")]
Varyings vertexMain(uint vertexIndex : SV_VertexID) {
    // Uma tira que afina até a ponta: 2 triângulos por parte, menos a última, que tem 1.
    const uint perBlade = (push.segments * 2 - 1) * 3;
    const uint blade = vertexIndex / perBlade;
    const uint number = blade % push.drawn;
    const Patch patch = push.patches[blade / push.drawn];
    const uint corner = vertexIndex % perBlade;
    static const uint kOrder[6] = {0, 1, 2, 2, 1, 3};
    const uint along = corner / 6 * 2 + kOrder[corner % 6]; // par = esquerda, ímpar = direita, de baixo para cima
    const float up = float(along / 2) / push.segments;
    const float side = up >= 1 ? 0 : (along & 1) * 2.0 - 1;

    Varyings output;
    output.position = float4(2, 2, 0, 1); // fora da tela
    output.world = float3(0);
    output.normal = float3(0, 1, 0);
    output.color = float3(0);

    const uint chance = scramble(patch.seed + number * 0x9E3779B9);
    const float4 random = unpackUnorm4x8ToFloat(chance);
    const float2 shift = unpackUnorm4x8ToFloat(scramble(patch.seed)).xy;
    const float2 flat = patch.corner + frac(shift + float(number) * float2(0.7548777, 0.5698403)) * kPatchSize;
    if (any(abs(flat) >= push.terrain.side * 0.5 * push.terrain.cell)) return output;
    const Ground ground = groundAt(flat);
    if (ground.amount <= random.x) return output;
    const float3 root = push.terrain.origin + float3(flat.x, ground.height, flat.y);

    // Longe, menos folhas, e mais largas para cobrir o mesmo tanto.
    const float away = distance(root, push.frame->eye.xyz + push.frame->forward.xyz * push.frame->focus) / push.distance;
    const float kept = min(1, 0.25 / max(away, 1e-3));
    const float rank = (number + 0.5) / push.blades;
    const float grown = saturate((kept * 1.08 - rank) * 12.5) * (1 - smoothstep(0.75, 1, away));
    const float height = push.height * (0.55 + 0.75 * random.y) * grown * lerp(0.5, 1, ground.amount);
    if (height <= 0.005) return output;

    float sine, cosine;
    sincos(random.z * 6.2832, sine, cosine);
    const float3 across = float3(cosine, 0, sine);
    const float3 forward = float3(-sine, 0, cosine);
    const float2 windWay = float2(0.8, 0.6);
    const float phase = dot(root.xz, windWay);
    const float gust = 0.55 + 0.45 * sin(phase * 0.13 - push.frame->time * 0.7);
    const float wave = sin(phase * 0.9 - push.frame->time * 2.6 + random.w * 1.5) * 0.35 + 0.4;
    const float2 wind = windWay * (gust * wave * push.sway * 0.5);
    const float3 lean = (forward * (0.15 + 0.4 * random.w) + float3(wind.x, 0, wind.y)) * height;
    const float width = push.width * 0.5 * min(1 / kept, 4) * (1 - up * up);
    const float3 world = root + across * (side * width) + float3(0, height * up, 0) + lean * (up * up) - float3(0, dot(lean, lean) / height * 0.35 * up * up, 0);

    output.world = world;
    output.position = mul(push.frame->viewProjection, float4(world, 1));
    output.normal = normalize(ground.normal + across * (side * 0.35));
    const float near = 1 - smoothstep(0.1, 0.8, away); // de longe, todas parecidas: não cintila
    const float3 low = srgbToLinear(unpackUnorm4x8ToFloat(push.color).rgb), high = srgbToLinear(unpackUnorm4x8ToFloat(push.tipColor).rgb);
    output.color = lerp(low, high, lerp(0.35, up, near)) * (1 + (random.y - 0.5) * 0.4 * near) * lerp(1, lerp(0.6, 1, up), near);
    return output;
}

[shader("fragment")]
float4 fragmentMain(Varyings input) : SV_Target {
    const float3 toEye = push.frame->eye.xyz - input.world;
    const float distance = length(toEye);
    Surface surface;
    surface.position = input.world;
    surface.normal = normalize(input.normal);
    surface.flat = surface.normal;
    surface.toEye = toEye / distance;
    surface.diffuse = input.color;
    surface.specular = float3(0.02);
    surface.roughness = 0.85;
    const Lit lit = lightOn(surface, input.position.xy, -dot(toEye, push.frame->forward.xyz), false);
    return float4(lerp(min(lit.diffuse + lit.specular, 100), push.frame->horizon.rgb, fogAmount(distance)), 1);
}
