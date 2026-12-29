#version 450
// The modern water pass (HLSL pswater, d8d3d11.c; WaterFx, not in the original), drawn over the original's sea with
// the blend (ONE, SRCALPHA). The sea texture is stage 0's; the frame's colour and depth copied before the sea
// (wScene, wDepthT), the planar reflection wRefl. DEPTH_MS: the depth copy is multisampled (sample 0 is read).
#extension GL_GOOGLE_include_directive : require
#include "d8common.glsl"
#define VSOUT in
#include "d8io.glsl"

layout(set = 1, binding = 0) uniform sampler2D t0;
layout(set = 1, binding = 12) uniform sampler2D wRefl;
layout(set = 1, binding = 13) uniform sampler2D wScene;
#ifdef DEPTH_MS
layout(set = 1, binding = 14) uniform sampler2DMS wDepthT;
float sceneD(vec2 px) { return texelFetch(wDepthT, ivec2(px), 0).r; }
#else
layout(set = 1, binding = 14) uniform sampler2D wDepthT;
float sceneD(vec2 px) { return texelFetch(wDepthT, ivec2(px), 0).r; }
#endif

layout(location = 0) out vec4 o_color;

float linZ(float d) { return wDep.x * wDep.y / max(wDep.y - d * (wDep.y - wDep.x), 1e-6); }

void main()
{
    vec2 px = gl_FragCoord.xy, uv = px * wScr.xy;
    float zw = 1.0 / gl_FragCoord.w;
    vec3 V = io_wpos.xyz - wEye.xyz; float dist = max(length(V), 1e-4); V /= dist;
    vec3 gn = cross(dFdy(io_wpos.xyz), dFdx(io_wpos.xyz)); float gl = length(gn);
    gn = gl > 1e-12 ? gn / gl : vec3(0, 1, 0); if (gn.y < 0.0) gn = -gn;
    vec2 t = io_tc0.xy;
    vec3 a = texture(t0, t).rgb, b = texture(t0, t * 1.37 + vec2(0.31, 0.17) + wEye.w * 0.013).rgb;
    vec2 rip = vec2(a.r - b.g, a.g - b.b) * wPar.z;
    vec3 n = normalize(mix(vec3(0, 1, 0), gn, 0.5) + vec3(rip.x, 0, rip.y));
    float c = clamp(dot(n, -V), 0.0, 1.0);
    float F = wPar.x + (1.0 - wPar.x) * pow(1.0 - c, 5.0);
    vec2 off = n.xz * (wPar.w / max(zw, 1.0));
    vec2 uvR = uv + off; float zR = linZ(sceneD(clamp(uvR, 0.0, 1.0) * wScr.zw - 0.5));
    if (zR < zw) { uvR = uv; zR = linZ(sceneD(px)); }
    float cosA = max(dot(V, wFwd.xyz), 0.05);
    float L = max(zR - zw, 0.0) / cosA;
    float D = L * max(-V.y, 0.02);
    float tr = exp(-L / wDep.w);
    float e = clamp(D / wDep.z, 0.0, 1.0);
    vec3 refr = texture(wScene, clamp(uvR, 0.0, 1.0)).rgb * mix(vec3(1), wCol.rgb, clamp(L / wDep.w, 0.0, 1.0));
    vec3 refl = texture(wRefl, clamp(uv + off * 1.5, 0.0, 1.0)).rgb;
    float Fk = wCol.a > 0.0 ? clamp(F * wPar.y, 0.0, 1.0) : 0.0;
    float al = e * (1.0 - tr) * (1.0 - Fk);
    vec3 col = refr * (1.0 - e) + e * (refr * tr * (1.0 - Fk) + refl * Fk);
    o_color = vec4(col, al);
}
