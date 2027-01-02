/* the native renderer (RC_NATIVE_RENDER): the HLSL of the open sky and the snow's depth at a point of the ground (nfield.h makes the
 * maps and has the same functions in C; new code, not in the original). After s_fxLib (snP, snCtl), before s_dfxLib.
 *
 *   float skyOpen(float3 p)              1 under the open sky .. 0 deep under a roof
 *   float snowDepth(float3 p, float3 n)  the snow lying at p, 0 .. 1 (1: SNOW_M metres), n the face's normal
 *   float snowShow(float D, float h, float3 p, float px)   how much of the ground it hides; h: the ground's own relief, 1 high
 *   float iceSnow(float3 p)              the same as snowDepth on frozen water: a rim along the land
 * t48: the topmost surface over x, z (m; -1e9 none); t49: up to two covered floors (height, open, height, open);
 * t50: x0, z0, cells a metre, cells across (0: no map - all is open). */
#ifndef NFIELDHLSL_H
#define NFIELDHLSL_H

static const char s_fieldLib[] =
    "Texture2D<float> fldT : register(t48); Texture2D<float4> fldF : register(t49); Buffer<float4> fldB : register(t50);\n"
    "#define SNOW_M 0.03\n"
    "float fHash(float2 p) { uint n = (uint)(int)p.x * 1597334677u ^ (uint)(int)p.y * 3812015801u;\n"
    "  n = (n ^ (n >> 15)) * 0x2c1b3c6du; n = (n ^ (n >> 12)) * 0x297a2d39u; n ^= n >> 15;\n"
    "  return (float)(n >> 8) * (1.0 / 16777216.0); }\n"
    "float fNoise(float2 p) { float2 c = floor(p), f = p - c; f = f * f * (3 - 2 * f);\n"
    "  return lerp(lerp(fHash(c), fHash(c + float2(1, 0)), f.x), lerp(fHash(c + float2(0, 1)), fHash(c + 1), f.x), f.y); }\n"
    "float skyOpenN(float3 p, float ny) {\n"
    "  float tol = 0.4 + 0.22 * min(sqrt(saturate(1 - ny * ny)) / max(ny, 0.15), 5);\n"          /* (a steep face rises within its cell) */
    "  float4 B = fldB[0]; if (B.w < 1) return 1;\n"
    "  float2 q = (p.xz - B.xy) * B.z - 0.5, c = floor(q), f = q - c; if (any(c < 1) || any(c > B.w - 3)) return 1;\n"
    "  float s = 0, w = 0;\n"
    "  [unroll] for (int k = 0; k < 4; k++) {\n"
    "    int2 o = int2(k & 1, k >> 1); int3 i = int3((int2)c + o, 0); float m = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y), v = 1;\n"
    "    if (fldT.Load(i) > p.y + tol) {\n"
    "      float4 F = fldF.Load(i); float a = abs(F.x - p.y), b = abs(F.z - p.y); if (min(a, b) > 3) continue;\n"
    "      v = a <= b ? F.y : F.w;\n"
    "    }\n"
    "    s += v * m; w += m;\n"
    "  }\n"
    "  return w > 0.01 ? s / w : saturate(1.3 - ny * 1.6);\n"
    "}\n"
    "float skyOpen(float3 p) { return skyOpenN(p, 1); }\n"
    "float fldH(float2 xz, float y) {\n"
    "  float4 B = fldB[0]; float2 q = clamp((xz - B.xy) * B.z - 0.5, 0, B.w - 2), c = floor(q), f = q - c; float s = 0;\n"
    "  [unroll] for (int k = 0; k < 4; k++) { int2 o = int2(k & 1, k >> 1); float h = fldT.Load(int3((int2)c + o, 0));\n"
    "    s += (h < -1e8 ? y : h) * (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y); }\n"
    "  return s;\n"
    "}\n"
    /* the same for fldLevel: a cell much farther up or down than the face's own slope tells (lim: beside a deck, at a rock's
     * foot) is another surface and counts as level with p, softly; ok: how much was its own */
    "float fldS(float2 xz, float y, float lim, inout float ok) {\n"
    "  float4 B = fldB[0]; float2 q = clamp((xz - B.xy) * B.z - 0.5, 0, B.w - 2), c = floor(q), f = q - c; float s = 0;\n"
    "  [unroll] for (int k = 0; k < 4; k++) { int2 o = int2(k & 1, k >> 1); float d = fldT.Load(int3((int2)c + o, 0)) - y;\n"
    "    float m = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) * saturate(3 - 2 * abs(d) / lim); s += d * m; ok += m; }\n"
    "  return s;\n"
    "}\n"
    /* how level the ground lies, smooth over the faces' edges: the slope of the topmost surface over 40 cm; at a step the
     * side that goes on level counts; never far above the face's own (the side of a wall stays bare) */
    "float fldLevel(float3 p, float ny) {\n"
    "  float4 B = fldB[0]; if (B.w < 1 || any(abs((p.xz - B.xy) * B.z - B.w * 0.5) > B.w * 0.5 - 4)) return ny;\n"
    "  const float e = 0.4; float lim = 0.45 + 0.6 * min(sqrt(saturate(1 - ny * ny)) / max(ny, 0.1), 4);\n"
    "  float ok = 0, hc = fldS(p.xz, p.y, lim, ok);\n"
    "  float4 h = float4(fldS(p.xz - float2(e, 0), p.y, lim, ok), fldS(p.xz + float2(e, 0), p.y, lim, ok), fldS(p.xz - float2(0, e), p.y, lim, ok), fldS(p.xz + float2(0, e), p.y, lim, ok));\n"
    "  float2 a = hc - h.xz, b = h.yw - hc, wa = 1 / (0.0016 + a * a), wb = 1 / (0.0016 + b * b), g = (a * wa + b * wb) / (wa + wb) / e;\n"
    "  return lerp(ny, min(rsqrt(1 + dot(g, g)), saturate((ny - 0.10) * 3.2)), saturate(ok * 0.2));\n"      /* (the rest: as the face itself) */
    "}\n"
    "float snowNz(float2 p) { return fNoise(p * 0.7) * 0.6 + fNoise(p * 2.3 + 5.3) * 0.4; }\n"
    "float snowSky(float3 p, float ny, float nz) { float v = skyOpenN(p, ny); return v >= 1 ? 1 : smoothstep(0.12, 0.8, v + (nz - 0.5) * 2.4 * v * (1 - v)); }\n"
    /* snFt: at the foot of what is steep (a root, a rock, a wall) the snow lies up against it, a hand high and uneven, so that it
     * does not end in the line where the two meshes meet (2026-12-30; nrfxhlsl.h s_fxSnow, by ngndblend.c's map of the ground) */
    "static float snFt = 0;\n"
    /* (snRd: at a bent edge how much more level the smooth normal is than the face, 0 away from it: from a root's level top the
     * snow runs out down its steep side, nsnow.c nsnowRound) */
    "static float snRd = 0;\n"
    "float snowDepth(float3 p, float3 n) {\n"
    "  if (snP.x <= 0.01) return 0;\n"
    "  float nz = snowNz(p.xz), ny = snCtl.z ? 0.62 + 0.38 * abs(n.y) : fldLevel(p, n.y);\n"
    "  float D = saturate((ny - 0.50) * 2.7 + (nz - 0.5) * 0.7);\n"
    "  if (!snCtl.z) D = max(D, max(snFt, snRd > 0.02 ? saturate((min(n.y, 0.6) - 0.50) * 2.7 + min(snRd, 0.45) * 4 + (nz - 0.5) * 0.7) : 0));\n"
    "  return D * snowSky(p, n.y, nz) * snP.x;\n"
    "}\n"
    /* the snow's own soft light and dark: drifts and the slope, so that a wide white field is not one flat white */
    "float snowTone(float3 p, float3 n) { return 0.90 + 0.07 * fNoise(p.xz * 0.35 + 3.1) + 0.05 * fNoise(p.xz * 1.7) + 0.05 * (fldLevel(p, n.y) - 0.8); }\n"
    "float iceSnow(float3 p) {\n"
    "  float nz = snowNz(p.xz), l = 0, D = 0.30 * smoothstep(0.35, 0.8, nz);\n"
    "  if (fldB[0].w >= 1) {\n"
    "    [unroll] for (int k = 0; k < 8; k++) { float s, c; sincos(k * 0.7854 + 0.3, s, c);\n"
    "      l += saturate((fldH(p.xz + float2(c, s) * (k & 1 ? 0.95 : 0.4), -1e3) - p.y + 0.03) * 20); }\n"
    "    D = max(D, smoothstep(0.02, 0.5, l / 8 + (nz - 0.5) * 0.35));\n"
    "  }\n"
    "  return D * snowSky(p, 1, nz) * snP.x;\n"
    "}\n"
    "float snowShow(float D, float h, float3 p, float px) {\n"
    "  float fine = lerp(0.5, fNoise(p.xz * 11.0 + p.y * 7.0) * 0.55 + fNoise(p.xz * 37.0 + p.y * 23.0) * 0.45, saturate(1.6 - px * 40));\n"
    "  float t = saturate(h * 0.55 + fine * 0.45); return smoothstep(0.05 + 0.32 * t, 0.36 + 0.56 * t, D);\n"
    "}\n";

#endif
