/* the native renderer (RC_NATIVE_RENDER): the HLSL of the vegetation (src\native\nveg.c; new code, not in the original).
 * Register slots (nveg.h): the constants b13, the dynamic shadow map t30 with its comparison sampler s15, the car
 * trample map t31 (read by Load). */
#ifndef NVEGHLSL_H
#define NVEGHLSL_H

/* the grass: one instance a clump of 7 blades, each blade a strip of 7 vertices (3 segments, the tip; far away the
 * vertices 0, 1, 6 only), made from SV_VertexID; the instance: the root, the packed height / slope / radius / hay
 * (nveg.c CLUMP), its colour (the ground texture x the
 * light map x the vertex colour at the root, alpha: the light map's luminance), its seed (the high 16 bits: the
 * clump's rank in its cell, 0 .. 1, for the density LOD) */
static const char s_vegGrassHlsl[] =
    "cbuffer CbVeg : register(b13) {\n"
    "  row_major float4x4 viewProj;\n"
    "  float4 eye;          /* xyz the eye, w the clock (s) */\n"
    "  float4 wind;         /* xy its direction (x, z), z strength, w the gust now */\n"
    "  float4 lod;          /* full density to x (m), none from y, z a pixel's size at 1 m (m), w the blades' width scale */\n"
    "  float4 sun;          /* xyz to the sun (unit), w its strength (0 at night / overcast less) */\n"
    "  float4 fogC;         /* rgb the fog's colour, w its mode (0 off, 1 EXP, 2 EXP2, 3 LINEAR) */\n"
    "  float4 fogP;         /* start, end, density */\n"
    "  float4 viewZ;        /* the view's z column: the eye depth = dot((p, 1), viewZ) */\n"
    "  float4 shP;          /* x on, y the light a shadow leaves, z the cascades, w 1 / the depth range */\n"
    "  float4 shCasc[4];\n"
    "  float4 shCascB[4];\n"
    "  row_major float4x4 shVP;\n"
    "  float4 trample;      /* x 1 / texel (m), y the map's side (texels), z the recovery (s), w on */\n"
    "  float4 tint;         /* rgb the light's tint (the night), w 1 - the snow cover */\n"
    "  float4 lamps;        /* x the view's lamps (b7), y their gain, z how long pressed straw lies (s) */\n"
    "};\n"
    "cbuffer PLights : register(b7) { float4 plPos[32]; float4 plCol[32]; float4 plView; float4 plDir[32]; };\n"
    "Texture2DArray shadowMap : register(t30);\n"
    "Texture2DArray folMap : register(t29);     /* the trees' own map (shP.x 2), the last cascade's square */\n"
    "SamplerComparisonState shSmp : register(s15);\n"
    "Texture2D<float2> trampleMap : register(t31);\n"
    "uint vhash(uint n) { n = (n ^ 61u) ^ (n >> 16); n *= 9u; n ^= n >> 4; n *= 0x27d4eb2du; n ^= n >> 15; return n; }\n"
    "float vrnd(uint n) { return (float)(vhash(n) & 0xffffffu) * (1.0 / 16777216.0); }\n"
    "/* a smooth noise over the ground (0 .. 1): the lawn's taller and lower patches */\n"
    "float vcell(int2 c) { return vrnd((uint)(c.x * 73856093) ^ (uint)(c.y * 19349663)); }\n"
    "float vnoise(float2 p) {\n"
    "  float2 f = floor(p), w = p - f; int2 c = (int2)f; w = w * w * (3.0 - 2.0 * w);\n"
    "  return lerp(lerp(vcell(c), vcell(c + int2(1, 0)), w.x), lerp(vcell(c + int2(0, 1)), vcell(c + int2(1, 1)), w.x), w.y);\n"
    "}\n"
    "/* the dynamic casters' shadow (the cars, the characters) at a world point: the finest cascade that holds it,\n"
    " * 4 compared taps; the level's own shade is in the light map already */\n"
    "float vegShadow(float3 wp) {\n"
    "  float3 ls = mul(float4(wp, 1), shVP).xyz;\n"
    "  [loop] for (uint c = 0; c < (uint)shP.z; c++) {\n"
    "    float4 cc = shCasc[c];\n"
    "    float2 uv = float2((ls.x - cc.x) * cc.z + 0.5, 0.5 - (ls.y - cc.y) * cc.z);\n"
    "    float z = (ls.z - cc.w) * shP.w;\n"
    "    float2 m = min(uv, 1.0 - uv);\n"
    "    if (min(m.x, m.y) > shCascB[c].z && z > 0 && z < 1) {\n"
    "      float r = shCascB[c].y, zz = z - shCascB[c].x - 0.03 * shP.w;\n"
    "      float lit = shadowMap.SampleCmpLevelZero(shSmp, float3(uv + float2(r, r) * 0.5, c), zz);\n"
    "      lit += shadowMap.SampleCmpLevelZero(shSmp, float3(uv + float2(-r, r) * 0.5, c), zz);\n"
    "      lit += shadowMap.SampleCmpLevelZero(shSmp, float3(uv + float2(r, -r) * 0.5, c), zz);\n"
    "      lit += shadowMap.SampleCmpLevelZero(shSmp, float3(uv - float2(r, r) * 0.5, c), zz);\n"
    "      return lit * 0.25;\n"
    "    }\n"
    "  }\n"
    "  return 1;\n"
    "}\n"
    "float vegFolLit(float3 wp) {\n"
    "  float3 ls = mul(float4(wp, 1), shVP).xyz; float4 cc = shCasc[(uint)shP.z - 1];\n"
    "  float2 uv = float2((ls.x - cc.x) * cc.z + 0.5, 0.5 - (ls.y - cc.y) * cc.z), m = min(uv, 1.0 - uv);\n"
    "  float z = (ls.z - cc.w - 0.06) * shP.w, e = min(m.x, m.y), lit = 0;\n"
    "  if (e <= 0 || z <= 0 || z >= 1) return 1;\n"
    "  [unroll] for (int t = 0; t < 6; t++) {\n"
    "    float a = t * 2.39996323, d = sqrt((t + 0.5) / 6.0) * 0.1 * cc.z;\n"
    "    lit += folMap.SampleCmpLevelZero(shSmp, float3(uv + float2(cos(a), sin(a)) * d, 0), z);\n"
    "  }\n"
    "  return lerp(1.0, lit / 6.0, saturate(e * 12.0));\n"
    "}\n"
    "struct VOut { float4 pos : SV_Position; float4 col : COLOR0; };\n"
    "VOut vsGrass(float3 root : ROOT, uint pack : PACK, float4 col : COLOR, uint seed : SEED, uint vid : SV_VertexID) {\n"
    "  VOut o;\n"
    "  uint b = vid / 7u, k = vid - b * 7u, lv = k >> 1;\n"
    "  float side = (k & 1u) ? 1.0 : -1.0, t = lv >= 3u ? 1.0 : (float)lv / 3.0;\n"
    "  uint hs = (seed & 0xffffu) * 31u + b * 7919u + 17u;\n"
    "  float rank = (float)(seed >> 16) * (1.0 / 65536.0);\n"
    "  /* the packed part: the height (cm x 2.55), the ground's slope along x and z, the clump's radius, hay */\n"
    "  float ch = (float)(pack & 255u) * (1.0 / 255.0);\n"
    "  float2 slope = float2((float)((int)(pack << 16) >> 24), (float)((int)(pack << 8) >> 24)) * (1.5 / 127.0);\n"
    "  float rad = (float)((pack >> 24) & 127u) * 0.001;\n"
    "  bool hay = (pack >> 31) != 0u;\n"
    "  float d = distance(root, eye.xyz);\n"
    "  float frac = saturate(1.0 - (d - lod.x) / max(lod.y - lod.x, 0.01)); frac *= frac;\n"
    "  float keep = saturate((frac * 1.08 - rank) * 12.0) * tint.w;\n"
    "  /* the blade's place in its clump: even around it, leaning outwards */\n"
    "  float yaw = ((float)b + vrnd(hs) * 1.4) * 0.8976 + vrnd((seed & 0xffffu) + 77u) * 6.2831853;\n"
    "  float2 F = float2(cos(yaw), sin(yaw));\n"
    "  float rr = sqrt(vrnd(hs + 1u));\n"
    "  float2 off = F * (rad * rr);\n"
    "  float3 base = float3(root.x + off.x, root.y + dot(slope, off) - 0.004, root.z + off.y);\n"
    "  float face = yaw + (vrnd(hs + 2u) - 0.5) * 2.6;\n"
    "  float2 L2 = float2(cos(face), sin(face)), S = float2(-L2.y, L2.x);\n"
    "  float patchN = vnoise(root.xz * 1.1);\n"
    "  float h = ch * (0.55 + 0.75 * vrnd(hs + 3u)) * (hay ? 1.3 : 0.65 + 0.6 * patchN) * keep;\n"
    "  float wfar = min(rsqrt(max(frac, 0.03)), 3.5);\n"
    "  float w = (hay ? 0.0013 : 0.0034) * (0.75 + 0.6 * vrnd(hs + 4u)) * wfar * lod.w;\n"
    "  w = max(w, lod.z * d * 0.42) * saturate(keep * 4.0);      /* (never thinner than most of a pixel) */\n"
    "  float bend = hay ? 1.2 + 3.0 * vrnd(hs + 5u) : 0.18 + 0.75 * vrnd(hs + 5u) * vrnd(hs + 9u) + 0.25 * rr;\n"
    "  /* the wind: a travelling wave along its direction, two frequencies and the gust */\n"
    "  float ph = dot(base.xz, wind.xy) * 0.9 - eye.w * 2.1 + vrnd(hs + 6u) * 0.8;\n"
    "  float sway = wind.z * (0.55 * sin(ph) + 0.25 * sin(ph * 2.31 + 1.3 + base.x) + 0.35 + wind.w) * (hay ? 0.12 : 1.0);\n"
    "  /* the cars' trample: the time of the last press and the direction it laid the blades in */\n"
    "  float press = 0; float2 pd = 0;\n"
    "  if (trample.w > 0) {\n"
    "    int n = (int)trample.y;\n"
    "    int2 tc = int2(floor(base.xz * trample.x)) & (n - 1);\n"
    "    float2 tv = trampleMap.Load(int3(tc, 0));\n"
    "    float age = (eye.w - tv.x) / (hay ? lamps.z : trample.z);\n"
    "    /* (straw: as the wheel track fades, sfxmath.c traceFade: in its last quarter) */\n"
    "    if (tv.x > 0) { press = hay ? saturate(4.0 - 4.0 * age) : 1.0 - smoothstep(0.15, 1.0, age); pd = float2(cos(tv.y), sin(tv.y)); }\n"
    "  }\n"
    "  float2 lean = (L2 * bend + wind.xy * sway * 0.55) * (1.0 - (hay ? 0.92 : 0.7) * press) + pd * press * (hay ? 14.0 : 3.0 + 3.0 * vrnd(hs + 10u));\n"
    "  float ll = length(lean); float2 ld = ll > 1e-4 ? lean / ll : L2;\n"
    "  /* the blade is an arc: straight up at the root (a pressed one or a straw lies from it), its tip's angle 1.35 x */\n"
    "  float full = atan(ll), a0 = full * max(press, hay ? 0.85 : 0.0), a1 = min(full * 1.35, 1.52);\n"
    "  float am = a0 + (a1 - a0) * t * 0.5;                      /* (the mean angle up to t) */\n"
    "  float up = cos(am) * h * t, along = sin(am) * h * t;\n"
    "  float3 p = base;\n"
    "  p.xz += ld * along; p.y += up + max(dot(slope, ld * along), -up * 0.5) + (hay ? 0.012 * vrnd(hs + 11u) * keep * (1.0 - press) : 0.0);\n"
    "  p.xz += S * (w * (1.0 - t * 0.55) * side * (lv >= 3u ? 0.0 : 1.0));\n"
    "  /* the light: the ground's own (baked) colour, darker between the blades, brighter at the tips; the sun on the\n"
    "   * blade's bent side and through it from behind; the realtime shadow as the ground takes it */\n"
    "  float ao = hay ? lerp(0.75, 1.75, vrnd(hs + 7u)) : lerp(0.5, 1.55, t);\n"
    "  float near = saturate(1.0 - (d - lod.x * 0.6) / (lod.y * 0.8)), sh = 0.45 + 0.55 * near;\n"
    "  float3 c = col.rgb * lerp(1.0, ao, sh) * lerp(1.0, 0.8 + 0.42 * vrnd(hs + 7u), sh);\n"
    "  if (!hay) {\n"
    "    c *= lerp(float3(1, 1, 1), float3(1.16, 1.05, 0.72), t * 0.6 * vrnd(hs + 8u));     /* (yellower tips) */\n"
    "    if (vrnd(hs + 12u) < 0.06) c = lerp(c, dot(c, float3(0.3, 0.6, 0.1)) * float3(1.35, 1.12, 0.6), 0.7);  /* (dry) */\n"
    "  }\n"
    "  float3 V = normalize(eye.xyz - p), T = normalize(float3(ld.x * sin(a1 * t), max(cos(a1 * t), 0.05), ld.y * sin(a1 * t)));\n"
    "  float3 N = normalize(cross(T, float3(S.x, 0, S.y))); if (N.y < 0) N = -N;\n"
    "  float day = sun.w * saturate(col.a * 1.6 - 0.25);          /* (no sun effects where the light map is dark) */\n"
    "  float back = saturate(dot(-V, sun.xyz)), nl = dot(N, sun.xyz);\n"
    "  float shade = 1.0 + day * sh * (0.28 * (nl - 0.6) + 0.5 * back * back * t);\n"
    "  float3 H = normalize(sun.xyz + V); float th = dot(T, H);\n"
    "  shade += day * sh * 0.22 * t * pow(saturate(1.0 - th * th), 12.0);\n"
    "  c *= shade;\n"
    "  if (shP.x > 0) {\n"
    "    float lit = vegShadow(p);\n"
    "    float kk = min(1.0, shP.y / max(col.a, 0.001));\n"
    "    float fm = shP.x > 1.5 ? lerp(min(1.0, 0.62 / max(col.a, 0.001)), 1.0, vegFolLit(p)) : 1.0;\n"
    "    c *= min(lerp(kk, 1.0, lit), fm);\n"
    "  }\n"
    "  /* the night's own light and the view's lamps, as the ground under the grass takes them (nrfxhlsl.h) */\n"
    "  float3 sum = 0;\n"
    "  [loop] for (uint li = 0; li < (uint)lamps.x; li++) {\n"
    "    float3 L = plPos[li].xyz - p; float d2 = dot(L, L), r2 = plPos[li].w * plPos[li].w;\n"
    "    if (d2 >= r2) continue;\n"
    "    float a = 1 - d2 / r2, sp = 1; float3 Ln = L * rsqrt(max(d2, 1e-8));\n"
    "    if (dot(plDir[li].xyz, plDir[li].xyz) > 0) { sp = smoothstep(plDir[li].w, lerp(plDir[li].w, 1, 0.3), dot(-Ln, plDir[li].xyz)); if (dot(plDir[li].xyz, plDir[li].xyz) < 0.9) sp *= sp; }\n"
    "    sum += plCol[li].rgb * (a * a * sp) * (0.35 + 0.65 * t) * max(0.6 * Ln.y + 0.4, plView.x);\n"
    "  }\n"
    "  c *= tint.rgb + lamps.y * sum;\n"
    "  float f = 1;\n"
    "  if (fogC.w > 0) {\n"
    "    float z = dot(float4(p, 1), viewZ);\n"
    "    f = fogC.w == 1 ? exp(-z * fogP.z) : fogC.w == 2 ? exp(-(z * fogP.z) * (z * fogP.z)) :\n"
    "        saturate((fogP.y - z) / max(fogP.y - fogP.x, 1e-4));\n"
    "  }\n"
    "  o.col = float4(lerp(fogC.rgb, saturate(c), f), 1);\n"
    "  o.pos = mul(float4(p, 1), viewProj);\n"
    "  return o;\n"
    "}\n"
    "float4 psGrass(VOut i) : SV_Target { return i.col; }\n";

