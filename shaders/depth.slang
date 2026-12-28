#include "scene.slangh"

// Só profundidade: mapas de sombra e cena vista da câmera.
[shader("vertex")]
float4 vertexMain(uint vertexIndex : SV_VertexID, uint instanceIndex : SV_InstanceID) : SV_Position {
    const Instance instance = push.instances[push.visible[instanceIndex]];
    const float4 world = float4(toWorld(instance, posed(vertexIndex, instance).position), 1);
    if (push.matrix < kSunMaps) return mul(push.frame->shadowViewProjection[push.matrix], world);
    if (push.matrix > kSunMaps) return mul(push.frame->lampShadowViewProjection[push.matrix - kSunMaps - 1], world);
    return mul(push.frame->viewProjection, world);
}
