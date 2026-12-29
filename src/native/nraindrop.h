/* the native renderer (RC_NATIVE_RENDER), [Weather] Rain3D: the HLSL of the real drops, one copy for the rain's own passes
 * (nrainhlsl.h) and for the ground's shader (nrmathlsl.h s_mtPost: the rings in the puddles). New code, not in the
 * original. nrain.c has the same arithmetic in C (nearAt, nearList, sizeOf).
 * Who includes it defines: RD_CLOCK (s), RD_SLOT a block's slot (s), RD_DOWN the way down shown (s), RD_HIST(n) the
 * strength at whole second n mod 64, RD_SZ (the smallest size, the largest, the exponent), RD_WIN the maps' middles,
 * RD_SEA (the drawn sea against its rest level, that level), RD_H / RD_D the height maps. */
#ifndef NRAINDROP_H
#define NRAINDROP_H

static const char s_rainDropLib[] =
    "uint rh(uint n) { n = (n ^ 61u) ^ (n >> 16); n *= 9u; n ^= n >> 4; n *= 0x27d4eb2du; n ^= n >> 15; return n; }\n"
    "float rf(uint n) { return (float)(rh(n) & 0xffffffu) * (1.0 / 16777216.0); }\n"
    "float cellf(int2 c, uint k) { return rf((uint)(c.x * 73856093) ^ (uint)(c.y * 19349663) ^ (k * 83492791u)); }\n"
    /* what the rain meets first at x, z: its height, its kind (nothing known: far below) */
    "float2 top(float2 xz) {\n"
    "  float2 r = float2(-1e9, 8), a = abs(xz - RD_WIN.xy), b = abs(xz - RD_WIN.zw);\n"
    "  if (max(a.x, a.y) < 27.9) r = RD_H.Load(int3((int2)floor(xz * 16.0) & 1023, 0));\n"
    "  bool sea = r.y > 5.5 && r.y < 6.5 && abs(r.x - RD_SEA.y) < 0.5;\n"
    "  if (max(b.x, b.y) < 14.9) { float d = RD_D.Load(int3((int2)floor(xz * 8.0) & 255, 0)); \n"
    "    if (d > 5000) { d -= 10000; if (r.y > 5.5 && r.y < 6.5 || d > r.x) r = float2(d, 6); }\n"      /* (the sea's waves now) */
    "    else if (d > r.x) r = float2(d, 0); }\n"
    "  else if (sea) r.x += RD_SEA.x;\n"
    "  return r;\n"
    "}\n"
    /* ---- the real drops: one drop, one path, one place, one size, one mark ----
     * The ground is a grid of cells of 2.1 cm, 6 x 6 of them a block. In each slot of time one cell of a block is hit,
     * the cells in an order of the block's own, so a cell is hit once in 36 slots. The cell and the slot give all
     * the rest: the moment, the place, the size, whether the rain was strong enough for this one. So the falling drop,
     * its splash and the mark a pixel finds in its cell are the same event. */
    "static const uint kA[12] = {1u, 5u, 7u, 11u, 13u, 17u, 19u, 23u, 25u, 29u, 31u, 35u};\n"
    "static const uint kInv[12] = {1u, 29u, 31u, 23u, 25u, 17u, 19u, 11u, 13u, 5u, 7u, 35u};\n"
    "uint ih(int2 c, uint k) { return rh((uint)c.x * 73856093u ^ (uint)c.y * 19349663u ^ k * 83492791u); }\n"
    "float hf(uint h) { return (float)(h & 0xffffffu) * (1.0 / 16777216.0); }\n"
    "float phaseOf(uint h) { return (float)(h >> 16) * (1.0 / 65536.0); }\n"
    /* a drop's size (1: 5 mm across) of its even random number u: many small ones, few large; a rain that has just begun
     * (weak still) has few drops, but larger ones */
    "float sizeOf(float u, float str) { return lerp(RD_SZ.x, RD_SZ.y, pow(max(u, 1e-5), RD_SZ.z * lerp(0.5, 1.0, saturate(str * 1.6)))); }\n"
    /* how much faster than the mean a drop of that size falls */
    "float fallOf(float s) { return 0.55 + 0.75 * sqrt(s); }\n"
    /* the strength when it set out, < 0: this one did not fall */
    "float fell(int2 b, uint k, float t0) {\n"
    "  float tb = t0 - RD_DOWN; if (tb < 0) return -1; float s = RD_HIST((uint)tb & 63u);\n"
    "  return hf(ih(b, k + 0x5000u)) < s ? s : -1;\n"
    "}\n"
    /* where in its cell (x, y the world's x, z), its size */
    "float3 place(int2 c, uint k, float str) {\n"
    "  uint h = ih(c, k + 0x900u); return float3(((float2)c + 0.2 + 0.6 * float2(hf(h), hf(rh(h + 1u)))) * 0.021, sizeOf(hf(rh(h + 2u)), str));\n"
    "}\n"
    /* the rings in standing water at p (the world's x, z at height y): the water's slope (x, z) there; every real drop
     * of the last second within reach. foot: a pixel's size there (m): a ring's crest is never drawn finer than that */
    "float2 rainRings(float3 p, float foot) {\n"
    "  float2 g = 0; int2 b0 = (int2)floor(p.xz / 0.126); int n = min((int)ceil(0.95 / RD_SLOT), 3);\n"
    "  [unroll] for (int y = -1; y <= 1; y++) [unroll] for (int x = -1; x <= 1; x++) {\n"
    "    int2 b = b0 + int2(x, y); uint h = ih(b, 0xabcdu); float ph = phaseOf(h); uint K = (uint)floor(RD_CLOCK / RD_SLOT + ph);\n"
    "    [loop] for (int j = 0; j < n; j++) {\n"
    "      uint k = K - (uint)j; float t0 = ((float)k - ph) * RD_SLOT, str = fell(b, k, t0); if (str < 0) continue;\n"
    "      uint idx = (kA[h % 12u] * (k % 36u) + (h >> 8) % 36u) % 36u;\n"
    "      float3 at = place(b * 6 + int2(idx % 6u, idx / 6u), k, str); float s = at.z, life = 0.35 + 0.6 * saturate(s), age = RD_CLOCK - t0;\n"
    "      if (age >= life) continue;\n"
    "      float2 d = p.xz - at.xy; float r = length(d), R = 0.004 + (0.075 + 0.05 * s) * age, la = max(0.009 + 0.013 * s, foot * 2.2), w = (r - R) / la;\n"
    "      if (w > 0.75 || w < -1.75) continue;\n"
    "      if (top(at.xy).x > p.y + 0.4) continue;\n"          /* (a roof took it) */
    "      float q = age / life, env = w > 0 ? 1 - w / 0.75 : 1 + w / 1.75, a = (0.24 + 1.05 * saturate(s)) * (1 - q) * sqrt(1 - q) * min(0.05 / la, 1) * env;\n"
    "      g += d / max(r, 1e-4) * (a * cos(w * 6.28318));\n"
    "    }\n"
    "  }\n"
    "  return g;\n"
    "}\n";

#endif