/* the foliage (Foliage=1): blocks of nrd3d11.c's generated shaders (PSKEY.fx PF_FOL, VSKEY.dfx bit 2), with the
 * full interpolants (PF_FULL: i.wpos the world position, i.wv towards the eye). The constants b13 per foliage object
 * (nveg.c nvegFoliageBind); the crowns of the level (nveg.c folScan) in t30 (VS), two texels each: the middle, the
 * half sizes and 1 for a flat one (a painted row of trees). A vertex takes the crown of its object it is the
 * deepest in; it goes to the pixels in tc2 (the middle, the height share) and tc3 (the half sizes, flat). */
static const char s_vegFolLib[] =
    "cbuffer CbFol : register(b13) {\n"
    "  float4 folCrown;     /* the object's own crown (used when folN.y is 0): its middle */\n"
    "  float4 folExt;       /* ... its half sizes, w 1 flat */\n"
    "  float4 folN;         /* x the object's first crown in folCrowns, y their number, z the sway, w the clock (s) */\n"
    "  float4 folSun;       /* xyz to the sun (unit), w its strength (0 at night) */\n"
    "  float4 folWind;      /* xy the wind's direction (x, z), z the gust now */\n"
    "  float4 folCtl;       /* x the samples of the alpha to coverage (1: none), y translucency, z the crown's AO */\n"
    "  float4 folEye;       /* xyz the view's eye, w 1 the crowns' added leaves (nvegfill.h), 2 those as casters */\n"
    "};\n";
