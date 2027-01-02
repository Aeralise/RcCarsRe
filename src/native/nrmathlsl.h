/* the native renderer (RC_NATIVE_RENDER): the HLSL of the material system and the depth particles (2026-12-28; new code, not in
 * the original; research\reimpl\material_system.md). Hand-written, not generated (nrfxhlsl.h is the generated one).
 * Registers: cbuffer CbDfx b11 (nrfx.h NRDFXC), the detail layers t19 (a Texture2DArray, slice = MATD_* kind - 1),
 * the scene's depth copy t21, the wrapping sampler s8. The pixel shader blocks:
 *   s_dfxLib   declarations and functions (after nrfxhlsl.h's s_fxLib);
 *   s_mtPre    replaces s_fxTdPre with [Surfaces] Materials: the frame, the detail layer's plane, parallax occlusion
 *              (the detail's pebbles / clods, or the texture's height) with its self-shadow;
 *   s_mtPost   replaces s_fxTdPost: the normal (texture + detail), the relief as a relighting ratio of the baked
 *              light, GGX specular, the detail's albedo, wetness and puddles, the sand's sparkle;
 *   s_partPs   DepthParticles: a 2D particle's sphere normal, sun / ambient light, the realtime shadow, density, soft
 *              against the scene's depth. */
#ifndef NRMATHLSL_H
#define NRMATHLSL_H

static const char s_dfxLib[] =
    "cbuffer CbDfx : register(b11) { float4 mtA, mtB, mtC, dfEye, dfSun, dfSunDir; row_major float4x4 dfInvView;\n"
    "  row_major float4x4 dfShVP; float4 dfProj, dfPart, dfPartL, dfCloud, dfSky;\n"
    "  row_major float4x4 wrView; float4 wrProj, wrVp, wrOn; float4 dmWin, dmTex; };\n"
    "Texture2D<float2> dmMap : register(t32); Texture2D<float2> dmTread : register(t33); Texture2D<float> dmOcc : register(t34); Texture2D dmDirt : register(t35);\n"
    "Texture2D wrCol : register(t16);\n"
    "Texture2DArray dtlMap : register(t19); SamplerState dfSmp : register(s8);\n"
    "#ifdef DEPTH_MS\n"
    "Texture2DMS<float> scnDepth : register(t21);\n"
    "float dfSceneZ(float2 px) { return scnDepth.Load(int2(px), 0); }\n"
    "Texture2DMS<float> wrDep : register(t17);\n"
    "float wrZ(int2 p) { return wrDep.Load(p, 0); }\n"
    "#else\n"
    "Texture2D<float> scnDepth : register(t21);\n"
    "float dfSceneZ(float2 px) { return scnDepth.Load(int3(px, 0)); }\n"
    "Texture2D<float> wrDep : register(t17);\n"
    "float wrZ(int2 p) { return wrDep.Load(int3(p, 0)); }\n"
    "#endif\n"
    "float dfHash(float2 p) { uint n = (uint)(int)p.x * 1597334677u ^ (uint)(int)p.y * 3812015801u;\n"
    "  n = (n ^ (n >> 15)) * 0x2c1b3c6du; n = (n ^ (n >> 12)) * 0x297a2d39u; n ^= n >> 15;\n"
    "  return (float)(n >> 8) * (1.0 / 16777216.0); }\n"
    /* the wheels' deformation map (nrdeform.h) at the world's x, z: its share there, the ground's height (m, 0 untouched) */
    "float dmIn(float2 p, float h) { float2 d = abs(p - dmWin.xy); return saturate((h - max(d.x, d.y)) / (0.15 * h)); }\n"
    "float dmH(float2 p) { float2 v = dmMap.SampleLevel(dfSmp, p * dmTex.x, 0); return v.y - v.x; }\n"
    "float dmT(float2 p) { float2 v = dmTread.SampleLevel(dfSmp, p * dmTex.y, 0); return v.x * v.y; }\n"
    "float dfNoise(float2 p) { float2 c = floor(p), f = p - c; f = f * f * (3 - 2 * f);\n"
    "  return lerp(lerp(dfHash(c), dfHash(c + float2(1, 0)), f.x), lerp(dfHash(c + float2(0, 1)), dfHash(c + 1), f.x), f.y); }\n"
    /* the depth of the snow lying at a point of the ground (m), n its face's normal (nfieldhlsl.h; psmain only: particles
     * have no snP) */
    "\n#ifdef SNOW_M\nfloat gndSnow(float3 p, float3 n) { return snowDepth(p, n) * SNOW_M; }\n#endif\n"
    /* the standing water: broad hollows (a slow noise over the ground), their shore following the texture's dips; the same on
     * every ground, so that water runs on over the seam of two (porous: not used now) */
    "float dfHollow(float2 p, float cv, float porous) {\n"
    "  return dfNoise(p * 0.7) * 0.6 + dfNoise(p * 2.1 + 7.3) * 0.4 + (cv - 0.5) * 0.16 - 0.05; }\n"
    "float dfPuddle(float2 p, float cv, float porous) { return smoothstep(0.53, 0.66, dfHollow(p, cv, porous)); }\n"
    /* what a wet surface at P mirrors along R: a march through the frame before; no hit = the sky where the ray ends on
     * the picture, else the fog's colour; mip: its blur */
    /* (a ray that finds nothing gets the sky, dimmed where a roof covers the place it leaves over; a hit runs out into that
     * sky towards the picture's edge and with the distance, so there is no border between the two) */
    "float3 dfMirror(float3 P, float3 R, float mip) {\n"
    "  float op = 0.5 * (skyOpenN(P, 1) + skyOpenN(P + float3(R.x, 0, R.z) * 2, 1));\n"
    "  float3 sky = dfSky.rgb * lerp(1.12, 0.85, saturate(R.y)) * lerp(0.22, 1, op); if (wrOn.x <= 0) return sky;\n"
    "  float3 p = mul(float4(P, 1), wrView).xyz, d = mul(R, (float3x3)wrView); float s = 0.12, s0 = 0; float2 uv = 0, sz; float ok = 0;\n"
    "  [loop] for (int k = 0; k <= 16; k++) {\n"
    "    float3 q = k < 16 ? p + d * s : d; if (q.z <= 0.02) break;\n"
    "    float2 t = float2(q.x * wrProj.x, -q.y * wrProj.y) / q.z * 0.5 + 0.5; if (any(t < 0) || any(t > 1)) { if (k == 16) break; k = 15; continue; }\n"
    "    if (k == 16) { uv = t; ok = 0.9; break; }\n"
    "    float ez = wrProj.w / min(wrZ(int2(wrVp.xy + t * wrVp.zw)) - wrProj.z, -1e-7);\n"
    "    if (ez < q.z - 0.02 && ez > q.z - 0.1 - s * 0.6) {\n"
    "      uv = t; ok = 1; float a = s0, b = s;\n"                /* (between the last two steps: where it went in) */
    "      [unroll] for (int j = 0; j < 4; j++) { float c = 0.5 * (a + b); float3 r = p + d * c; float2 u = float2(r.x * wrProj.x, -r.y * wrProj.y) / max(r.z, 0.02) * 0.5 + 0.5;\n"
    "        if (any(u < 0) || any(u > 1)) break; float e = wrProj.w / min(wrZ(int2(wrVp.xy + u * wrVp.zw)) - wrProj.z, -1e-7);\n"
    "        if (e < r.z - 0.01) { b = c; uv = u; } else a = c; }\n"
    "      ok = 1 - 0.5 * smoothstep(6, 23, b); break; }\n"
    "    s0 = s; s *= 1.42;\n"
    "  }\n"
    "  if (ok <= 0) return sky;\n"
    "  float2 eg = min(uv, 1 - uv); ok *= smoothstep(0, 0.22, min(eg.x, eg.y)); wrCol.GetDimensions(sz.x, sz.y);\n"
    "  return lerp(sky, wrCol.SampleLevel(dfSmp, (wrVp.xy + uv * wrVp.zw) / sz, mip).rgb, ok);\n"
    "}\n"
    /* raindrop rings on a puddle: the normal's tilt (world x, z) of the rings of the cells around p */
    "float2 dfRipple(float2 p, float t) {\n"
    "  float2 g = 0, c0 = floor(p);\n"
    "  [unroll] for (int y = -1; y <= 1; y++) [unroll] for (int x = -1; x <= 1; x++) {\n"
    "    float2 c = c0 + float2(x, y); float h = dfHash(c * 7.0 + 11.0), ph = frac(t * 0.9 + h);\n"
    "    float2 d = p - (c + float2(dfHash(c * 13.0 + 1.0), dfHash(c * 17.0 + 5.0))); float r = length(d);\n"
    "    float w = r - ph * 0.9; float k = exp(-w * w * 180.0) * (1 - ph) * (1 - ph);\n"
    "    g += d / max(r, 1e-3) * sin(w * 60.0) * k;\n"
    "  }\n"
    "  return g;\n"
    "}\n";

