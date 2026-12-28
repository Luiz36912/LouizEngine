#include "scene.slangh"
#include "textures.slangh"
#include "lighting.slangh"

struct Varyings {
    float4 position : SV_Position;
    float3 world : WORLD;
    float3 normal : NORMAL;
    float2 uv : UV;
    nointerpolation uint instance : INSTANCE;
    nointerpolation uint paint : PAINT; // cor própria da parte; 0 = nenhuma
    nointerpolation uint tint : TINT; // cor que multiplica a dela
};

[shader("vertex")]
Varyings vertexMain(uint vertexIndex : SV_VertexID, uint instanceIndex : SV_InstanceID) {
    const uint index = push.visible[instanceIndex];
    const Instance instance = push.instances[index];
    const PosedVertex vertex = posed(vertexIndex, instance);

    Varyings output;
    output.world = toWorld(instance, vertex.position);
    output.position = mul(push.frame->viewProjection, float4(output.world, 1));
    // Dividir pela escala mantém a normal perpendicular em objetos esticados.
    output.normal = rotate(instance.rotation, vertex.normal / instance.scale);
    output.uv = imagePlace(vertexIndex, instance);
    output.instance = index;
    output.paint = paintOf(vertexIndex, instance);
    output.tint = tintOf(vertexIndex, instance);
    return output;
}

float4 readTexture(uint texture, float2 uv) {
    return colorTextures[NonUniformResourceIndex(texture)].Sample(colorSampler, float3(uv, 0));
}

// Os eixos da textura saem da variação entre pixels vizinhos: a malha não precisa guardá-los.
float3 bumpNormal(uint texture, float2 uv, float3 normal, float3 world) {
    const float3 bump = readTexture(texture, uv).xyz * 2 - 1;
    const float3 dx = ddx(world), dy = ddy(world);
    const float2 du = ddx(uv), dv = ddy(uv);
    const float3 acrossX = cross(dy, normal), acrossY = cross(normal, dx);
    const float3 tangent = acrossX * du.x + acrossY * dv.x;
    const float3 bitangent = acrossX * du.y + acrossY * dv.y;
    const float size = max(dot(tangent, tangent), dot(bitangent, bitangent));
    if (size <= 0) return normal; // malha sem coordenadas de textura
    // No glTF o verde aponta para o alto da imagem, contra o sentido de v. O sinal segue o
    // sentido de y na tela, que aqui é para baixo.
    const float scale = sign(dot(cross(dx, dy), normal)) / sqrt(size);
    return normalize(tangent * scale * bump.x - bitangent * scale * bump.y + normal * bump.z);
}

float4 colorOf(Varyings input, bool mirrors) {
    const Instance instance = push.instances[input.instance];
    const float4 tint = unpackUnorm4x8ToFloat(instance.color);
    float3 color = srgbToLinear(tint.rgb) * srgbToLinear(unpackUnorm4x8ToFloat(input.tint).rgb);
    if (instance.texture != 0) color *= readTexture(instance.texture, input.uv).rgb;
    float2 surfaceValues = unpackUnorm4x8ToFloat(instance.surface).xy;
    const uint normalMap = instance.maps & 0xFFFF, surfaceMap = instance.maps >> 16;
    if (surfaceMap != 0) surfaceValues *= readTexture(surfaceMap, input.uv).gb;

    Surface surface;
    surface.position = input.world;
    surface.flat = normalize(input.normal);
    surface.normal = surface.flat;
    if (normalMap != 0) surface.normal = bumpNormal(normalMap, input.uv, surface.normal, input.world);
    const float3 toEye = push.frame->eye.xyz - input.world;
    const float distance = length(toEye);
    const float viewDepth = -dot(toEye, push.frame->forward.xyz);
    surface.toEye = toEye / distance;
    surface.diffuse = color * (1 - surfaceValues.y);
    surface.specular = lerp(float3(0.04), color, surfaceValues.y);
    // Curvas menores que um pixel cintilariam: ficam mais ásperas.
    const float3 turnX = ddx(surface.normal), turnY = ddy(surface.normal);
    const float variance = min(0.5 * (dot(turnX, turnX) + dot(turnY, turnY)), 0.18);
    const float roughness = max(surfaceValues.x, 0.06);
    surface.roughness = sqrt(sqrt(saturate(roughness * roughness * roughness * roughness + variance)));

    Lit lit;
    if (input.paint != 0) { // parte pintada: a cor da imagem vezes a dela, como na tela, sem luz nenhuma
        lit.diffuse = undoScreen(srgbToLinear(linearToSrgb(color) * unpackUnorm4x8ToFloat(input.paint).rgb));
        lit.specular = 0;
    } else if (instance.glow < 0) { // luz só dele: a cor da imagem vezes a soma das luzes, como a tela a mostra
        const Studio studio = push.frame->studios[uint(-instance.glow) - 1];
        float3 light = studio.ambient.rgb;
        for (uint i = 0; i < 3; ++i) light += studio.lights[i].color.rgb * saturate(-dot(surface.normal, studio.lights[i].toward.xyz));
        lit.diffuse = undoScreen(srgbToLinear(linearToSrgb(color) * saturate(light)));
        lit.specular = 0;
    } else {
        lit = lightOn(surface, input.position.xy, viewDepth, mirrors);
        if (instance.glow > 0) lit.diffuse += color * (instance.glow * paintedLeft(surface, input.position.xy, viewDepth));
    }

    // A cor sai multiplicada pela opacidade; em objetos opacos ela é 1.
    const float3 seen = min(lit.diffuse * tint.a + lit.specular, 100);
    return float4(lerp(seen, push.frame->horizon.rgb * tint.a, fogAmount(distance)), tint.a);
}

[shader("fragment")]
float4 fragmentMain(Varyings input) : SV_Target { return colorOf(input, true); }

[shader("fragment")]
float4 dullMain(Varyings input) : SV_Target { return colorOf(input, false); } // para o que não reflete forma nenhuma

[shader("fragment")]
float4 glassMain(Varyings input) : SV_Target { // vidros e peças vazadas, como grades: o alfa da imagem também conta
    const uint texture = push.instances[input.instance].texture;
    const float solid = texture == 0 ? 1 : readTexture(texture, input.uv).a;
    if (solid <= 0.002) discard;
    return colorOf(input, true) * solid;
}