static const char s_vegFolVs[] =
    "Buffer<float4> folCrowns : register(t30); Buffer<float4> folFill : register(t31);\n"
    /* the sway: the higher in the crown, the more (by the square of its height share), a travelling wave along the
     * wind, each crown in its own time, and a small flutter of the leaves */
    /* the added leaves: thinned out with the distance by their rank (nvegfill.h nvegFillDraw), those left a little
     * larger; away from the eye when it is among them; fq: the corner of a cluster */
    "float4 vegFolWind(float4 wp, uint vid, out float4 fc, out float4 fe, out float2 fq) {\n"
    "  float3 c = folCrown.xyz; float4 e = folExt; float best = 1e30; fq = 0;\n"
    "  [branch] if (folEye.w > 0.5) {\n"
    "    float4 r = folFill.Load((int)vid); uint w = (uint)r.w, q = w & 7u; float rank = r.w - (float)w;\n"
    "    float d = length(r.xyz - folEye.xyz), end = 95.0 - 82.0 * sqrt(rank);\n"
    "    float k = saturate((end - d) / (0.45 * end)); k *= 1.0 + 0.3 * saturate(d / 60.0);\n"
    "    if (folEye.w < 1.5) k *= smoothstep(0.25, 0.9, d);\n"
    "    if (q > 0u) fq = float2(q == 1u || q == 4u ? -1.0 : 1.0, q < 3u ? 1.0 : -1.0);\n"
    "    int b = (int)folN.x + (int)(w >> 3) * 2; c = folCrowns.Load(b).xyz; e = folCrowns.Load(b + 1);\n"
    /* (the eye in a crown sees it as it was: a view that was open stays so) */
    "    if (folEye.w < 1.5) { float3 q3 = (folEye.xyz - c) / (e.xyz + 0.4); k *= smoothstep(0.9, 1.7, dot(q3, q3)); }\n"
    "    wp.xyz = r.xyz + (wp.xyz - r.xyz) * k;\n"
    "  } else [loop] for (int k = 0; k < (int)folN.y; k++) {\n"
    "    float4 kc = folCrowns.Load((int)folN.x + k * 2), ke = folCrowns.Load((int)folN.x + k * 2 + 1);\n"
    "    float3 q = (wp.xyz - kc.xyz) / ke.xyz; float d = dot(q, q);\n"
    "    if (d < best) { best = d; c = kc.xyz; e = ke; }\n"
    "  }\n"
    "  float h = saturate((wp.y - c.y) / (2.0 * e.y) + 0.5), top = min(2.0 * e.y, 12.0) * folN.z * (e.w > 0.5 ? 0.35 : 1.0);\n"
    "  float ph = dot(e.w > 0.5 ? wp.xz : c.xz, folWind.xy) * 0.35 - folN.w * 1.3;\n"
    "  float s = top * h * h * (0.6 * sin(ph) + 0.25 * sin(ph * 2.7 + 1.1) + folWind.z);\n"
    "  float fl = top * h * 0.14 * sin(folN.w * 6.3 + dot(wp.xyz, float3(3.1, 2.3, 1.7)));\n"
    "  fc = float4(c, h); fe = e;\n"
    "  wp.xz += folWind.xy * s + float2(fl, -fl) * 0.5; wp.y += fl * 0.6;\n"
    "  return wp;\n"
    "}\n";