/* (rain) Rain3D in a rainy weather, PF_RP, before nraindrop.h's s_rainDropLib: what that needs (nrain.c nrainGroundBegin
 * fills t44), and the puddles' mask for the rain's splashes and marks */
static const char s_rainPudLib[] =
    "#define RAIN_PUD 1\n"
    "Buffer<float4> rdB : register(t44); Texture2D<float2> rdHm : register(t45); Texture2D<float> rdDm : register(t46);\n"
    "#define RD_CLOCK rdB[0].x\n#define RD_SLOT rdB[0].y\n#define RD_DOWN rdB[0].z\n#define RD_HIST(n) rdB[4 + ((n) >> 2)][(n) & 3u]\n"
    "#define RD_SZ rdB[1]\n#define RD_WIN rdB[2]\n#define RD_SEA rdB[3]\n#define RD_H rdHm\n#define RD_D rdDm\n"
    /* (rain) the larger rings of the wheels and of what drips from the roofs (nrwater.h): the slope at p, as rainRings */
    "float2 wheelRings(float3 p, float foot) {\n"
    "  float2 g = 0; int n = (int)rdB[3].w;\n"
    "  [loop] for (int i = 0; i < n; i++) {\n"
    "    float4 r = rdB[20 + i]; float2 d = p.xz - r.xy; float d2 = dot(d, d); if (d2 > 0.36) continue;\n"
    "    float age = rdB[0].x - r.z; if (age < 0 || age > 1) continue;\n"
    "    float l = sqrt(d2), R = 0.015 + (0.30 + 0.20 * r.w) * age, la = max(0.022 + 0.022 * r.w, foot * 2.5), w = (l - R) / la; if (w > 0.75 || w < -2.25) continue;\n"
    "    float env = w > 0 ? 1 - w / 0.75 : 1 + w / 2.25; g += d / max(l, 1e-4) * ((0.25 + 0.7 * r.w) * (1 - age) * min(0.05 / la, 1) * env * cos(w * 6.28318));\n"
    "  }\n"
    "  return g;\n"
    "}\n";

