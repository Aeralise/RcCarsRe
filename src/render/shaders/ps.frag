#version 450
// The fixed-function pixel shader (HLSL psmain, d8d3d11.c): up to 4 texture stages from the Direct3D 8 stage
// states, the alpha test, the modern realtime shadow (SH_ARRAY), the experimental point lights (PLIGHT), Direct3D
// 8's fog, SSAO's weight in the frame's alpha. The comments of the HLSL apply line by line.
#extension GL_GOOGLE_include_directive : require
#include "d8common.glsl"
#define VSOUT in
#include "d8io.glsl"

layout(constant_id = 0) const bool PLIGHT = false;
layout(constant_id = 1) const bool SH_ARRAY = false;
layout(constant_id = 2) const bool TDEPTH = false;     // modern texture depth (an option on; src\modern\texdepth.c)

layout(set = 1, binding = 0) uniform sampler2D t0;
layout(set = 1, binding = 1) uniform sampler2D t1;
layout(set = 1, binding = 2) uniform sampler2D t2;
layout(set = 1, binding = 3) uniform sampler2D t3;
layout(set = 1, binding = 4) uniform samplerCube c0;
layout(set = 1, binding = 5) uniform samplerCube c1;
layout(set = 1, binding = 6) uniform samplerCube c2;
layout(set = 1, binding = 7) uniform samplerCube c3;
layout(set = 1, binding = 8) uniform sampler2DArrayShadow shadowMap;
layout(set = 1, binding = 9) uniform sampler2DArrayShadow staticMap;
layout(set = 1, binding = 10) uniform sampler2DArrayShadow charMap;
layout(set = 1, binding = 11) uniform sampler2D tdMap;
layout(set = 1, binding = 15) uniform sampler2D emMap;  // the stage's emissive companion (a night race; PLIGHT)  // TDEPTH: the draw's depth map with its stage's sampler

float tdHash(vec2 p)    // the integer hash of the HLSL (exact on every backend, so the grain's cells are the same)
{
    uint n = uint(int(p.x)) * 1597334677u ^ uint(int(p.y)) * 3812015801u;
    n = (n ^ (n >> 15)) * 0x2c1b3c6du; n = (n ^ (n >> 12)) * 0x297a2d39u; n ^= n >> 15;
    return float(n >> 8) * (1.0 / 16777216.0);
}
float tdNoise(vec2 p)
{
    vec2 c = floor(p), f = fract(p); f = f * f * (3.0 - 2.0 * f);
    return mix(mix(tdHash(c), tdHash(c + vec2(1, 0)), f.x), mix(tdHash(c + vec2(0, 1)), tdHash(c + 1.0), f.x), f.y);
}

layout(location = 0) out vec4 o_color;

vec4 arg(uint a, vec4 cur, vec4 t, vec4 d, vec4 tf)
{
    uint sel = a & 7u; vec4 v = d;
    if (sel == 1u) v = cur; else if (sel == 2u) v = t; else if (sel == 3u) v = tf; else if (sel == 4u) v = vec4(0);
    if ((a & 0x10u) != 0u) v = 1.0 - v;
    if ((a & 0x20u) != 0u) v = v.aaaa;
    return v;
}

vec4 op(uint o, vec4 a1, vec4 a2, vec4 cur, vec4 t, vec4 d, vec4 tf)
{
    if (o == 2u) return a1; if (o == 3u) return a2; if (o == 4u) return a1 * a2;
    if (o == 5u) return a1 * a2 * 2.0; if (o == 6u) return a1 * a2 * 4.0; if (o == 7u) return a1 + a2;
    if (o == 8u) return a1 + a2 - 0.5; if (o == 9u) return (a1 + a2 - 0.5) * 2.0; if (o == 10u) return a1 - a2;
    if (o == 11u) return a1 + a2 - a1 * a2;
    if (o == 12u) return mix(a2, a1, d.a); if (o == 13u) return mix(a2, a1, t.a);
    if (o == 14u) return mix(a2, a1, tf.a); if (o == 15u) return a1 + a2 * (1.0 - t.a);
    if (o == 16u) return mix(a2, a1, cur.a);
    if (o == 18u) return vec4(a1.rgb + a1.a * a2.rgb, a1.a);
    if (o == 19u) return vec4(a1.rgb * a2.rgb + a1.a, a1.a);
    if (o == 20u) return vec4((1.0 - a1.a) * a2.rgb + a1.rgb, a1.a);
    if (o == 21u) return vec4((1.0 - a1.rgb) * a2.rgb + a1.a, a1.a);
    if (o == 24u) return vec4(clamp(dot(a1.rgb - 0.5, a2.rgb - 0.5) * 4.0, 0.0, 1.0));
    return a1;
}