/* psmain after the stages and texture depth (cur: the leaf's colour with the level's baked light), before Snow and
 * the alpha test: the crown lit as one volume. Its leaf cards cut through its middle, so a pixel is lit as the
 * crown's surface in front of it (the ellipsoid of its box, along the view), not as the card: bright towards the
 * sun and the sky, dark away from them and at the bottom; what lies behind the crown's middle is darker (inside);
 * the sun through the leaves from behind, most where the crown is thin. A flat crown (a painted row of trees) keeps
 * its colour but for the glow and its foot. Then the alpha made crisp: a smoothed test (the alpha over its screen
 * derivative), and with MSAA and the alpha test (AlphaCutout's first round) the coverage mask from it (alpha to
 * coverage) with the alpha 1, so the second round draws nothing. nrd3d11.c emits s_vegFolPs1, the lit share (shLit,
 * or 1 without the shadow), s_vegFolPs2, then s_vegFolCov or s_vegFolSmooth. */
static const char s_vegFolPs1[] =
    "  { float3 leaf = cur.rgb, P = i.wpos.xyz, V = normalize(i.wv), L = folSun.xyz, E = max(i.tc3.xyz, 0.02);\n"
    "    float hgt = saturate(i.tc2.w), flatC = saturate(i.tc3.w * 2.0 - 0.5);\n"
    "    float3 q = (P - i.tc2.xyz) / (E * 1.1), v = V / E;\n"
    "    float vv = max(dot(v, v), 1e-8), qv = dot(q, v), rt = sqrt(max(qv * qv - vv * (dot(q, q) - 1.0), 0.0));\n"
    "    float chord = 2.0 * rt / vv, front = max((rt - qv) / vv, 0.0);\n"     /* (m through the crown, m in front) */
    "    float3 N = (q + v * front) / E; N = normalize(N + float3(0, 1e-4, 0));\n"
    "    float thick = saturate(chord / (2.0 * min(E.x, min(E.y, E.z)) + 0.05));\n"
    "    float deep = saturate(front / max(chord, 0.05));\n"
    "    float lit = ";
