#version 450
// The FXAA pass (HLSL psfxaa, d8d3d11.c): FXAA 2 (luma edges, a search along the edge direction).
layout(set = 0, binding = 0, std140) uniform Fxaa { vec4 rcpFrame; };
layout(set = 0, binding = 1) uniform sampler2D scene;
layout(location = 0) in vec2 i_uv;
layout(location = 0) out vec4 o_color;

vec3 tap(vec2 uv) { return textureLod(scene, uv, 0.0).rgb; }

void main()
{
    vec2 r = rcpFrame.xy, uv = i_uv;
    vec3 nw = tap(uv + vec2(-1, -1) * r), ne = tap(uv + vec2(1, -1) * r);
    vec3 sw = tap(uv + vec2(-1, 1) * r), se = tap(uv + vec2(1, 1) * r), m = tap(uv);
    vec3 L = vec3(0.299, 0.587, 0.114);
    float lnw = dot(nw, L), lne = dot(ne, L), lsw = dot(sw, L), lse = dot(se, L), lm = dot(m, L);
    float lmin = min(lm, min(min(lnw, lne), min(lsw, lse)));
    float lmax = max(lm, max(max(lnw, lne), max(lsw, lse)));
    vec2 dir = vec2(-((lnw + lne) - (lsw + lse)), (lnw + lsw) - (lne + lse));
    float reduce = max((lnw + lne + lsw + lse) * (0.25 / 8.0), 1.0 / 128.0);
    float rcpMin = 1.0 / (min(abs(dir.x), abs(dir.y)) + reduce);
    dir = clamp(dir * rcpMin, -8.0, 8.0) * r;
    vec3 a = 0.5 * (tap(uv + dir * (1.0 / 3.0 - 0.5)) + tap(uv + dir * (2.0 / 3.0 - 0.5)));
    vec3 b = a * 0.5 + 0.25 * (tap(uv - dir * 0.5) + tap(uv + dir * 0.5));
    float lb = dot(b, L);
    o_color = vec4((lb < lmin || lb > lmax) ? a : b, 1);
}