// the modern shadow map: the lit fraction of a cascade at uv, 16 compared taps on a Vogel disc
float shadowTaps(sampler2DArrayShadow m, uint c, vec2 uv, float z, vec2 g)
{
    vec4 cc = shCasc[c]; float r = max(shCascB[c].y, shInstP.y * cc.z), lit = 0.0;
    vec2 gs = vec2(g.x, -g.y) * (shMisc.y / cc.z);
    for (int t = 0; t < 16; t++) {
        float a = float(t) * 2.39996323, d = sqrt((float(t) + 0.5) / 16.0) * r;
        vec2 o = vec2(cos(a), sin(a)) * d;
        if (SH_ARRAY)
            lit += textureGrad(m, vec4(uv + o, float(c), z + dot(gs, o)), vec2(0), vec2(0));
        else
            lit += 1.0;
    }
    return lit / 16.0;
}

// how far a lightmapped receiver's own light map says it is in the level's shade (1: no light map): the level's map
// below drops the dynamic shadow only that much (as d8d3d11.c's HLSL)
float g_lmShade = 1.0;

bool shadowAt(uint c, vec3 ls0, vec3 nofs, vec2 g, out float lit, out float e)
{
    vec4 cc = shCasc[c]; vec3 ls = ls0 + nofs * shCascB[c].w;
    vec2 uv = vec2((ls.x - cc.x) * cc.z + 0.5, 0.5 - (ls.y - cc.y) * cc.z);
    vec2 m = min(uv, 1.0 - uv); float z = (ls.z - cc.w) * shMisc.y;
    e = min(m.x, m.y) - shCascB[c].z - max(shInstP.y * cc.z - shCascB[c].y, 0.0); lit = 1.0;
    if (e <= 0.0 || z <= 0.0 || z >= 1.0) return false;
    lit = shadowTaps(shadowMap, c, uv, z - shCascB[c].x - shInstP.x * shMisc.y, g);
    if (SH_ARRAY && shStat.z > 0.0 && shInst.w == 0u)
        lit = min(lit, shadowTaps(charMap, c, uv, z - shCascB[c].x - shInstP.x * shMisc.y, g));
    if (SH_ARRAY && shStat.x > 0.0 && lit < 1.0) {
        float tm = shStat.x / cc.z, sb = (shStat.y + 2.0 * max(abs(g.x), abs(g.y)) * tm + shInstP.x) * shMisc.y;
        vec2 o = shStat.xx * 0.5; float zs = z - sb, s = 0.0;
        s += textureGrad(staticMap, vec4(uv + vec2(-o.x, -o.y), float(c), zs), vec2(0), vec2(0));
        s += textureGrad(staticMap, vec4(uv + vec2(o.x, -o.y), float(c), zs), vec2(0), vec2(0));
        s += textureGrad(staticMap, vec4(uv + vec2(-o.x, o.y), float(c), zs), vec2(0), vec2(0));
        s += textureGrad(staticMap, vec4(uv + vec2(o.x, o.y), float(c), zs), vec2(0), vec2(0));
        lit = 1.0 - (1.0 - lit) * mix(1.0, s * 0.25, g_lmShade);
    }
    return true;
}

