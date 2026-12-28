// O chão de um terreno: pedaços de 16 x 16 quadrados, maiores quanto mais longe.
#include "frame.slangh"
#include "terrain.slangh"

struct Patch {
    uint2 corner; // em quadrados do terreno
    uint level;   // cada quadrado do pedaço cobre 2^level do terreno
    uint fixed;   // 1 = não muda com a distância: nas sombras das lâmpadas, que são guardadas, e nas capturas, que
                  // põem a vista nos outros bits
};

struct PushConstants {
    FrameData* frame;
    Terrain* terrain;
    Patch* patches;
    uint matrix; // como em depth.slang
    CaptureFace* captures; // só nas capturas
};

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

#include "textures.slangh"
#include "lighting.slangh"
#include "capture.slangh"

struct Varyings {
    float4 position : SV_Position;
    float3 world : WORLD;
};

float3 patchPlace(uint vertexIndex, uint instanceIndex) {
    const Patch patch = push.patches[instanceIndex];
    const uint2 inside = uint2(vertexIndex % 17, vertexIndex / 17);
    const float3 place = pointPlace(push.terrain, patch.corner + (inside << patch.level));
    if (patch.fixed != 0) return place;
    // Perto do fim do nível, os pontos ímpares deslizam até os pares, que são os do nível seguinte.
    const float reach = push.terrain.detail * float(1u << patch.level);
    const float morph = saturate((distance(place, push.frame->eye.xyz + push.frame->forward.xyz * push.frame->focus) / reach - kMorphStart) / (1 - kMorphStart));
    if (morph <= 0) return place;
    return lerp(place, pointPlace(push.terrain, patch.corner + ((inside & ~1u) << patch.level)), morph);
}

[shader("vertex")]
Varyings vertexMain(uint vertexIndex : SV_VertexID, uint instanceIndex : SV_InstanceID) {
    Varyings output;
    output.world = patchPlace(vertexIndex, instanceIndex);
    output.position = mul(push.frame->viewProjection, float4(output.world, 1));
    return output;
}

[shader("vertex")]
float4 depthMain(uint vertexIndex : SV_VertexID, uint instanceIndex : SV_InstanceID) : SV_Position {
    const float4 world = float4(patchPlace(vertexIndex, instanceIndex), 1);
    if (push.matrix < kSunMaps) return mul(push.frame->shadowViewProjection[push.matrix], world);
    if (push.matrix > kSunMaps) return mul(push.frame->lampShadowViewProjection[push.matrix - kSunMaps - 1], world);
    return mul(push.frame->viewProjection, world);
}

struct Ground {
    float3 normal;
    float3 color;
};

Ground groundAt(float3 world, float distance) {
    let terrain = push.terrain;
    const float2 flat = world.xz - terrain.origin.xz;
    const float2 grid = (flat / terrain.cell + terrain.side * 0.5 + 0.5) / (terrain.side + 1);
    const float2 slope = colorTextures[terrain.normals].Sample(colorSampler, float3(grid, 0)).xy * 2 - 1;
    float3 normal = normalize(float3(slope.x, sqrt(saturate(1 - dot(slope, slope))), slope.y));
    float4 parts = colorTextures[terrain.ground].Sample(colorSampler, float3(grid, 0));
    if (terrain.cliff != 0) { // a mesma conta de shownGround()
        const float angle = acos(saturate(normal.y)) - terrain.cliffAngle;
        const float steep = smoothstep(0, 1, angle / radians(8) + 0.5);
        parts *= 1 - steep;
        parts[terrain.cliff - 1] += steep;
    }
    parts /= max(dot(parts, 1), 1e-3);

    const float2 uv = world.xz / terrain.tile;
    const float2 uvX = ddx(uv), uvY = ddy(uv); // fora dos desvios
    // De longe, a mesma textura bem maior e girada, para a repetição não formar uma grade.
    const float2x2 turn = float2x2(0.139, 0.107, -0.107, 0.139);
    const float2 uvFar = mul(turn, uv), farX = mul(turn, uvX), farY = mul(turn, uvY);
    const float far = smoothstep(5, 25, distance / terrain.tile);
    float3 color = float3(0);
    float3 bump = float3(0);
    for (uint i = 0; i < 4; ++i) {
        if (parts[i] < 0.004) continue;
        const GroundLayer layer = terrain.layers[i];
        float3 own = srgbToLinear(unpackUnorm4x8ToFloat(layer.color).rgb);
        if (layer.texture != 0)
            own *= lerp(colorTextures[NonUniformResourceIndex(layer.texture)].SampleGrad(colorSampler, float3(uv, 0), uvX, uvY).rgb,
                        colorTextures[NonUniformResourceIndex(layer.texture)].SampleGrad(colorSampler, float3(uvFar, 0), farX, farY).rgb, far);
        color += own * parts[i];
        float3 relief = float3(0, 0, 1);
        if (layer.normalMap != 0)
            relief = colorTextures[NonUniformResourceIndex(layer.normalMap)].SampleGrad(colorSampler, float3(uv, 0), uvX, uvY).xyz * 2 - 1;
        bump += relief * parts[i];
    }
    // A textura é vista de cima: para a direita é +X, e o alto dela, -Z.
    const float3 right = normalize(float3(normal.y, -normal.x, 0));
    bump.xy *= 1 - far * 0.7;
    const Ground ground = { normalize(right * bump.x + cross(normal, right) * bump.y + normal * bump.z), color };
    return ground;
}

float4 colorOf(Varyings input, bool mirrors) {
    const float3 toEye = push.frame->eye.xyz - input.world;
    const float distance = length(toEye);
    const Ground ground = groundAt(input.world, distance);
    Surface surface;
    surface.position = input.world;
    surface.normal = ground.normal;
    surface.flat = ground.normal;
    surface.toEye = toEye / distance;
    surface.diffuse = ground.color;
    surface.specular = float3(0.04);
    surface.roughness = max(push.terrain.roughness, 0.06);
    const Lit lit = lightOn(surface, input.position.xy, -dot(toEye, push.frame->forward.xyz), mirrors);
    return float4(lerp(min(lit.diffuse + lit.specular, 100), push.frame->horizon.rgb, fogAmount(distance)), 1);
}

[shader("fragment")]
float4 fragmentMain(Varyings input) : SV_Target { return colorOf(input, true); }

[shader("fragment")]
float4 dullMain(Varyings input) : SV_Target { return colorOf(input, false); } // para o que não reflete forma nenhuma

// ---- captura para a luz indireta e os reflexos

struct CaptureVaryings {
    float4 position : SV_Position;
    float edges[4] : SV_ClipDistance;
    float3 world : WORLD;
    nointerpolation uint view : VIEW;
};

[shader("vertex")]
CaptureVaryings captureVertex(uint vertexIndex : SV_VertexID, uint instanceIndex : SV_InstanceID) {
    CaptureVaryings output;
    output.view = push.patches[instanceIndex].fixed >> 1;
    output.world = patchPlace(vertexIndex, instanceIndex);
    const CapturePlace place = capturePlace(push.captures[output.view], output.world);
    output.position = place.position;
    output.edges = place.edges;
    return output;
}

[shader("fragment")]
float4 captureFragment(CaptureVaryings input, bool front : SV_IsFrontFace) : SV_Target {
    const CaptureFace view = push.captures[input.view];
    const float distance = length(input.world - view.center);
    if (!front) return float4(0, 0, 0, -distance);
    const Ground ground = groundAt(input.world, distance);
    return captured(view, input.world, ground.normal, ground.color, 0, distance);
}