/* psmain before the stages ([Surfaces] Materials): TDEPTH's frame, the detail layer's coordinates, parallax */
static const char s_mtPre[] =
    "  float4 tc0 = i.tc0, tc1 = i.tc1, tc2 = i.tc2, tc3 = i.tc3;\n"
    "  uint tdS = tdCtl.y, tdLs = tdCtl.z; bool tdOn = tdCtl.x != 0 && i.wpos.w > 0.5;\n"
    "  float2 tdUv = tdS == 0 ? tc0.xy : tdS == 1 ? tc1.xy : tdS == 2 ? tc2.xy : tc3.xy;\n"
    "  float2 tdLuv = tdLs == 1 ? tc0.xy : tdLs == 2 ? tc1.xy : tdLs == 3 ? tc2.xy : tc3.xy;\n"
    "  float3 tdDp1 = ddx(i.wpos.xyz), tdDp2 = ddy(i.wpos.xyz);\n"
    "  float2 tdDu1 = ddx(tdUv), tdDu2 = ddy(tdUv), tdLd1 = ddx(tdLuv), tdLd2 = ddy(tdLuv);\n"
    "  float3 tdN = float3(0, 1, 0), tdV = tdN, tdGu = 0, tdGv = 0; float tdDist = 0; float4 tdM = float4(0.5, 0.5, 0.5, 0.5);\n"
    "  float tdSelf = 1, dtFp = 1, dtFade = 0, tdHgt = 0.5; float3 dtU = float3(1, 0, 0), dtV = float3(0, 0, 1);\n"
    "  float3 dmP = i.wpos.xyz, dmN = 0; float dmA = 0, dmD = 0, dmS = 1, dmG = 0, dmSn = 0, dmHw = 0; float2 dmHd = float2(1, 0);\n"
    "  float2 dtP = 0, dtD1 = 0, dtD2 = 0; float4 dtM = float4(0.5, 0.5, 0.5, 0.5);\n"
    "  [branch] if (tdOn) {\n"
    "    tdDist = length(i.wv); tdV = i.wv / max(tdDist, 1e-5);\n"
    "    float3 fn = cross(tdDp1, tdDp2); float fl = dot(fn, fn);\n"
    "    fn = fl > 1e-24 ? fn * rsqrt(fl) : tdV;\n"
    "    if (dot(fn, tdV) < 0) fn = -fn;\n"
    "    float nl = dot(i.wn, i.wn); tdN = nl > 1e-12 ? i.wn * rsqrt(nl) : fn;\n"
    "    if (dot(tdN, fn) < 0) tdN = -tdN;\n"
    "    float3 p2 = cross(tdDp2, tdN), p1 = cross(tdN, tdDp1); float det = dot(tdDp1, p2);\n"
    "    if (abs(det) > 1e-30) { tdGu = (p2 * tdDu1.x + p1 * tdDu2.x) / det; tdGv = (p2 * tdDu1.y + p1 * tdDu2.y) / det; }\n"
    "    float ndv = max(dot(tdN, tdV), 0.15);\n"
    /* the wheels' ruts ([Surfaces] DepthTracks): the view ray through the deformation map's relief, from the highest rim
     * down to the deepest floor; the point it meets carries the surface on (its texture, its detail); its normal, the
     * walls' shadow towards the sun, a contact shade */
    "    dmA = mtA.x > 0 && tdN.y > 0.5 && dmOcc.Load(int3((int2)floor(i.wpos.xz * 3.125) & 127, 0)) > 0 ? dmIn(i.wpos.xz, dmWin.z) : 0;\n"
    /* (0.5, GroundBlend: a ramp's or a stone's foot under the loose ground: the print where the ground covers it) */
    "\n#ifdef GBDM\n    if (mtA.x < 0.75) dmA *= smoothstep(0.15, 0.7, gbA);\n#else\n    if (mtA.x < 0.75) dmA = 0;\n#endif\n"
    "    [branch] if (dmA > 0) {\n"
    /* (snow: the print is as deep as the snow lies; where none lies the ground's own rule holds) */
    "      if (mtA.x > 1.5) { dmSn = gndSnow(i.wpos.xyz, tdN); dmA *= max(saturate(dmSn / 0.022), mtA.x > 2.5 ? 0.45 : 0); }\n"
    "      const float R = 0.018, Dm = 0.026; float nv = max(dot(tdN, tdV), 0.1); float3 T = tdV / nv - tdN;\n"
    "      int n = (int)clamp(length(T.xz) * (R + Dm) / 0.010, 5, 32); float st = (R + Dm) / n, z = R, h = dmA * dmH(dmP.xz + T.xz * z), zu = z, hu = h;\n"
    "      [loop] for (int k = 0; k < 32; k++) { if (h >= z || k >= n) break; zu = z; hu = h; z -= st; h = dmA * dmH(dmP.xz + T.xz * z); }\n"
    "      [unroll] for (int kb = 0; kb < 3; kb++) { float zm = 0.5 * (zu + z), hm = dmA * dmH(dmP.xz + T.xz * zm);\n"
    "        if (hm >= zm) { z = zm; h = hm; } else { zu = zm; hu = hm; } }\n"
    "      float ga = max(zu - hu, 0), gb = max(h - z, 0); z = lerp(zu, z, ga / max(ga + gb, 1e-7));\n"
    "      float3 offD = T * z; dmP += offD; float2 off = float2(dot(tdGu, offD), dot(tdGv, offD)), u0 = tdUv;\n"
    "      if (all(tc0.xy == u0)) tc0.xy += off; if (all(tc1.xy == u0)) tc1.xy += off;\n"
    "      if (all(tc2.xy == u0)) tc2.xy += off; if (all(tc3.xy == u0)) tc3.xy += off;\n"
    "      tdUv += off;\n"
    "      float2 q = dmP.xz; const float e = 0.01; float2 ex = float2(e, 0), ez = float2(0, e);\n"
    "      float hx = dmH(q + ex), hX = dmH(q - ex), hz = dmH(q + ez), hZ = dmH(q - ez), hc = dmH(q);\n"
    "      float3 g = float3(hx - hX, 0, hz - hZ) * (dmA / (2 * e));\n"
    "      float2 dv = dmMap.SampleLevel(dfSmp, q * dmTex.x, 0); dmD = saturate(dv.x * 150) * dmA;\n"
    /* (the print's tread in the floor: 3 mm, near the camera and while its texel is not smaller than a pixel) */
    "      float fw = min(length(tdDp1), length(tdDp2)), ta = dmIn(q, dmTex.z) * saturate(2 - fw * 400) * dmD;\n"
    /* (straw keeps no tread: the map holds the way's direction there, the stalks lie along it) */
    "      if (((uint)mtA.w & 0x100) != 0 && mtA.x < 1.5) { float2 v = dmTread.Load(int3((int2)floor(q * dmTex.y * 4096.0) & 4095, 0));\n"
    "        dmHw = smoothstep(0.15, 0.45, v.y) * dmIn(q, dmTex.z) * smoothstep(0.1, 0.5, dmD); sincos(floor(v.x * 16 + 0.5) * 0.19634954, dmHd.y, dmHd.x); ta = 0; }\n"
    "      if (ta > 0) { const float t = 0.0025; float2 tx = float2(t, 0), tz = float2(0, t);\n"
    "        g += float3(dmT(q + tx) - dmT(q - tx), 0, dmT(q + tz) - dmT(q - tz)) * ((mtA.x > 1.5 ? 0.0055 : 0.0034) * ta / (2 * t));\n"
    "        dmG += (dmT(q) - 0.5 * dmTread.SampleLevel(dfSmp, q * dmTex.y, 0).y) * (mtA.x > 1.5 ? 0.9 : 0.5) * ta; }\n"
    /* (the light's normal steeper than the relief: the ground's light is mostly baked, a true slope would hardly show) */
    "      g *= 1.9; dmN = normalize(tdN - (g - tdN * dot(g, tdN)));\n"
    "      const float w = 0.03; float mn = 0.25 * (dmH(q + float2(w, w)) + dmH(q + float2(-w, w)) + dmH(q + float2(w, -w)) + dmH(q - float2(w, w)));\n"
    "      dmG += clamp((hc - mn) * dmA * 55, -0.42, 0.2) - 0.1 * dmD;\n"
    "      float nl = dot(tdN, tdL.xyz); if (nl > 0.05) { float2 Tl = (tdL.xyz / max(nl, 0.2) - tdN).xz; float occ = 0;\n"
    "        [unroll] for (int s = 1; s <= 6; s++) { float up = s * 0.005; occ = max(occ, dmA * dmH(q + Tl * up) - (z + up)); }\n"
    "        dmS = 1 - 0.85 * smoothstep(0, 0.004, occ); }\n"
    "    }\n"
    /* the detail layer on the surface's main world plane, faded with the distance and its texel's size on screen
     * (no tiling, no moire far away: there the mips average it to 1) */
    "    if (mtB.y > 0) {\n"
    "      float3 an = abs(tdN);\n"
    "      if (an.y >= max(an.x, an.z)) { dtU = float3(1, 0, 0); dtV = float3(0, 0, 1); }\n"
    "      else if (an.x >= an.z) { dtU = float3(0, 0, 1); dtV = float3(0, 1, 0); }\n"
    "      else { dtU = float3(1, 0, 0); dtV = float3(0, 1, 0); }\n"
    "      dtP = float2(dot(dmP, dtU), dot(dmP, dtV)) * mtB.z;\n"
    "      dtD1 = float2(dot(tdDp1, dtU), dot(tdDp1, dtV)) * mtB.z; dtD2 = float2(dot(tdDp2, dtU), dot(tdDp2, dtV)) * mtB.z;\n"
    /* (the footprint's short side: the sampler is anisotropic, so ground seen at a flat angle keeps its detail) */
    "      float f1 = length(dtD1), f2 = length(dtD2); dtFp = max(min(f1, f2), max(f1, f2) * 0.125) * 512.0;\n"
    "      dtFade = saturate((mtB.w - tdDist) / (mtB.w * 0.5)) * saturate(2.0 - dtFp * 0.2);\n"
    "    }\n"
    /* parallax occlusion: the detail's height (pebbles, clods: mtC.y metres) on its plane, else the texture's
     * (tdP.w metres) along its own uv frame; steps by the ray's length in texels (4 .. 20); the ray enters at the
     * height map's mean, so the surface does not float above the geometry; then a self-shadow towards the sun */
    "    float3 Ls = tdL.xyz; float ndl = dot(tdN, Ls);\n"
    "    if (mtC.y > 0 && dtFade > 0.02) {\n"
    "      float dd = mtC.y * dtFade * (1 - 0.85 * dmHw);\n"
    "      float2 pd = -float2(dot(tdV, dtU), dot(tdV, dtV)) / ndv * dd * mtB.z;\n"
    "      int n = (int)clamp(length(pd) * 512.0 * 0.8, 6, 44); float st = 1.0 / n, L = 0, Lp = 0, b = 0.5, lod = log2(max(dtFp, 1));\n"
    "      float2 ub = dtP - pd * b;\n"
    "      float h = dtlMap.SampleLevel(dfSmp, float3(ub, mtB.x), lod).b, dp = 1 - h;\n"
    "      [loop] for (int k = 0; k < 44; k++) {\n"
    "        if (L >= 1 - h || k >= n) break;\n"
    "        Lp = L; dp = (1 - h) - L; L += st;\n"
    "        h = dtlMap.SampleLevel(dfSmp, float3(ub + pd * L, mtB.x), lod).b;\n"
    "      }\n"
    /* (the crossing halved in between: without it the stones' edges step) */
    "      float La = Lp, Lh = L;\n"
    "      [unroll] for (int kb = 0; kb < 4; kb++) { L = (La + Lh) * 0.5;\n"
    "        if (L >= 1 - dtlMap.SampleLevel(dfSmp, float3(ub + pd * L, mtB.x), lod).b) Lh = L; else La = L; }\n"
    "      float2 offD = pd * (Lh - b); dtP += offD;\n"
    "      float3 offW = (dtU * offD.x + dtV * offD.y) / mtB.z;\n"
    "      float2 off = float2(dot(tdGu, offW), dot(tdGv, offW)), u0 = tdUv;\n"
    "      if (all(tc0.xy == u0)) tc0.xy += off; if (all(tc1.xy == u0)) tc1.xy += off;\n"
    "      if (all(tc2.xy == u0)) tc2.xy += off; if (all(tc3.xy == u0)) tc3.xy += off;\n"
    "      tdUv += off; tdHgt = 1 - Lh;\n"
    "      if (mtC.z > 0 && ndl > 0.05) {\n"
    "        float2 pl = float2(dot(Ls, dtU), dot(Ls, dtV)) / max(ndl, 0.2) * dd * mtB.z; float occ = 0;\n"
    "        [unroll] for (int s = 1; s <= 5; s++) { float t = s / 5.0 * (1 - tdHgt);\n"
    "          occ = max(occ, dtlMap.SampleLevel(dfSmp, float3(dtP + pl * t, mtB.x), lod).b - (tdHgt + t)); }\n"
    "        tdSelf = 1 - saturate(occ * 6.0) * 0.85;\n"
    "      }\n"
    "    } else if (tdP.w > 0 && tdDist < tdQ.z) {\n"
    "      float tw, th; tdMap.GetDimensions(tw, th);\n"
    "      float fpT = max(length(tdDu1 * float2(tw, th)), length(tdDu2 * float2(tw, th)));\n"
    "      float fade = saturate((tdQ.z - tdDist) / (tdQ.z * 0.3)) * saturate(2.0 - fpT * 0.25);\n"
    "      float2 pd = -float2(dot(tdGu, tdV), dot(tdGv, tdV)) / ndv * tdP.w * fade;\n"
    "      int n = (int)clamp(length(pd * float2(tw, th)) * 0.5, 4, 20); float st = 1.0 / n, L = 0, Lp = 0;\n"
    "      float b = 1 - tdMap.SampleLevel(tdSmp, tdUv, 14).b; float2 ub = tdUv - pd * b;\n"
    "      float h = tdMap.SampleGrad(tdSmp, ub, tdDu1, tdDu2).b, dp = 1 - h;\n"
    "      [loop] for (int k = 0; k < 20; k++) {\n"
    "        if (L >= 1 - h || k >= n) break;\n"
    "        Lp = L; dp = (1 - h) - L; L += st;\n"
    "        h = tdMap.SampleGrad(tdSmp, ub + pd * L, tdDu1, tdDu2).b;\n"
    "      }\n"
    "      float dc = (1 - h) - L, Lh = lerp(Lp, L, saturate(dp / max(dp - dc, 1e-5)));\n"
    "      float2 off = pd * (Lh - b), u0 = tdUv;\n"
    "      if (all(tc0.xy == u0)) tc0.xy += off; if (all(tc1.xy == u0)) tc1.xy += off;\n"
    "      if (all(tc2.xy == u0)) tc2.xy += off; if (all(tc3.xy == u0)) tc3.xy += off;\n"
    "      tdUv += off; tdHgt = 1 - Lh;\n"
    "      if (mtC.z > 0 && ndl > 0.05 && fade > 0.05) {\n"
    "        float2 pl = float2(dot(tdGu, Ls), dot(tdGv, Ls)) / max(ndl, 0.2) * tdP.w * fade; float occ = 0;\n"
    "        [unroll] for (int s = 1; s <= 5; s++) { float t = s / 5.0 * (1 - tdHgt);\n"
    "          occ = max(occ, tdMap.SampleGrad(tdSmp, tdUv + pl * t, tdDu1, tdDu2).b - (tdHgt + t)); }\n"
    "        tdSelf = 1 - saturate(occ * 6.0) * 0.8;\n"
    "      }\n"
    "    }\n"
    "    tdM = tdMap.SampleGrad(tdSmp, tdUv, tdDu1, tdDu2);\n"
    "    if (dtFade > 0) dtM = dtlMap.SampleGrad(dfSmp, float3(dtP, mtB.x), dtD1, dtD2);\n"
    /* (GroundBlend: under the loose ground the wood's or the rock's own relief is gone, the ground's grain is there) */
    "\n#ifdef GBDM\n"
    "    if (gbA > 0) {\n"
    "      tdM.rgb = lerp(tdM.rgb, float3(0.5, 0.5, tdMap.SampleLevel(tdSmp, tdUv, 14).b), gbA); tdM.a *= 1 - 0.8 * gbA; tdSelf = lerp(tdSelf, 1, gbA);\n"
    "      if (dtFade > 0) { float r = gbD[gbK].z / max(mtB.z, 0.01), am = gbD[gbK].y / max(mtB.y, 0.05); float4 s = float4(0.5, 0.5, 0.5, 0.5);\n"
    "        if (r > 0) s = lerp(s, dtlMap.SampleGrad(dfSmp, float3(dtP * r, gbD[gbK].x), dtD1 * r, dtD2 * r), min(am, 2));\n"
    "        s.b = lerp(dtlMap.SampleLevel(dfSmp, float3(dtP, mtB.x), 8).b, s.b, 0.5); dtM = lerp(dtM, s, gbA); }\n"
    "    }\n"
    "\n#endif\n"
    /* (pressed straw: the slice after the straw's, turned to the wheel's way) */
    "    if (dtFade > 0 && dmHw > 0 && mtB.x == 7) { float2x2 m = float2x2(dmHd.x, dmHd.y, -dmHd.y, dmHd.x);\n"
    "      float4 s = dtlMap.SampleGrad(dfSmp, float3(mul(m, dtP), 8), mul(m, dtD1), mul(m, dtD2)); s.rg = mul(s.rg * 2 - 1, m) * 0.5 + 0.5;\n"
    "      dtM = lerp(dtM, s, dmHw); }\n"
    "  }\n";

