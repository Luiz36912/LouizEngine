#include "scene.slangh"
#include "textures.slangh"
#include "lighting.slangh"
#include "screen.slangh"

[shader("fragment")]
float4 fragmentMain(ScreenVaryings input) : SV_Target {
    const float2 place = input.uv * float2(2, -2) + float2(-1, 1);
    // Uma câmera reta só veria um ponto do céu: ela mostra o que uma comum mostraria.
    const float wide = push.frame->focus > 0 ? 0.5 / length(push.frame->up.xyz) : 1;
    const float3 direction = normalize(push.frame->forward.xyz + (push.frame->right.xyz * place.x + push.frame->up.xyz * place.y) * wide);
    const float toSun = saturate(dot(direction, push.frame->toSun.xyz));
    const float above = smoothstep(-0.02, 0.02, direction.y);
    const float disc = smoothstep(0.99955, 0.99975, toSun) * 20;
    const float halo = pow(toSun, 400) * 0.6 + pow(toSun, 16) * 0.12;
    return float4(skyColor(direction) + push.frame->sunColor.rgb * ((disc + halo) * above), 1);
}