static const char s_vegFolPs2[] =
    ";\n"
    "    float sunK = lerp(0.35, 1.0, folSun.w) * lit;\n"
    "    float wrap = saturate((dot(N, L) + 0.45) / 1.45), sky = 0.5 + 0.5 * N.y;\n"
    "    float vol = 0.98 + 0.14 * sky + sunK * 0.2 * wrap;\n"
    "    if (folEye.w > 0.5) cur.a *= smoothstep(0.35, 1.1, length(i.wv));\n"      /* (added leaves right before the eye) */
    "    vol *= 1.0 - folCtl.z * smoothstep(0.5, 1.0, deep) * thick;\n"
    "    vol *= lerp(0.86, 1.0, smoothstep(0.0, 0.45, hgt));\n"
    "    vol = lerp(vol, lerp(0.86, 1.03, smoothstep(0.0, 0.5, hgt)), flatC);\n"
    "    float back = pow(saturate(dot(-V, L)), 3.0) * folSun.w * lit;\n"
    "    float3 glow = cur.rgb * float3(1.25, 1.35, 0.6) * back * folCtl.y * lerp(1.0, 0.45, thick);\n"
    "    cur.rgb = saturate(cur.rgb * vol + glow);\n"
    /* a cluster's ragged round edge */
    "    float2 fq = i.tc0.zw; float fd = dot(fq, fq);\n"
    "    if (fd > 0) {\n"        /* (the brighter leaves reach farther out; a quad seen from its edge goes) */
    "      float3 fN = cross(ddx(P), ddy(P)); float fe = abs(dot(fN, V)) / max(length(fN), 1e-12);\n"
    "      cur.a *= saturate((0.92 - sqrt(fd) + 1.6 * (dot(leaf, 1.0 / 3.0) - 0.2)) * 5.0) * smoothstep(0.1, 0.3, fe);\n"
    "    }\n"
    "    float fw = max(fwidth(cur.a), 1e-3), as = saturate((cur.a - 0.5) / fw + 0.5);\n";