/* psmain after the stages ([Surfaces] Materials): the relief, the detail, GGX, wetness (TDEPTH) */
static const char s_mtPost[] =
    "  float3 mtWN = float3(0, 1, 0); float2 mtWK = 0, rdSl = 0;\n"      /* (the lamps' gloss, s_fxPl: normal; wetness, roughness^2) */
    "  [branch] if (tdOn) {\n"
    "    float3 L = tdL.xyz, Np = tdN, lmT = 1; float sunVis = 1, lmB = 1;\n"
    "    if (tdLs) {\n"
    "      float3 lmc = tdLs == 1 ? t0.SampleGrad(s0, tdLuv, tdLd1, tdLd2).rgb : tdLs == 2 ? t1.SampleGrad(s1, tdLuv, tdLd1, tdLd2).rgb :\n"
    "                   tdLs == 3 ? t2.SampleGrad(s2, tdLuv, tdLd1, tdLd2).rgb : t3.SampleGrad(s3, tdLuv, tdLd1, tdLd2).rgb;\n"
    "      lmB = dot(lmc, 1.0 / 3.0); lmT = clamp(lmc / max(lmB, 0.02), 0.5, 1.6); sunVis = saturate((lmB - 0.25) * 2.5);\n"
    "    }\n"
    "    if ((tdCtl.w & 0x100) != 0) sunVis = 1 - 0.5 * saturate(i.spos.w);\n"
    "    sunVis *= shLit;\n"
    /* the normal: the texture's (its frame from the uv gradients), the detail's on its plane on top */
    "    float g2 = max(dot(tdGu, tdGu), dot(tdGv, tdGv));\n"
    "    if (tdP.x > 0 && g2 > 1e-20) {\n"
    "      float2 m = tdM.rg * 2 - 1; float3 tn = float3(m * tdP.x, sqrt(saturate(1 - dot(m, m))));\n"
    "      float s = rsqrt(g2); Np = normalize(tdGu * (s * tn.x) + tdGv * (s * tn.y) + tdN * tn.z);\n"
    "    }\n"
    "    if (dtFade > 0) {\n"
    "      float2 dm = (dtM.rg * 2 - 1) * (mtB.y * dtFade * 1.6);\n"
    "      Np = normalize(Np + dtU * dm.x + dtV * dm.y);\n"
    "    }\n"
    "    if (dmA > 0) { Np = normalize(Np + dmN - tdN); tdSelf *= dmS; }\n"
    /* wetness: the porous ground (rough ground: sand, dirt) darkens much and shines little, stone / asphalt darken
     * a little and shine; water stands in the dips of the height (the texture's or the detail's) of up-facing
     * ground: a flat mirror with raindrop rings */
    "    uint mf = (uint)mtA.w; float wet = mtC.x > 0 ? mtC.x * smoothstep(0.4, 0.9, skyOpenN(i.wpos.xyz + tdN * float3(0.35, 0, 0.35), tdN.y)) : 0, dampS = max(wet, (mf & 0x10) != 0 ? 0.7 : 0), puddle = 0, rim = 0, rough = saturate(1 - tdM.a);\n"
    "    float porous = (mf & 0x08) != 0 && mtA.y > 0.86 ? 1 : 0.35;\n"
    "    if (wet > 0) {\n"
    /* (each height against its own texture's mean: else the shore jumps at the seam of two grounds) */
    "      float h0 = tdM.b - tdMap.SampleLevel(tdSmp, tdUv, 14).b, cv = 0.5 - (dtFade > 0 && mtC.y > 0 ? lerp(h0, dtM.b - dtlMap.SampleLevel(dfSmp, float3(dtP, mtB.x), 8).b, dtFade) : h0);\n"
    /* (fs: how level the ground is, by the height field's slope over 40 cm: a face's own normal cuts a puddle off at the
     * face's edge; only a steep face, a rock's foot in level sand, never holds water, and planks, stone and asphalt none over about
     * 15 degrees (2026-12-30: a puddle stood on beach_1's sloping ramp); loose ground's own hollows hold some. A slope draws the shore back; nrwater.h waterAt does the same) */
    "      if ((mf & 0x1000) != 0) { float fs = saturate((fldLevel(i.wpos.xyz, tdN.y) - 0.92) * 15) * ((mf & 0x08) != 0 && mtA.y > 0.5 ? saturate((tdN.y - 0.68) * 7) : saturate((tdN.y - 0.955) * 25)), hw = dfHollow(i.wpos.xz, cv, porous) - 0.25 * (1 - fs), fl = saturate(fs * 5) * wet;\n"
    "        puddle = smoothstep(0.53, 0.66, hw) * fl; rim = smoothstep(0.42, 0.56, hw) * fl * (1 - puddle); }\n"
    "      puddle = max(puddle, smoothstep(0.55, 0.95, dmD) * smoothstep(0.5, 1, wet) * 0.8);\n"     /* (water in the ruts) */
    "      if (puddle > 0) {\n"
    "\n#ifdef RAIN_PUD\n"             /* (rain, Rain3D: the real drops' rings, none where a roof keeps them off or no rain falls) */
    "        float2 rp = 0; if (tdDist < 30) { float ft = sqrt(length(tdDp1) * length(tdDp2)); rp = (rainRings(i.wpos.xyz, ft) + wheelRings(i.wpos.xyz, ft)) * saturate((30 - tdDist) * 0.1);\n"
    /* (2026-12-30: seen flat from afar a pixel is longer than a ring is wide: the crests sparkled from frame to frame) */
    "          float fl2 = max(length(tdDp1), length(tdDp2)) / 0.026; rp /= max(1, fl2 * sqrt(fl2)); }\n"
    "        Np = normalize(lerp(Np, tdN, puddle) - float3(rp.x, 0, rp.y) * 0.6 * puddle); rdSl = rp * puddle;\n"
    "\n#else\n"
    "        float2 rp = dfRipple(i.wpos.xz * 3.0, mtC.w) * 0.2 * wet;\n"
    "        Np = normalize(lerp(Np, tdN, puddle) + float3(rp.x, 0, rp.y) * puddle);\n"
    "\n#endif\n"
    "      }\n"
    "      rough = lerp(rough, rough * lerp(0.28, 0.65, porous), wet); rough = lerp(rough * (1 - 0.35 * rim), 0.03, puddle);\n"
    "      mtWN = Np; mtWK = float2(wet * lerp(1, 0.4, porous), max(rough * rough, 0.01));\n"
    "    }\n"
    /* the relief as a ratio of the baked light: the sun's share (by the light map) follows N'.L x the self-shadow,
     * the sky's share N'.y; a little cavity darkening from the height */
    "    float nl0 = saturate(dot(tdN, L)), nl1 = saturate(dot(Np, L));\n"
    "    float sh = 0.65 * sunVis;\n"
    "    float a0 = 0.5 + 0.5 * tdN.y, a1 = 0.5 + 0.5 * Np.y; a0 = max(a0, 0.2); a1 = max(a1, 0.1);\n"
    /* (each term is 1 for the flat surface: the heights against their own mean - the smallest mip -, the sun's share
     * with a wrap so that a face the light map calls lit but the sun grazes keeps its brightness) */
    "    float cav = 0.24 * (tdM.b - tdMap.SampleLevel(tdSmp, tdUv, 14).b);\n"
    "    if (dtFade > 0) cav += (0.35 + 45 * mtC.y) * mtB.y * dtFade * (dtM.b - dtlMap.SampleLevel(dfSmp, float3(dtP, mtB.x), 8).b);\n"
    "    cav += dmG;\n"
    "    float r = (1 - sh) * (a1 / a0) * (1 + cav) + sh * (nl1 * tdSelf + 0.35) / (nl0 + 0.35);\n"
    "    r = 1 + (r - 1) * ((tdCtl.w & 2) != 0 ? 1.5 : 1.0);\n"
    /* (under standing water: no relief of the light, the stones' contrast damped towards their mean) */
    "    if (puddle > 0) { r = lerp(r, 1, 0.8 * puddle);\n"
    "      float3 tx = tdCtl.y == 0 ? t0.SampleGrad(s0, tdUv, tdDu1, tdDu2).rgb : t1.SampleGrad(s1, tdUv, tdDu1, tdDu2).rgb;\n"
    "      float3 tm = tdCtl.y == 0 ? t0.SampleLevel(s0, tdUv, 6).rgb : t1.SampleLevel(s1, tdUv, 6).rgb;\n"
    "      if (tdCtl.y < 2) cur.rgb *= lerp(1, clamp((tm + 0.02) / (tx + 0.02), 0.35, 2.5), 0.85 * puddle); }\n"
    "    float alb = dtFade > 0 ? lerp(1, dtM.a * 2, mtB.y * dtFade * (1 - 0.95 * puddle)) : 1;\n"
    /* (straw near the camera: the picture's thick, blurred stalks step back behind the drawn ones, its colour stays) */
    "    if (mtB.x == 7 && dtFade > 0 && tdCtl.y < 2) {\n"
    "      float3 tx = tdCtl.y == 0 ? t0.SampleGrad(s0, tdUv, tdDu1, tdDu2).rgb : t1.SampleGrad(s1, tdUv, tdDu1, tdDu2).rgb;\n"
    "      float3 tm = tdCtl.y == 0 ? t0.SampleLevel(s0, tdUv, 4).rgb : t1.SampleLevel(s1, tdUv, 4).rgb;\n"
    "      cur.rgb *= lerp(1, clamp((tm + 0.02) / (tx + 0.02), 0.4, 2.5), 0.9 * mtB.y * dtFade); }\n"
    /* ([Surfaces] TrackDirt) sand or mud from the tyres on hard ground (nrdeform.h's dirt map): it takes the place of the picture
     * under the same light, so it has the colour of the ground it came from on dark rock as on pale wood. The light is what
     * the stages made of the picture, by their sums (a channel or a texel alone would be noise). It wears off in pieces:
     * clods of 2 .. 6 cm are missing, the more the less is left; first the tread's grooves go, then its blocks */
    "    [branch] if (mtA.x > 0 && mtA.x < 0.75 && tdN.y > 0.5 && tdCtl.y < 2 && dmOcc.Load(int3((int2)floor(i.wpos.xz * 3.125) & 127, 0)) > 0) {\n"
    "      float2 q = dmP.xz; float4 dq = dmDirt.SampleLevel(dfSmp, q * dmTex.x, 0); float f = dq.a * dmIn(i.wpos.xz, dmWin.z);\n"
    "      if (f > 0.02) {\n"
    "        float fw = min(length(tdDp1), length(tdDp2)), nr = saturate(2 - fw * 200); float2 tv = dmTread.SampleLevel(dfSmp, q * dmTex.y, 0);\n"
    "        float blk = lerp(0.6, 1 - tv.x, tv.y * dmIn(q, dmTex.z) * saturate(2 - fw * 400));\n"
    "        float n = lerp(0.5, 0.55 * dfNoise(q * 70) + 0.45 * dfNoise(q * 190), nr), ch = 0.6 * dfNoise(q * 19 + 7) + 0.4 * lerp(0.5, dfNoise(q * 47), nr);\n"
    "        float c = smoothstep(0.65 - f * 0.6, 1.05 - f * 0.6, 0.45 * n + 0.55 * blk) * smoothstep(-0.04, 0.05, f * 1.1 - 0.12 - ch * 0.95) * 0.95;\n"
    "\n#ifdef GBDM\n        c *= 1 - smoothstep(0.3, 0.9, gbA);\n#endif\n"
    "        float3 tx = tdCtl.y == 0 ? t0.SampleGrad(s0, tdUv, tdDu1, tdDu2).rgb : t1.SampleGrad(s1, tdUv, tdDu1, tdDu2).rgb;\n"
    "        float li = dot(preC, 1) / max(dot(tx, 1), 0.03);\n"
    "        cur.rgb = lerp(cur.rgb, dq.rgb / dq.a * min(li, 2.2) * lmT * (0.88 + 0.24 * n), c);\n"
    "        alb = lerp(alb, 1, c); rough = lerp(rough, 0.95, c); r = lerp(r, 1 + (r - 1) * 0.6, c);\n"
    "      }\n"
    "    }\n"
    "    float dark = (1 - wet * lerp(0.34, 0.38, porous)) * (1 - puddle * 0.62) * (1 - rim * 0.22);\n"
    /* (pressed ground: wet sand and mud darker, the water seeps in; dry sand a little lighter) */
    "    if (dmA > 0) dark *= 1 + dmD * ((mf & 0x10) != 0 || mtB.x == 5 ? -0.24 : wet > 0.3 ? -0.15 : mtB.x == 7 ? 0.14 : 0.05);\n"
    "    cur.rgb = saturate(cur.rgb * clamp(r, 0.25, 2.0) * alb * dark);\n"
    /* GGX (Smith-Schlick visibility, Schlick fresnel; energy kept: the diffuse loses what the sky's reflection takes), its
     * light the sun's colour where the light map says the sun reaches; the sky in the wet surfaces at grazing
     * angles; the sand's grains sparkle */
    /* (a two-layer ground: each layer's gloss by the layer's own share, else it ends at the face's edge) */
    "    if (tdP.z > 0 || dampS > 0) {\n"
    "      float a = max(rough * rough, 0.0025), a2 = a * a;\n"
    "      float3 H = normalize(L + tdV); float nh = saturate(dot(Np, H)), nv = max(dot(Np, tdV), 1e-3), lh = saturate(dot(L, H));\n"
    "      float dd = nh * nh * (a2 - 1) + 1, D = a2 / (3.14159 * dd * dd), kk = a * 0.5;\n"
    "      float Vis = 0.25 / ((nl1 * (1 - kk) + kk) * (nv * (1 - kk) + kk));\n"
    "      float3 F0 = lerp(float3(0.04, 0.04, 0.04), saturate(cur.rgb * 1.6), mtA.z);\n"
    "      float3 F = F0 + (1 - F0) * pow(1 - lh, 5);\n"
    "      float ks = max(tdP.z * ((mf & 0x04) != 0 ? 0.35 : 1.0), wet * ((mf & 0x08) != 0 ? 1.0 : 0.35));\n"
    "      float sg = 3.14159 * D * Vis * nl1 * tdSelf * sunVis; float3 spec = sg / (1 + sg * 0.4) * F * ks * dfSun.rgb * dfSun.w;\n"
    /* (a film of water is smoother than the ground under it) */
    "      float3 Nf = normalize(lerp(Np, tdN, 0.65 * dampS * (1 - puddle))); float nf = max(dot(Nf, tdV), 1e-3);\n"
    "      float3 Fv = F0 + (1 - F0) * pow(1 - (dampS > 0 ? nf : nv), 5);\n"
    "      float ew = (1 - rough) * (1 - rough) * (0.25 * ks + dampS * lerp(1.6, 1.0, porous)) * ((mf & 0x04) != 0 ? 0.2 : 1.0);\n"
    "      ew = max(min(ew, 1), puddle); float3 mir = dfSky.rgb * lerp(0.75, 1, puddle);\n"
    /* (standing water: the mirror stronger than Fresnel's few per cent from above, growing towards the low view of a car) */
    "      if (puddle > 0) Fv = lerp(Fv, 0.12 + 0.88 * pow(1 - max(dot(normalize((Np - tdN) * 0.5 + float3(0, 1, 0)), tdV), 0), 2.2), puddle);\n"
    /* (the march only where the mirror counts: a merely damp ground seen from above takes the sky) */
    "      float mw = saturate((Fv.g * ew - 0.03) * 25);\n"
    /* (standing water is level: its mirror takes the rings' tilt only, not the face's) */
    "      [branch] if (wet > 0 && tdN.y > 0.6 && mw > 0) { float3 Rf = reflect(-tdV, normalize(lerp(lerp(Np, tdN, 0.55 * (1 - puddle)), Np - tdN + float3(0, 1, 0), puddle))); Rf.y = max(Rf.y, 0.02);\n"
    "        mir = lerp(mir, dfMirror(i.wpos.xyz + tdN * 0.01, normalize(Rf), lerp(3.5, 0, puddle)), mw); }\n"
    "      float3 env = mir * Fv * ew * lerp(lerp(0.6, 1, lmB), 1, puddle);\n"
    "      cur.rgb = saturate(cur.rgb * (1 - 0.5 * mtA.z) * (1 - Fv * ew) + (spec + env) * gndShare / max(gndLm, 0.35));\n"
    "      if (dtFade > 0 && mtB.x > 0.5 && mtB.x < 1.5) {\n"     /* (slice 1: the sand) */
    /* (a grain here and there is a small mirror with a tilt of its own; only where a grain is not smaller than a pixel,
     * so it glints and does not swarm) */
    "        float2 gc = floor(dtP * 256.0); float3 gt = float3(dfHash(gc), dfHash(gc + 91.0), dfHash(gc + 47.0)) - 0.5;\n"
    "        float gl = step(0.9, dfHash(gc + 13.0)) * pow(saturate(dot(normalize(Np + gt * 1.5), H)), 90) * saturate(2.2 - dtFp * 0.6);\n"
    "        cur.rgb = saturate(cur.rgb + gl * dtFade * sunVis * 0.9 * dfSun.w * (1 - wet) * gndShare);\n"
    "      }\n"
    "    }\n"
    "\n#ifdef RAIN_PUD\n"                 /* (a ring's crest: its side to the light bright, the other dark) */
    "    { float rs = dot(rdSl, normalize(L.xz + float2(1e-3, 0))), rl = length(rdSl);\n"
    "      cur.rgb = saturate(cur.rgb * (1 + clamp(rs * 2.6 - rl * 0.7, -0.65, 1.0)) + dfSky.rgb * (0.55 * max(rs, 0) + 0.16 * rl) * gndShare); }\n"
    "\n#endif\n"
    "    if (tdQ.w == 1) cur.rgb = Np * 0.5 + 0.5; else if (tdQ.w == 2) cur.rgb = r * 0.5; else if (tdQ.w == 3) cur.rgb = 1 - rough;\n"
    "    else if (tdQ.w == 4) cur.rgb = float3(tdSelf, dtFade, puddle);\n"
    "  }\n";

