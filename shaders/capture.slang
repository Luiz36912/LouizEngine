#include "scene.slangh"
#include "textures.slangh"
#include "lighting.slangh"
#include "capture.slangh"

static const uint kViewShift = 22;

struct Varyings {
    float4 position : SV_Position;
    float edges[4] : SV_ClipDistance;
    float3 world : WORLD;
    float3 normal : NORMAL;
    float2 uv : UV;
    nointerpolation uint instance : INSTANCE;
    nointerpolation uint view : VIEW;
    nointerpolation uint tint : TINT;
};

[shader("vertex")]
Varyings vertexMain(uint vertexIndex : SV_VertexID, uint instanceIndex : SV_InstanceID) {
    const uint packed = push.visible[instanceIndex];
    Varyings output;
    output.instance = packed & ((1u << kViewShift) - 1);
    output.view = packed >> kViewShift;
    const Instance instance = push.instances[output.instance];
    const PosedVertex vertex = posed(vertexIndex, instance);
    output.world = toWorld(instance, vertex.position);
    output.normal = rotate(instance.rotation, vertex.normal / instance.scale);
    output.uv = imagePlace(vertexIndex, instance);
    output.tint = tintOf(vertexIndex, instance);
    const CapturePlace place = capturePlace(push.captures[output.view], output.world);
    output.position = place.position;
    output.edges = place.edges;
    return output;
}

[shader("fragment")]
float4 fragmentMain(Varyings input, bool front : SV_IsFrontFace) : SV_Target {
    const CaptureFace view = push.captures[input.view];
    const float distance = length(input.world - view.center);
    const Instance instance = push.instances[input.instance];
    float3 color = srgbToLinear(unpackUnorm4x8ToFloat(instance.color).rgb) * srgbToLinear(unpackUnorm4x8ToFloat(input.tint).rgb);
    if (instance.texture != 0) color *= colorTextures[NonUniformResourceIndex(instance.texture)].Sample(colorSampler, float3(input.uv, 0)).rgb;
    if (!front) return float4(0, 0, 0, -distance);
    return captured(view, input.world, normalize(input.normal), color, max(instance.glow, 0), distance);
}