static const char s_vegFolSmooth[] =
    "    cur.a = as; }\n";
static const char s_vegFolCov[] =
    "    uint ns = (uint)folCtl.x, k = (uint)round(as * ns);\n"
    "    cov = k >= ns ? 0xffffffffu : (1u << k) - 1u; cur.a = k > 0 ? 1.0 : 0.0; }\n";

/* after s_fxLib in every pixel shader that takes the realtime shadow: the lit share (0 .. 1) of the light space point ls
 * under the trees: their own map (nrd3d11.c nrFoliageShadow, t30: the last cascade's square), 12 taps on a disc of
 * radius r (m), ahead of ls by skip (m); it ends softly at the map's edge. FOL_SHADE: the light their shade leaves; a
 * surface whose baked light (g_baked) is darker than that already is let be: the level's light map or vertex light
 * holds the trees' shade too, made with another sun. */
static const char s_vegShLib[] =
    "#define FOL_SHADE 0.62\n"
    "static float g_baked = 1, g_folMul = 1;\n"
    "Texture2DArray folMap : register(t30);\n"
    "float folLit(float3 ls, float r, float skip) {\n"
    "#ifdef SH_ARRAY\n"
    "  float4 cc = shCasc[(uint)shMisc.x - 1];\n"
    "  float2 uv = float2((ls.x - cc.x) * cc.z + 0.5, 0.5 - (ls.y - cc.y) * cc.z), m = min(uv, 1.0 - uv);\n"
    "  float z = (ls.z - cc.w - skip) * shMisc.y, e = min(m.x, m.y), lit = 0;\n"
    "  if (e <= 0 || z <= 0 || z >= 1) return 1;\n"
    "  [unroll] for (int t = 0; t < 12; t++) {\n"
    "    float a = t * 2.39996323, d = sqrt((t + 0.5) / 12.0) * r * cc.z;\n"
    "    lit += folMap.SampleCmpLevelZero(shadowSmp, float3(uv + float2(cos(a), sin(a)) * d, 0), z);\n"
    "  }\n"
    "  return lerp(1.0, lit / 12.0, saturate(e * 12.0));\n"
    "#else\n"
    "  return 1;\n"
    "#endif\n"
    "}\n";

/* psmain right after the stages, instead of s_fxShadowCalc: the other trees' shade on a leaf; what casts within the
 * crown itself (1.6 of its half depth along the light) is let be, the crown's own shade is s_vegFolPs2's */
static const char s_vegFolSh[] =
    "  float shK = 1, shLit = 1, shFacing = 1;\n"
    "  if (shadowCtl.w) {\n"
    "    shK = 0.8;\n"
    "    shLit = folLit(i.spos.xyz, 0.15, 1.6 * dot(abs(folSun.xyz), i.tc3.xyz) + 0.05);\n"
    "  }\n";

#endif
