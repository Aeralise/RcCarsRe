#version 450
// SSAO (HLSL s_aoShader, d8d3d11.c; [Graphics] SSAO, not in the original). One source, three passes picked by a
// specialization constant: 0 psao (half resolution: the occlusion and the linear depth), 1 psblur (9 + 9 taps,
// bilateral by the depth), 2 pscomp (the frame x (1 - ao), blend ZERO / SRC_COLOR). DEPTH_MS: the depth copy is
// multisampled (sample 0).
layout(constant_id = 0) const int PASS = 0;
layout(set = 0, binding = 0, std140) uniform Ao { vec4 aoVp; vec4 aoProj; vec4 aoPar; vec4 aoHalf; };
#ifdef DEPTH_MS
layout(set = 0, binding = 1) uniform sampler2DMS aoDepth;
float rawD(ivec2 p) { return texelFetch(aoDepth, p, 0).r; }
#else
layout(set = 0, binding = 1) uniform sampler2D aoDepth;
float rawD(ivec2 p) { return texelFetch(aoDepth, p, 0).r; }
#endif
layout(set = 0, binding = 2) uniform sampler2D aoColor;
layout(set = 0, binding = 3) uniform sampler2D aoIn;
layout(location = 0) out vec4 o_color;

// the view distance from the depth: d = _33 + _43 / z with _33 > 1, _43 < 0 (drv3d.c perspectiveFovLH), so
// d - _33 = _43 / z is negative and z = _43 / (d - _33)
float linD(float d) { return d >= 1.0 ? 1e6 : aoProj.w / min(d - aoProj.z, -1e-7); }

vec3 viewP(ivec2 p)
{
    p = clamp(p, ivec2(aoVp.xy), ivec2(aoVp.xy + aoVp.zw) - 1);
    float w = linD(rawD(p)); vec2 n = (vec2(p) + 0.5 - aoVp.xy) / aoVp.zw;
    return vec3((n.x * 2.0 - 1.0) * w / aoProj.x, (1.0 - n.y * 2.0) * w / aoProj.y, w);
}

vec3 aoDec(float a)
{
    float v = roundEven(a * 255.0), dyn = v >= 128.0 ? 1.0 : 0.0; v -= dyn * 128.0;
    float lm = v >= 64.0 ? 1.0 : 0.0; v -= lm * 64.0; return vec3(v / 63.0, lm, dyn);
}

vec2 psao()
{
    ivec2 p = ivec2(gl_FragCoord.xy) * 2;
    vec3 P = viewP(p);
    if (P.z > 1e5) return vec2(0, 1e6);
    vec3 e = aoDec(texelFetch(aoColor, p, 0).a);
    float wFull = e.x, wStat = e.y > 0.0 ? 0.35 * e.x : e.x;
    if (wFull < 0.004) return vec2(0, P.z);
    vec3 l = viewP(p - ivec2(2, 0)), r = viewP(p + ivec2(2, 0)), u = viewP(p - ivec2(0, 2)), d = viewP(p + ivec2(0, 2));
    vec3 dx = abs(r.z - P.z) < abs(P.z - l.z) ? r - P : P - l;
    vec3 dy = abs(d.z - P.z) < abs(P.z - u.z) ? d - P : P - u;
    vec3 n = normalize(cross(dx, dy)); if (dot(n, P) > 0.0) n = -n;
    float R = aoPar.x, R2 = R * R;
    float rpx = R * abs(aoProj.y) * aoVp.w * 0.5 / P.z;
    if (rpx < 1.0) return vec2(0, P.z);
    rpx = min(rpx, 160.0);
    float jit = fract(sin(dot(vec2(p), vec2(12.9898, 78.233))) * 43758.5453) * 6.2831853;
    float occ = 0.0;
    for (int k = 0; k < 12; k++) {
        float a = (float(k) + 0.5) / 12.0, ang = a * 43.98 + jit;
        ivec2 q = clamp(p + ivec2(vec2(cos(ang), sin(ang)) * (rpx * a + 1.0)), ivec2(aoVp.xy), ivec2(aoVp.xy + aoVp.zw) - 1);
        vec3 v = viewP(q) - P; float vv = dot(v, v);
        float f = aoDec(texelFetch(aoColor, q, 0).a).z > 0.0 ? wFull : wStat;
        occ += clamp(1.0 - vv / R2, 0.0, 1.0) * clamp(dot(n, v) * inversesqrt(vv + 1e-8) - 0.05, 0.0, 1.0) * f;
    }
    occ = clamp(occ / 12.0 * 3.0, 0.0, 1.0) * aoPar.y;
    return vec2(min(occ, 0.95), P.z);
}

vec2 psblur()
{
    ivec2 p = ivec2(gl_FragCoord.xy); vec2 c = texelFetch(aoIn, p, 0).xy; if (c.y > 1e5) return c;
    float s = c.x, ws = 1.0, tol = 0.03 * c.y + 0.02;
    for (int k = -4; k <= 4; k++) {
        if (k == 0) continue;
        ivec2 q = clamp(p + ivec2(aoPar.zw * float(k)), ivec2(0, 0), ivec2(aoHalf.xy) - 1);
        vec2 t = texelFetch(aoIn, q, 0).xy;
        float w = exp(-float(k * k) / 8.0) * clamp(1.0 - abs(t.y - c.y) / tol, 0.0, 1.0);
        s += t.x * w; ws += w;
    }
    return vec2(s / ws, c.y);
}

vec4 pscomp()
{
    ivec2 p = ivec2(gl_FragCoord.xy); float z = linD(rawD(p));
    if (z > 1e5) return vec4(1);
    ivec2 h = p / 2, o = ivec2((p.x & 1) != 0 ? 1 : -1, (p.y & 1) != 0 ? 1 : -1), m = ivec2(aoHalf.xy) - 1;
    vec2 t0 = texelFetch(aoIn, clamp(h, ivec2(0), m), 0).xy, t1 = texelFetch(aoIn, clamp(h + ivec2(o.x, 0), ivec2(0), m), 0).xy;
    vec2 t2 = texelFetch(aoIn, clamp(h + ivec2(0, o.y), ivec2(0), m), 0).xy, t3 = texelFetch(aoIn, clamp(h + o, ivec2(0), m), 0).xy;
    vec4 w = vec4(9, 3, 3, 1) / (abs(vec4(t0.y, t1.y, t2.y, t3.y) - z) + 0.01 * z + 1e-3);
    float ao = dot(w, vec4(t0.x, t1.x, t2.x, t3.x)) / dot(w, vec4(1));
    return vec4(vec3(1.0 - ao), 1);
}

void main()
{
    if (PASS == 0) o_color = vec4(psao(), 0, 0);
    else if (PASS == 1) o_color = vec4(psblur(), 0, 0);
    else o_color = pscomp();
}
