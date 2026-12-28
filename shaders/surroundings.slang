// Das capturas para as sondas e para o panorama. Mesmos layouts em engine/renderer/src/surroundings_pass.cpp.
#include "frame.slangh"
#include "textures.slangh"

struct ProbeUpdate {
    uint tile; // LightProbes: x + 16 * (y + 8 * (z + 16 * nível))
    float blend;
    float reach; // distância a partir da qual tanto faz
    uint view; // na captura; 0xFFFFFFFF = esvaziar
};

struct SurroundingsPush {
    FrameData* frame;
    ProbeUpdate* updates;
    uint source;
    uint texels; // por lado de cada sonda ou do panorama, fora a moldura
    uint side;   // de uma face na captura
    uint level;  // do panorama
};

[[vk::push_constant]] ConstantBuffer<SurroundingsPush> push;

#include "lighting.slangh"
#include "capture.slangh"

static const float kPi = 3.14159265;
static const uint kAcross = 8; // sondas por fileira da captura

// ---- capturas

float3 faceDirection(uint face, float2 place) { // de -1 a 1, com y para cima
    return normalize(mul(float3(place, 1), faceAxes(face)));
}

struct FacePoint {
    uint face;
    float2 pixel; // na face
};

FacePoint faceOf(float3 direction, float side) {
    const float3 size = abs(direction);
    FacePoint result;
    if (size.x >= size.y && size.x >= size.z) result.face = direction.x > 0 ? 0 : 1;
    else if (size.y >= size.z) result.face = direction.y > 0 ? 2 : 3;
    else result.face = direction.z > 0 ? 4 : 5;
    const float3 seen = mul(faceAxes(result.face), direction);
    result.pixel = (seen.xy / seen.z * float2(0.5, -0.5) + 0.5) * side;
    return result;
}

// Cor e distância na direção dada; com o céu no que está vazio. reach: distância do céu.
float4 withSky(float4 found, float3 direction, float reach) {
    if (found.a != 0) return found;
    // Junta com a luz do ambiente: uma superfície sem nada em volta recebe exatamente openLight().
    return float4(max(lerp(push.frame->ambientGround.rgb, push.frame->ambientSky.rgb, 0.5 + 0.75 * direction.y), 0), reach);
}

// ---- sondas

struct TileVaryings {
    float4 position : SV_Position;
    float2 square : SQUARE; // de -1 a 1, e um pouco mais na moldura
    nointerpolation uint update : UPDATE;
};

[shader("vertex")]
TileVaryings tileVertex(uint vertexIndex : SV_VertexID) {
    static const float2 kCorners[6] = {float2(0, 0), float2(0, 1), float2(1, 1), float2(0, 0), float2(1, 1), float2(1, 0)};
    const float2 corner = kCorners[vertexIndex % 6];
    TileVaryings output;
    output.update = vertexIndex / 6;
    const uint slot = push.updates[output.update].tile; // LightProbes::slotOf()
    const uint2 tile = uint2(slot % (kProbesWide * kProbesHigh), slot / (kProbesWide * kProbesHigh));
    const float2 whole = float2(kProbesWide * kProbesHigh, kProbesWide * kProbeLevels);
    const float2 place = (float2(tile) + corner) / whole;
    output.position = float4(place * float2(2, -2) + float2(-1, 1), 0, 1);
    output.square = (corner * 2 - 1) * (float(push.texels + 2) / push.texels);
    return output;
}

int2 viewCorner(uint view) { return int2(view % kAcross * 6, view / kAcross) * int(push.side); }

