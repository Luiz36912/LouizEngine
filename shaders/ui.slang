#include "textures.slangh"

// Mesmo layout de ImDrawVert.
struct UiVertex {
    float2 position; // Y para baixo
    float2 uv;
    uint color; // sRGB
};

// Mesmo layout em engine/ui/src/ui.cpp.
struct UiPush {
    UiVertex* vertices;
    uint* indices;
    float2 scale; // da posição para a tela, de -1 a 1
    float2 offset;
    uint texture;
    uint look; // kSharp e os outros
};

static const uint kSharp = 1;   // os pontos da imagem inteiros
static const uint kValues = 2;  // as contas são com os números da imagem, e não com luz
static const uint kAdds = 4;    // não cobre o que está atrás
static const uint kBright = 8;  // nas cores, 128 vale 1
static const uint kLight = 16;  // o destino só aceita luz

[[vk::push_constant]] ConstantBuffer<UiPush> push;

struct Varyings {
    float4 position : SV_Position;
    float2 uv : UV;
    float4 color : COLOR;
};

[shader("vertex")]
Varyings vertexMain(uint vertexIndex : SV_VertexID) {
    const UiVertex vertex = push.vertices[push.indices[vertexIndex]];
    const float4 color = unpackUnorm4x8ToFloat(vertex.color);
    Varyings output;
    output.position = float4(vertex.position * push.scale + push.offset, 0, 1);
    output.uv = vertex.uv;
    output.color = (push.look & kValues) != 0 ? color : float4(srgbToLinear(color.rgb), color.a);
    return output;
}

// Uma figura, com a cor já multiplicada pela força dela.
float4 figure(Varyings input) {
    float4 color = input.color;
    if ((push.look & kBright) != 0) color.rgb *= 255.0 / 128;
    if (push.texture != 0) {
        float4 texel;
        if ((push.look & kSharp) != 0) { // o ponto mais próximo, sem nada dos vizinhos: eles podem ser de outra figura
            uint width, height, layers;
            colorTextures[push.texture].GetDimensions(width, height, layers);
            const int2 size = int2(width, height);
            texel = colorTextures[push.texture].Load(int4(clamp(int2(floor(input.uv * size)), 0, size - 1), 0, 0));
        } else {
            texel = colorTextures[push.texture].Sample(colorSampler, float3(input.uv, 0));
        }
        color *= float4(linearToSrgb(texel.rgb), texel.a);
    }
    color.rgb = saturate(color.rgb);
    if ((push.look & kLight) != 0) color.rgb = srgbToLinear(color.rgb);
    return float4(color.rgb * color.a, (push.look & kAdds) != 0 ? 0 : color.a);
}

[shader("fragment")]
float4 fragmentMain(Varyings input) : SV_Target {
    if ((push.look & kValues) != 0) return figure(input);
    if ((push.look & kSharp) == 0) return input.color * colorTextures[push.texture].Sample(colorSampler, float3(input.uv, 0));
    uint width, height, layers;
    colorTextures[push.texture].GetDimensions(width, height, layers);
    const float2 size = float2(width, height), texel = input.uv * size, seam = floor(texel + 0.5);
    const float2 place = seam + clamp((texel - seam) / max(fwidth(texel), 1e-5), -0.5, 0.5);
    return input.color * colorTextures[push.texture].SampleLevel(colorSampler, float3(place / size, 0), 0);
}