#define STAGE(n, T, C, TC) \
    if (alive && colorOp[n] != 1u) { \
        vec4 t = vec4(0, 0, 0, 1); \
        if (hasTex[n] == 2u) t = texture(C, TC.xyz); else if (hasTex[n] != 0u) t = texture(T, TC.xy); \
        vec4 c = op(colorOp[n], arg(colorArg1[n], cur, t, d, tf), arg(colorArg2[n], cur, t, d, tf), cur, t, d, tf); \
        float a = cur.a; \
        if (alphaOp[n] != 1u) a = op(alphaOp[n], arg(alphaArg1[n], cur, t, d, tf), arg(alphaArg2[n], cur, t, d, tf), cur, t, d, tf).a; \
        cur = clamp(vec4(c.rgb, a), 0.0, 1.0); \
    } else alive = false;

// (modern Night, 2026-12-04) a head lamp's shadow: the lit share of wp (normal n) in lamp shadow s, its layer
// plShL.x + s of the shadow map, 3 x 3 compared taps; outside its frustum lit (as the HLSL's lampShadow)
float lampShadow(uint s, vec3 wp, vec3 n, float dist)
{
    if (!SH_ARRAY) return 1.0;
    vec4 p = vec4(wp + n * (0.004 + 0.002 * dist), 1.0);
    vec4 c = vec4(dot(p, plShM[s * 4u]), dot(p, plShM[s * 4u + 1u]), dot(p, plShM[s * 4u + 2u]), dot(p, plShM[s * 4u + 3u]));
    if (c.w <= 1e-4) return 1.0;
    vec3 q = c.xyz / c.w;
    if (abs(q.x) >= 1.0 || abs(q.y) >= 1.0 || q.z <= 0.0 || q.z >= 1.0) return 1.0;
    vec2 uv = vec2(0.5 + 0.5 * q.x, 0.5 - 0.5 * q.y); float lit = 0.0, z = q.z - plShL.z;
    for (int y = -1; y <= 1; y++)
        for (int x = -1; x <= 1; x++)
            lit += texture(shadowMap, vec4(uv + vec2(x, y) * plShL.y * 1.5, plShL.x + float(s), z));
    return lit / 9.0;
}