[shader("fragment")]
float4 lightFragment(TileVaryings input) : SV_Target {
    const ProbeUpdate update = push.updates[input.update];
    if (update.view == 0xFFFFFFFF) return float4(0, 0, 0, 1);
    const float3 direction = directionOf(input.square);
    const int2 corner = viewCorner(update.view);
    float3 sum = float3(0);
    float total = 0;
    for (uint face = 0; face < 6; ++face)
        for (uint y = 0; y < push.side; ++y)
            for (uint x = 0; x < push.side; ++x) {
                const float2 place = (float2(x, y) + 0.5) / push.side * float2(2, -2) + float2(-1, 1);
                const float3 toward = faceDirection(face, place);
                const float cosine = dot(toward, direction);
                if (cosine <= 0) continue;
                const float4 found = colorTextures[push.source].Load(int4(corner + int2(face * push.side + x, y), 0, 0));
                if (found.a < 0) continue;
                const float squared = 1 + dot(place, place);
                const float weight = cosine / (squared * sqrt(squared)); // e o tamanho do texel visto do centro
                sum += min(withSky(found, toward, 1).rgb, 12) * weight; // o que é pequeno e muito claro daria manchas
                total += weight;
            }
    return float4(sum / max(total, 1e-4), update.blend);
}

// Distância média, a média dos quadrados, e: 0 = dentro de algo; de 1 a 2 = quanto se vê do céu.
[shader("fragment")]
float4 sightFragment(TileVaryings input) : SV_Target {
    const ProbeUpdate update = push.updates[input.update];
    if (update.view == 0xFFFFFFFF) return float4(0, 0, 0, 1);
    const int2 corner = viewCorner(update.view);
    uint backs = 0; // em um quarto dos texels
    for (uint i = 0; i < push.side * 6; i += 2)
        for (uint j = 0; j < push.side; j += 2)
            if (colorTextures[push.source].Load(int4(corner + int2(i, j), 0, 0)).a < 0) ++backs;
    const float inside = backs * 4 > push.side * push.side * 6 / 4 ? 0 : 1;

    float3 sum = float3(0);
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x) {
            const float2 offset = (float2(x, y) - 1.5) * (0.6 / push.texels);
            const float3 toward = directionOf(input.square + offset);
            const FacePoint at = faceOf(toward, push.side);
            const int2 pixel = clamp(int2(at.pixel), 0, int(push.side) - 1);
            const float found = colorTextures[push.source].Load(int4(corner + int2(at.face * push.side, 0) + pixel, 0, 0)).a;
            const float distance = found == 0 ? update.reach : found < 0 ? -found * 0.2 : min(found, update.reach);
            sum += float3(distance, distance * distance, found == 0 ? 1 : 0);
        }
    sum /= 16;
    return float4(sum.xy, inside * (1 + sum.z), update.blend);
}

// ---- panorama

struct PanoramaVaryings {
    float4 position : SV_Position;
    float2 square : SQUARE;
};

[shader("vertex")]
PanoramaVaryings panoramaVertex(uint vertexIndex : SV_VertexID) {
    const float2 corner = float2(vertexIndex & 1, vertexIndex >> 1) * 2;
    PanoramaVaryings output;
    output.position = float4(corner.x * 2 - 1, 1 - corner.y * 2, 0, 1);
    output.square = (corner * 2 - 1) * (float(push.texels + 2) / push.texels);
    return output;
}

