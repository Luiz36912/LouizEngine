// Quadrados sempre virados para a câmera, um por partícula. O lugar sai do nascimento e da idade.
#include "frame.slangh"

struct Particle {
    float3 origin;
    float age;
    float3 velocity;
    float life;
};

struct PushConstants {
    FrameData* frame;
    Particle* particles;
    float3 acceleration;
    float drag;
    float size;
    float endSize;
    uint color; // o alfa é a opacidade
    uint endColor;
    float glow; // 0 = só a luz da cena; a partir de 1, soma ao que está atrás, como fogo
    float stretch; // segundos de movimento que a partícula cobre; 0 = redonda
    uint texture; // 0 = um disco macio
};

[[vk::push_constant]] ConstantBuffer<PushConstants> push;

#include "textures.slangh"
#include "lighting.slangh"

struct Varyings {
    float4 position : SV_Position;
    float2 uv : UV;
    float viewDepth : DEPTH;
    nointerpolation float4 color : COLOR; // sem multiplicar pelo alfa
    nointerpolation float softness : SOFTNESS;
};

// Mesmas contas de travelled() em engine/particles.
float coasting(float s) {
    return s < 0.1 ? 1 - s / 2 + s * s / 6 - s * s * s / 24 : (1 - exp(-s)) / s;
}

float3 travelled(float3 velocity, float age) {
    const float s = push.drag * age;
    const float pushed = s < 0.1 ? 0.5 - s / 6 + s * s / 24 - s * s * s / 120 : (1 - coasting(s)) / s;
    return velocity * (age * coasting(s)) + push.acceleration * (age * age * pushed);
}

float3 velocityAt(float3 velocity, float age) {
    const float s = push.drag * age;
    return velocity * exp(-s) + push.acceleration * (age * coasting(s));
}

[shader("vertex")]
Varyings vertexMain(uint vertexIndex : SV_VertexID) {
    static const float2 kCorners[6] = {float2(-1, -1), float2(1, -1), float2(1, 1), float2(-1, -1), float2(1, 1), float2(-1, 1)};
    const Particle particle = push.particles[vertexIndex / 6];
    const float2 corner = kCorners[vertexIndex % 6];
    const float lived = saturate(particle.age / particle.life);
    const float chance = frac(particle.life * 7919.37); // própria de cada partícula, e não muda
    const float3 center = particle.origin + travelled(particle.velocity, particle.age);
    const float3 fromEye = center - push.frame->eye.xyz;
    const float viewDepth = dot(fromEye, push.frame->forward.xyz);
    const float4 middle = mul(push.frame->viewProjection, float4(center, 1));

    Varyings output;
    output.uv = corner * float2(0.5, -0.5) + 0.5;
    output.position = float4(2, 2, 0, 1); // fora da tela
    output.viewDepth = viewDepth;
    output.color = float4(0);
    output.softness = 1;
    const float nearby = saturate((viewDepth - push.frame->eye.w) * 1.5); // some antes de tocar a câmera
    if (nearby <= 0) return output;

    // Mais fina que um pixel, cintilaria: fica com um pixel e mais transparente.
    const float wanted = max(lerp(push.size, push.endSize, lived) * (0.8 + 0.4 * chance), 0);
    const float2 screen = float2(kLampCells.xy) / push.frame->cellsPerPixel;
    const float pixel = viewDepth * 2 * length(push.frame->up.xyz) / screen.y;
    const float size = max(wanted, pixel);
    const float thin = wanted / size;

    float3 side = normalize(push.frame->right.xyz);
    float3 up = normalize(push.frame->up.xyz);
    float alongSize = size;
    float coverage = thin * thin;
    if (push.stretch > 0) {
        const float3 velocity = velocityAt(particle.velocity, particle.age);
        const float speed = length(velocity);
        const float3 across = cross(velocity, fromEye);
        if (length(across) > 1e-4 * speed && speed > 1e-4) {
            up = velocity / speed;
            side = normalize(across);
            alongSize = size + speed * push.stretch;
            coverage = thin;
        }
    } else {
        const float turn = chance * 6.2832 + (chance - 0.5) * particle.age; // cada uma com o seu giro
        const float3 turned = side * cos(turn) + up * sin(turn);
        up = up * cos(turn) - side * sin(turn);
        side = turned;
    }
    const float3 world = center + side * (corner.x * size * 0.5) + up * (corner.y * alongSize * 0.5);

    const float4 first = unpackUnorm4x8ToFloat(push.color), last = unpackUnorm4x8ToFloat(push.endColor);
    const float3 color = lerp(srgbToLinear(first.rgb), srgbToLinear(last.rgb), lived);
    const float alpha = lerp(first.a, last.a, lived) * saturate(lived * 12) * nearby * coverage;
    float3 seen = color * push.glow;
    if (push.glow < 1) {
        const float2 place = (middle.xy / middle.w * float2(0.5, -0.5) + 0.5) * screen;
        seen += color * lightInAir(center, place, viewDepth) * (1 - push.glow);
    }
    output.position = mul(push.frame->viewProjection, float4(world, 1));
    output.viewDepth = dot(world - push.frame->eye.xyz, push.frame->forward.xyz);
    output.color = float4(lerp(seen, push.frame->horizon.rgb, fogAmount(length(fromEye))), alpha);
    output.softness = max(size * 0.5, 0.02);
    return output;
}

[shader("fragment")]
float4 fragmentMain(Varyings input) : SV_Target {
    float4 color = input.color;
    if (push.texture != 0) {
        color *= colorTextures[push.texture].Sample(colorSampler, float3(input.uv, 0));
    } else {
        const float2 place = input.uv * 2 - 1;
        const float inside = saturate(1 - dot(place, place));
        color.a *= inside * inside;
    }
    // Some aos poucos ao encostar no chão e nas paredes, sem mostrar o corte. Só há como saber com a oclusão ligada.
    if (push.frame->occlusionDepth != 0) {
        uint3 size;
        depthTextures[push.frame->occlusionDepth].GetDimensions(size.x, size.y, size.z);
        const int2 texel = min(int2(input.position.xy * 0.5), int2(size.xy) - 1);
        const float behind = push.frame->eye.w / max(depthTextures[push.frame->occlusionDepth].Load(int4(texel, 0, 0)), 1e-7);
        color.a *= saturate((behind - input.viewDepth) / input.softness);
    }
    if (color.a <= 0.001) discard;
    return float4(min(color.rgb, 100) * color.a, color.a * saturate(1 - push.glow));
}