/* psmain before the fog (DepthParticles): a 2D particle quad (tc1: its pixel's offset from the centre over the half
 * size, in screen axes) as a lit, soft puff */
static const char s_partPs[] =
    "  {\n"
    "    float2 o = i.tc1.xy; float r2 = dot(o, o), z = sqrt(saturate(1 - r2));\n"
    "    float3 nV = normalize(float3(o.x, -o.y, -(0.25 + z)));\n"
    "    float ez = i.pos.w;\n"
    "    float2 ndc = float2((i.pos.x - screen.z) * screen.x - 1, 1 - (i.pos.y - screen.w) * screen.y);\n"
    "    float3 vd = normalize(float3(ndc.x / dfProj.x, ndc.y / dfProj.y, 1));\n"
    "    float dif = saturate((dot(nV, dfPartL.xyz) + 0.6) / 1.6);\n"
    "    float g = 0.5, ct = dot(vd, dfPartL.xyz), hg = (1 - g * g) / pow(abs(1 + g * g - 2 * g * ct), 1.5) * 0.25;\n"
    "    float sh = 1;\n"
    "#ifdef SH_ARRAY\n"
    "    if (dfPart.z > 0) {\n"
    "      float3 pv = float3(ndc.x * ez / dfProj.x, ndc.y * ez / dfProj.y, ez);\n"
    "      float3 pw = mul(float4(pv, 1), dfInvView).xyz; float3 ls = mul(float4(pw, 1), dfShVP).xyz;\n"
    "      float lit, e; uint nc = (uint)shMisc.x;\n"
    "      [loop] for (uint c = 0; c < nc; c++) if (shadowAt(c, ls, float3(0, 0, 0), float2(0, 0), lit, e)) { sh = lit; break; }\n"
    "    }\n"
    "#endif\n"
    "    float amb = dfEye.w * (0.85 + 0.15 * nV.y), sun = dfPartL.w * sh;\n"
    "    float light = (amb + sun * (dif * 0.75 + hg * 0.6)) / (dfEye.w + dfPartL.w * 0.55);\n"
    /* (a white cloud - snow dust, steam - lights itself through: its shade never goes grey) */
    "    float wh = saturate(min(cur.r, min(cur.g, cur.b)) * 2.5 - 1.25); light = max(light, wh * 0.92);\n"
    "    cur.rgb = saturate(cur.rgb * lerp(1, light, dfPart.y));\n"
    "    cur.a = saturate(cur.a * (0.45 + 0.85 * z));\n"
    /* (the depth buffer's z = _33 + _43 / w with _43 < 0: w = _43 / (z - _33)) */
    "    float sz = dfProj.w / min(dfSceneZ(i.pos.xy) - dfProj.z, -1e-7);\n"
    "    cur.a *= max(saturate((sz - ez) / dfPart.x), dfPart.w) * saturate((ez - 0.05) / 0.2);\n"
    "  }\n";

#endif