// Cor e proximidade: o inverso da soma das três coordenadas, que varia em linha reta ao longo de um plano; 0 = céu.
[shader("fragment")]
float4 panoramaFragment(PanoramaVaryings input) : SV_Target {
    const float3 direction = directionOf(input.square);
    const FacePoint at = faceOf(direction, push.side);
    const int2 corner = int2(at.face % 3, at.face / 3) * int(push.side);
    const float toSun = saturate(dot(direction, push.frame->toSun.xyz));
    const float halo = (smoothstep(0.9985, 0.9995, toSun) * 8 + pow(toSun, 16) * 0.12) * smoothstep(-0.02, 0.02, direction.y);
    const float3 sky = surroundings(direction, 0) + push.frame->sunColor.rgb * halo;

    const float2 inside = clamp(at.pixel, 0.5, push.side - 0.5) - 0.5;
    const float2 blend = frac(inside);
    float3 color = float3(0);
    float closeness = 0;
    for (int i = 0; i < 4; ++i) {
        const int2 offset = int2(i & 1, i >> 1);
        const int2 pixel = min(int2(inside) + offset, int(push.side) - 1);
        const float4 found = colorTextures[push.source].Load(int4(corner + pixel, 0, 0));
        const float2 near = lerp(1 - blend, blend, float2(offset));
        const float weight = near.x * near.y;
        const float distance = abs(found.a);
        color += (distance == 0 ? sky : lerp(found.rgb, push.frame->horizon.rgb, fogAmount(distance + push.frame->focus))) * weight;
        const float2 place = (float2(pixel) + 0.5) / push.side * 2 - 1;
        if (distance > 0) closeness += sqrt(1 + dot(place, place)) / distance * weight; // o inverso da profundidade na face
    }
    const float3 size = abs(direction);
    return float4(color, closeness * max(size.x, max(size.y, size.z)) / (size.x + size.y + size.z));
}

// Entre que proximidades fica a superfície em volta de cada texel: até dois vizinhos e, em zw, só um.
[shader("fragment")]
float4 boundsFragment(PanoramaVaryings input) : SV_Target {
    const int2 center = int2(input.position.xy) + 1; // a moldura
    float2 wide = float2(0, 1e9), narrow = wide;
    for (int y = -2; y <= 2; y += 2)
        for (int x = -2; x <= 2; x += 2) { // de quatro em quatro
            const float2 place = (float2(center + int2(x, y)) + 1) / (push.texels + 2);
            const float4 found = colorTextures[push.source].GatherAlpha(clampSampler, float3(place, 0)); // (0,1) (1,1) (1,0) (0,0)
            wide = float2(max(wide.x, max(max(found.x, found.y), max(found.z, found.w))), min(wide.y, min(min(found.x, found.y), min(found.z, found.w))));
            const bool4 near = bool4(x == 0 && y <= 0, x <= 0 && y <= 0, x <= 0 && y == 0, x == 0 && y == 0);
            for (int i = 0; i < 4; ++i)
                if (near[i]) narrow = float2(max(narrow.x, found[i]), min(narrow.y, found[i]));
        }
    return float4(wide, narrow);
}

[shader("fragment")]
float4 joinFragment(PanoramaVaryings input) : SV_Target {
    const int2 corner = int2(input.position.xy) * 2;
    float2 range = float2(0, 1e9);
    for (int i = 0; i < 4; ++i) {
        const float2 found = colorTextures[push.source].Load(int4(corner + int2(i & 1, i >> 1), 0, 0)).xy;
        range = float2(max(range.x, found.x), min(range.y, found.y));
    }
    return float4(range, 0, 0);
}

// Cada nível junta o que está em volta no anterior.
[shader("fragment")]
float4 shrinkFragment(PanoramaVaryings input) : SV_Target {
    const float3 direction = directionOf(input.square);
    const float3 side = normalize(abs(direction.y) < 0.9 ? cross(direction, float3(0, 1, 0)) : cross(direction, float3(1, 0, 0)));
    const float3 up = cross(side, direction);
    const float step = 3.5 / (push.texels * 2); // um texel do anterior
    float4 sum = float4(0);
    float total = 0;
    for (int y = -1; y <= 1; ++y)
        for (int x = -1; x <= 1; ++x) {
            const float weight = (2 - abs(x)) * (2 - abs(y));
            const float3 toward = normalize(direction + (side * x + up * y) * (step * 1.3));
            const float2 uv = (1 + (squareOf(toward) * 0.5 + 0.5) * push.texels * 2) / (push.texels * 2 + 2);
            const float4 found = colorTextures[push.source].SampleLevel(clampSampler, float3(uv, 0), 0);
            sum += float4(min(found.rgb, 20), found.a) * weight;
            total += weight;
        }
    return sum / total;
}