void main()
{
    vec4 d = io_col, cur = io_col, tf = tfactor; bool alive = true; float aoW = 1.0;
    // TDEPTH (the HLSL's comments apply): the frame from the derivatives, parallax occlusion on the ground
    vec4 tc0 = io_tc0, tc1 = io_tc1, tc2 = io_tc2, tc3 = io_tc3;
    uint tdS = tdCtl.y, tdLs = tdCtl.z;
    bool tdOn = TDEPTH && tdCtl.x != 0u && io_wpos.w > 0.5;
    vec2 tdUv = vec2(0), tdLuv = vec2(0), tdDu1 = vec2(0), tdDu2 = vec2(0), tdLd1 = vec2(0), tdLd2 = vec2(0);
    vec3 tdDp1 = vec3(0), tdDp2 = vec3(0), tdN = vec3(0, 1, 0), tdV = tdN, tdGu = vec3(0), tdGv = vec3(0);
    float tdDist = 0.0; vec4 tdM = vec4(0.5, 0.5, 1, 0);
    if (TDEPTH) {
        tdUv = tdS == 0u ? tc0.xy : tdS == 1u ? tc1.xy : tdS == 2u ? tc2.xy : tc3.xy;
        tdLuv = tdLs == 1u ? tc0.xy : tdLs == 2u ? tc1.xy : tdLs == 3u ? tc2.xy : tc3.xy;
        tdDp1 = dFdx(io_wpos.xyz); tdDp2 = dFdy(io_wpos.xyz);
        tdDu1 = dFdx(tdUv); tdDu2 = dFdy(tdUv); tdLd1 = dFdx(tdLuv); tdLd2 = dFdy(tdLuv);
    }
    if (tdOn) {
        tdDist = length(io_wv); tdV = io_wv / max(tdDist, 1e-5);
        vec3 fn = cross(tdDp1, tdDp2); float fl = dot(fn, fn);
        fn = fl > 1e-24 ? fn * inversesqrt(fl) : tdV;
        if (dot(fn, tdV) < 0.0) fn = -fn;
        float nl = dot(io_wn, io_wn); tdN = nl > 1e-12 ? io_wn * inversesqrt(nl) : fn;
        if (dot(tdN, fn) < 0.0) tdN = -tdN;
        vec3 p2 = cross(tdDp2, tdN), p1 = cross(tdN, tdDp1); float det = dot(tdDp1, p2);
        if (abs(det) > 1e-30) { tdGu = (p2 * tdDu1.x + p1 * tdDu2.x) / det; tdGv = (p2 * tdDu1.y + p1 * tdDu2.y) / det; }
        if (tdP.w > 0.0 && tdDist < tdQ.z && tdN.y > 0.5) {
            float ndv = max(dot(tdN, tdV), 0.2);
            vec2 pd = -vec2(dot(tdGu, tdV), dot(tdGv, tdV)) / ndv * tdP.w * clamp((tdQ.z - tdDist) / (tdQ.z * 0.3), 0.0, 1.0) *
                      clamp((tdN.y - 0.5) * 4.0, 0.0, 1.0);
            float n = mix(12.0, 5.0, ndv), st = 1.0 / n, L = 0.0, Lp = 0.0;
            // (2026-12-04, a player: the cars' wheels floated with the parallax on) the geometry's plane is the
            // height map's mean (its smallest mip), not its top: the ray enters at depth b, at ub = uv - pd b, so
            // the bumps rise over the plane the wheels touch and the hollows sink under it
            float b = 1.0 - textureLod(tdMap, tdUv, 14.0).b; vec2 ub = tdUv - pd * b;
            float h = textureGrad(tdMap, ub, tdDu1, tdDu2).b, dp = 1.0 - h;
            for (int k = 0; k < 12; k++) {
                if (L >= 1.0 - h || k >= int(n)) break;
                Lp = L; dp = (1.0 - h) - L; L += st;
                h = textureGrad(tdMap, ub + pd * L, tdDu1, tdDu2).b;
            }
            float dc = (1.0 - h) - L, Lh = mix(Lp, L, clamp(dp / max(dp - dc, 1e-5), 0.0, 1.0));
            vec2 off = pd * (Lh - b), u0 = tdUv;
            if (tc0.xy == u0) tc0.xy += off; if (tc1.xy == u0) tc1.xy += off;
            if (tc2.xy == u0) tc2.xy += off; if (tc3.xy == u0) tc3.xy += off;
            tdUv += off;
        }
        if (tdP.x > 0.0 || tdP.z > 0.0) tdM = textureGrad(tdMap, tdUv, tdDu1, tdDu2);
    }
    STAGE(0, t0, c0, tc0) STAGE(1, t1, c1, tc1) STAGE(2, t2, c2, tc2)
    STAGE(3, t3, c3, tc3)
    // the realtime shadow worked out before texture depth's relief (TDEPTH takes the lit share as its sun's reach;
    // 2026-12-12, the user: the shadow was lost with the depth options on), applied after the alpha test below
    float shK = 1.0, shLit = 1.0, shFacing = 1.0;
    if (shadowCtl.x != 0u) {
        float k = shadowParam.x;
        if (shadowCtl.y != 0u) {
            uint n = shadowCtl.y - 1u;
            vec2 luv = n == 1u ? io_tc1.xy : n == 2u ? io_tc2.xy : io_tc3.xy;
            vec3 lm = n == 1u ? texture(t1, luv).rgb : n == 2u ? texture(t2, luv).rgb : texture(t3, luv).rgb;
            k = min(1.0, shadowParam.x / max(dot(lm, vec3(1.0 / 3.0)), 0.001));
            g_lmShade = clamp((0.85 - dot(lm, vec3(1.0 / 3.0))) / max(0.85 - shadowParam.x, 0.05), 0.0, 1.0);
        } else if (shInst.z != 0u) {
            k = min(1.0, max(io_spos.w, shadowParam.x / max(shInstP.z, 0.001)));
        } else if (shInst.y != 0u) {
            k = min(1.0, shadowParam.x / max(dot(tf.rgb, vec3(1.0 / 3.0)), 0.001));
        }
        vec3 sn = io_aux.xyz; float snl = dot(sn, sn); bool hasN = shInst.x != 0u && snl > 1e-10;
        sn = hasN ? sn * inversesqrt(snl) : vec3(0);
        vec3 ls = io_spos.xyz, dx = dFdx(ls), dy = dFdy(ls);
        float det = dx.x * dy.y - dx.y * dy.x;
        vec2 g = abs(det) > 1e-24 ? vec2(dy.y * dx.z - dx.y * dy.z, dx.x * dy.z - dy.x * dx.z) / det : vec2(0);
        g = clamp(g, -shMisc.w, shMisc.w);
        float lit = 1.0, e = 0.0, lit2 = 1.0, e2 = 0.0, cov = 0.0; uint n = uint(shMisc.x);
        for (uint c = 0u; c < n; c++)
            if (shadowAt(c, ls, sn, g, lit, e)) {
                cov = 1.0;
                if (c + 1u == n) cov = clamp((e + shCascB[c].z) * 16.0, 0.0, 1.0);
                else if (e < shMisc.z && shadowAt(c + 1u, ls, sn, g, lit2, e2)) lit = mix(lit2, lit, e / shMisc.z);
                break;
            }
        vec3 fn = cross(dFdx(ls), dFdy(ls)); float fl = dot(fn, fn);
        fn = fl > 1e-24 ? fn * inversesqrt(fl) : vec3(0, 0, -1);
        if (dot(fn, ls - shEye.xyz) > 0.0) fn = -fn;
        vec3 vn = io_aux.xyz; float vl = dot(vn, vn);
        if (vl > 1e-10) { vn *= inversesqrt(vl); fn = dot(vn, fn) < 0.0 ? -vn : vn; }
        float facing = shEye.w > 0.0 ? clamp(-fn.z * 5.0, 0.0, 1.0) : 1.0;
        lit = mix(1.0, lit, cov * facing);
        shK = k; shLit = lit; shFacing = facing;
    }
    if (tdOn) {
        vec3 L = tdL.xyz, Np = tdN; float sunVis = 1.0;
        if (tdLs != 0u) {
            vec3 lmc = tdLs == 1u ? textureGrad(t0, tdLuv, tdLd1, tdLd2).rgb : tdLs == 2u ? textureGrad(t1, tdLuv, tdLd1, tdLd2).rgb :
                       tdLs == 3u ? textureGrad(t2, tdLuv, tdLd1, tdLd2).rgb : textureGrad(t3, tdLuv, tdLd1, tdLd2).rgb;
            sunVis = clamp((dot(lmc, vec3(1.0 / 3.0)) - 0.25) * 2.5, 0.0, 1.0);
        }
        if (tdP.x > 0.0) {
            vec2 m = tdM.rg * 2.0 - 1.0; vec3 tn = vec3(m * tdP.x, sqrt(clamp(1.0 - dot(m, m), 0.0, 1.0)));
            float g2 = max(dot(tdGu, tdGu), dot(tdGv, tdGv));
            if (g2 > 1e-20) { float s = inversesqrt(g2); Np = normalize(tdGu * (s * tn.x) + tdGv * (s * tn.y) + tdN * tn.z); }
        }
        if ((tdCtl.w & 0x100u) != 0u) sunVis = 1.0 - 0.5 * clamp(io_spos.w, 0.0, 1.0);
        sunVis *= shLit;    // (in a realtime shadow no sun relief, no highlight: the ambient relief)
        float nl0 = dot(tdN, L), nl1 = dot(Np, L);
        float rg = (tdCtl.w & 2u) != 0u ? 1.5 : 0.9;
        float r = 1.0 + rg * sunVis * (nl1 - nl0) + 0.5 * (1.0 - sunVis) * (Np.y - tdN.y);
        cur.rgb = clamp(cur.rgb * clamp(r, 0.4, 1.8), 0.0, 1.0);
        if (tdP.y > 0.0 && tdDist < tdQ.y) {
            vec3 an = abs(tdN);
            vec2 p = an.y >= max(an.x, an.z) ? io_wpos.xz : an.x >= an.z ? io_wpos.zy : io_wpos.xy;
            float fp = max(length(tdDp1), length(tdDp2)) * tdQ.x * 2.7;
            float fade = clamp((tdQ.y - tdDist) / (tdQ.y * 0.5), 0.0, 1.0) * clamp(1.5 - fp, 0.0, 1.0);
            float nz = tdNoise(p * tdQ.x) * 0.55 + tdNoise(p * (tdQ.x * 2.7) + 17.3) * 0.45;
            cur.rgb = clamp(cur.rgb * (1.0 + tdP.y * 2.0 * (nz - 0.5) * fade), 0.0, 1.0);
        }
        if (tdP.z > 0.0) {
            float g = tdM.a, pw = exp2(3.0 + 5.0 * g); vec3 H = normalize(L + tdV);
            float vis = sunVis * clamp(nl0 * 4.0 + 0.2, 0.0, 1.0);
            float sp = pow(clamp(dot(Np, H), 0.0, 1.0), pw) * (pw + 8.0) / 50.0 * g * tdP.z * vis;
            cur.rgb = clamp(cur.rgb + sp * 0.5 * vec3(1, 0.97, 0.9), 0.0, 1.0);
        }
        if (tdQ.w == 1.0) cur.rgb = Np * 0.5 + 0.5; else if (tdQ.w == 2.0) cur.rgb = vec3(r * 0.5); else if (tdQ.w == 3.0) cur.rgb = vec3(tdM.a);
    }
    // modern Snow (src\modern\snow.c; as d8d3d11.c's HLSL): the level's up-facing surfaces under snow
    if (snCtl.x != 0u && io_wpos.w > 0.5) {
        if (snCtl.y != 0u) {
            cur.rgb = mix(cur.rgb, vec3(0.74, 0.84, 0.9) * (0.75 + 0.25 * dot(cur.rgb, vec3(1.0 / 3.0))), 0.7);
            cur.a = max(cur.a, 0.93);
        }
        vec3 sfn = cross(dFdx(io_wpos.xyz), dFdy(io_wpos.xyz)); float sfl = dot(sfn, sfn);
        if (sfl > 1e-24) {
            sfn *= inversesqrt(sfl) * snP.w; if (dot(sfn, snE.xyz - io_wpos.xyz) < 0.0) sfn = -sfn;
            vec2 sq = io_wpos.xz * 0.7, sf = floor(sq), sw = sq - sf; sw = sw * sw * (3.0 - 2.0 * sw);
            vec4 sh = fract(sin(vec4(dot(sf, vec2(12.99, 78.23)), dot(sf + vec2(1, 0), vec2(12.99, 78.23)),
                                     dot(sf + vec2(0, 1), vec2(12.99, 78.23)), dot(sf + 1.0, vec2(12.99, 78.23)))) * 43758.55);
            float snz = mix(mix(sh.x, sh.y, sw.x), mix(sh.z, sh.w, sw.x), sw.y);
            float sup = snCtl.z != 0u ? 0.62 + 0.38 * abs(sfn.y) : sfn.y;
            float cov = clamp((sup - snP.y) * snP.z + (snz - 0.5) * 0.6, 0.0, 1.0) * snP.x;
            vec3 snow = vec3(0.93, 0.95, 1.0) * clamp(0.55 + 0.8 * dot(cur.rgb, vec3(1.0 / 3.0)), 0.0, 1.0);
            cur.rgb = mix(cur.rgb, snow, cov);
        }
    }
    if (alphaTest.x != 0u) {
        float a = cur.a * 255.0, r = float(alphaTest.z); uint f = alphaTest.y; bool keep = true;
        if (f == 1u) keep = false; else if (f == 2u) keep = a < r; else if (f == 3u) keep = a == r;
        else if (f == 4u) keep = a <= r; else if (f == 5u) keep = a > r; else if (f == 6u) keep = a != r;
        else if (f == 7u) keep = a >= r;
        if (!keep) discard;
    }
    if (shadowCtl.x != 0u) {
        cur.rgb *= mix(shK, 1.0, shLit);
        aoW *= mix(1.0, 0.6, shLit * shFacing);
    }
    if (PLIGHT && plCtl.x != 0u) {
        vec3 wp = io_wpos.xyz, fn = cross(dFdx(wp), dFdy(wp)), n = io_wn;
        float fl = dot(fn, fn), nl = dot(n, n);
        fn = fl > 1e-20 ? fn * inversesqrt(fl) : vec3(0, 1, 0);
        if (dot(fn, io_wv) < 0.0) fn = -fn;
        n = nl > 1e-12 ? n * inversesqrt(nl) : fn;
        vec3 sum = vec3(0);
        for (uint k = 0u; k < plCtl.y; k++) {
            if ((plCtl.z & (1u << k)) == 0u) continue;
            vec3 L = plPos[k].xyz - wp; float d2 = dot(L, L), r2 = plPos[k].w * plPos[k].w;
            if (d2 >= r2) continue;
            float t = 1.0 - d2 / r2, sp = 1.0;
            vec3 Ln = L * inversesqrt(max(d2, 1e-8));
            if (dot(plDir[k].xyz, plDir[k].xyz) > 0.0)
                sp = smoothstep(plDir[k].w, mix(plDir[k].w, 1.0, 0.3), dot(-Ln, plDir[k].xyz));
            if (plCol[k].w > 0.5 && sp > 0.0) sp *= lampShadow(uint(plCol[k].w - 0.5), wp, n, sqrt(d2));
            sum += plCol[k].rgb * (t * t * sp) * max(dot(n, Ln), plView.x);
        }
        vec3 base = plAmb.w > 0.0 ? plAmb.rgb : vec3(1.0);
        cur.rgb = clamp(cur.rgb * (base + plDraw.x * sum) + plEmis.rgb, 0.0, 1.0);
    }
    if (PLIGHT && emCtl.x != 0u) {      // (modern, a night race) the emissive companion added after the light
        uint emS = emCtl.y;
        vec2 emUv = emS == 0u ? tc0.xy : emS == 1u ? tc1.xy : emS == 2u ? tc2.xy : tc3.xy;
        vec4 em4 = texture(emMap, emUv);
        vec3 em = em4.rgb;
        float emRed = clamp((em.r - max(em.g, em.b)) * 2.0, 0.0, 1.0) * em4.a;    // a tail lamp's red: emP.y braking
        float emOn = em4.a + (1.0 - em4.a) * emP.z;     // alpha 0 (a mod's <name>_emitboost): lit only while boosting
        cur.rgb = clamp(cur.rgb + em * emP.x * emOn * (1.0 + (max(emP.y, 1.0) - 1.0) * emRed), 0.0, 1.0);
    }
    if (fogCtl.x != 0u) {
        float f = io_aux.w;
        if (fogCtl.y != 0u) f = fogFactor(fogCtl.y, (fogCtl.w & 1u) != 0u ? 1.0 / gl_FragCoord.w : gl_FragCoord.z);
        cur.rgb = mix(fogColor.rgb, cur.rgb, f);
        aoW *= f;
    }
    if (aoCtl.x != 0u && aoCtl.y == 0u) cur.a = (aoP.y * 128.0 + aoP.x * 64.0 + roundEven(clamp(aoW, 0.0, 1.0) * 63.0)) / 255.0;
    o_color = cur;
}
