// Imagens e mapas de blocos: um retângulo para cada, dividido em casas, e cada casa mostra um quadro da imagem.
#include "frame.slangh"

// Mesmo layout em engine/renderer/src/sprite_pass.cpp.
struct Sprite {
    float3 position; // o centro
    uint color;      // o alfa é a opacidade
    float4 rotation;
    float2 size;
    uint texture;
    float glow;      // 1 = as cores da imagem; 0 = só a luz da cena
    float2 cells;    // quantas casas cabem no retângulo
    uint2 sheet;     // colunas e linhas da imagem
    uint frame;      // de todas as casas, se não houver tiles
    uint flags;      // 1 = espelhado, 2 = suave, 4 = tem tiles, 8 = soma ao que está atrás
    uint* tiles; // dois blocos em cada número, a partir de 1, em fileiras de baixo para cima; 0 = nada
};

struct PushConstants {
    FrameData* frame;
    Sprite* sprites;
    uint* order;
};

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

#include "textures.slangh"
#include "lighting.slangh"

struct Varyings {
    float4 position : SV_Position;
    float2 cell : CELL; // y para baixo, como na imagem
    float3 world : WORLD;
    nointerpolation uint sprite : SPRITE;
};

float3 rotate(float4 q, float3 v) { return v + 2 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }

[shader("vertex")]
Varyings vertexMain(uint vertexIndex : SV_VertexID) {
    static const float2 kCorners[6] = {float2(0, 1), float2(1, 1), float2(1, 0), float2(0, 1), float2(1, 0), float2(0, 0)};
    const uint index = push.order[vertexIndex / 6];
    const Sprite sprite = push.sprites[index];
    const float2 corner = kCorners[vertexIndex % 6];
    Varyings output;
    output.world = sprite.position + rotate(sprite.rotation, float3((corner * float2(1, -1) + float2(-0.5, 0.5)) * sprite.size, 0));
    output.position = mul(push.frame->viewProjection, float4(output.world, 1));
    output.cell = float2((sprite.flags & 1) != 0 ? 1 - corner.x : corner.x, corner.y) * sprite.cells;
    output.sprite = index;
    return output;
}

// O acabamento final escurece um pouco as cores (toScreen, em post.slang). As da imagem devem chegar à tela como são.
float3 beforeScreen(float3 color) {
    const float lowest = min(color.r, min(color.g, color.b));
    return color + (lowest < 0.04 ? sqrt(lowest / 6.25) - lowest : 0.04);
}

// Cor da imagem em um ponto do quadro, de 0 a 1.
float4 sheetColor(Sprite sprite, uint frame, float2 place, float2 across, float2 along) {
    uint3 pixels;
    colorTextures[NonUniformResourceIndex(sprite.texture)].GetDimensions(pixels.x, pixels.y, pixels.z);
    const float2 one = float2(pixels.xy) / float2(sprite.sheet); // pontos da imagem em um quadro
    const float2 step = max(abs(across) + abs(along), 1e-6) * one; // e em um pixel da tela
    float2 texel = place * one;
    if ((sprite.flags & 2) == 0) { // cada ponto fica inteiro, com só a borda entre dois deles suave
        const float2 seam = floor(texel + 0.5);
        texel = seam + clamp((texel - seam) / min(step, 1), -0.5, 0.5);
    }
    // Sem encostar no quadro vizinho, inclusive nas versões reduzidas da imagem.
    const float2 margin = min(0.5 * max(step, 1), one * 0.5);
    texel = clamp(texel, margin, one - margin);
    const uint2 corner = uint2(frame % sprite.sheet.x, frame / sprite.sheet.x % sprite.sheet.y);
    const float2 uv = (float2(corner) * one + texel) / float2(pixels.xy);
    const float2 scale = 1 / float2(sprite.sheet);
    return colorTextures[NonUniformResourceIndex(sprite.texture)].SampleGrad(colorSampler, float3(uv, 0), across * scale, along * scale);
}

[shader("fragment")]
float4 fragmentMain(Varyings input) : SV_Target {
    const Sprite sprite = push.sprites[input.sprite];
    // Com várias amostras por pixel, o ponto pode cair um pouco fora do retângulo.
    const float2 place = clamp(input.cell, 0, sprite.cells - 1e-4 * max(sprite.cells, 1));
    const float2 across = ddx(input.cell), along = ddy(input.cell);
    const uint2 cell = uint2(place);
    uint frame = sprite.frame;
    if ((sprite.flags & 4) != 0) {
        const uint2 size = uint2(sprite.cells);
        const uint index = (size.y - 1 - cell.y) * size.x + cell.x;
        const uint tile = sprite.tiles[index / 2] >> (index % 2 * 16) & 0xFFFF;
        if (tile == 0) discard;
        frame = tile - 1;
    }

    const float4 tint = unpackUnorm4x8ToFloat(sprite.color);
    float4 color = float4(srgbToLinear(tint.rgb), tint.a);
    if (sprite.texture != 0) color *= sheetColor(sprite, frame, frac(place), across, along);
    if (color.a <= 0.002) discard;

    const float3 fromEye = input.world - push.frame->eye.xyz;
    const float viewDepth = dot(fromEye, push.frame->forward.xyz);
    float3 seen = beforeScreen(color.rgb) * min(sprite.glow, 1) + color.rgb * max(sprite.glow - 1, 0);
    if (sprite.glow < 1) seen += color.rgb * lightInAir(input.world, input.position.xy, viewDepth) * (1 - sprite.glow);
    const float fog = fogAmount(length(fromEye));
    if ((sprite.flags & 8) != 0) return float4(min(seen, 100) * (1 - fog) * color.a, 0); // só luz: não cobre nada
    seen = lerp(min(seen, 100), push.frame->horizon.rgb, fog);
    return float4(seen * color.a, color.a);
}
