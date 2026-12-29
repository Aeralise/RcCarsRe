/* the native renderer (RC_NATIVE_RENDER): [Nature] Sky, the generated pixel shader's part for a sky texture (nrd3d11.c genPS,
 * PF_SKY). The stages, the tint and the fog stay the dome's own; only the lookup and the last bit change. */
#ifndef NSKYHLSL_H
#define NSKYHLSL_H

/* the magnified lookup: the 16 texels round the point once as a B-spline (a smooth sky without texel blocks), once as
 * Catmull-Rom kept inside the 4 nearest texels' range (the painted land's edge at least as crisp as before); where
 * the two differ there is an edge and the second is taken. A picture not magnified (a mod's 4k sky) is sampled as
 * before. SampleLevel at the texels' centres keeps the sampler's addressing and the texture's range (HDR too). */
static const char s_skyFxLib[] =
    /* the cleaned sky's colour by direction (natmo.c smFill: 48 x 24, -20 degrees .. the zenith; a: how far the dome is; a row more: where the painted land begins, 0 .. 1 down the picture) through a B-spline; it takes the
     * place of the dome's where that is sky, which hides the creases between the dome's faces. a 0: there is none */
    "Texture2D<float4> skySm : register(t53);\n"
    "static float skyFar = 1;\n"   /* (the fog's distance, smooth over the dome's edges too, against the pixel's own) */
    "float4 skySmooth(float4 t, float3 d, float v) {\n"
    "  float len = length(d); d /= len; float2 p = float2(atan2(d.x, d.z) / 6.2831853 * 48, (asin(clamp(d.y, -1, 1)) * 57.29578 + 20) / 110 * 24) - 0.5;\n"
    "  float2 i = floor(p), f = p - i, g = 1 - f; float4 c = 0;\n"
    "  float2 bw[4] = { g * g * g / 6, (4 - 6 * f * f + 3 * f * f * f) / 6, (4 - 6 * g * g + 3 * g * g * g) / 6, f * f * f / 6 };\n"
    "  [unroll] for (int y = 0; y < 4; y++) [unroll] for (int x = 0; x < 4; x++) {\n"
    "    int2 q = (int2)i + int2(x, y) - 1; if (q.y > 23) q = int2(q.x + 24, 47 - q.y);\n"
    "    c += skySm.Load(int3((q.x + 96) % 48, max(q.y, 0), 0)) * (bw[x].x * bw[y].y);\n"
    "  }\n"
    "  float3 e = abs(c.rgb - t.rgb); float k = max(e.r, max(e.g, e.b));\n"
    "  t.rgb = lerp(t.rgb, c.rgb, (c.a > 0.01 ? 1 : 0) * max(1 - smoothstep(0.07, 0.16, k), smoothstep(0, 0.06, skySm.Load(int3(0, 24, 0)).x - frac(v)))); if (c.a > 0.01) skyFar = c.a / len; return t;\n"
    "}\n"
    "float4 skyTex(Texture2D t, SamplerState s, float2 uv) {\n"
    "  float2 sz; t.GetDimensions(sz.x, sz.y);\n"
    "  float2 p = uv * sz, w2 = max(abs(ddx(p)), abs(ddy(p))); float4 b = t.Sample(s, uv);\n"
    "  if (max(w2.x, w2.y) > 0.75) return b;\n"
    "  p -= 0.5; float2 i = floor(p), f = p - i, g = 1 - f;\n"
    "  float2 bw[4] = { g * g * g / 6, (4 - 6 * f * f + 3 * f * f * f) / 6, (4 - 6 * g * g + 3 * g * g * g) / 6, f * f * f / 6 };\n"
    "  float2 cw[4] = { f * (-0.5 + f * (1 - 0.5 * f)), 1 + f * f * (-2.5 + 1.5 * f), f * (0.5 + f * (2 - 1.5 * f)), f * f * (-0.5 + 0.5 * f) };\n"
    "  float4 bs = 0, cr = 0, mn = 1e30, mx = -1e30;\n"
    "  [unroll] for (int y = 0; y < 4; y++) [unroll] for (int x = 0; x < 4; x++) {\n"
    "    float4 c = t.SampleLevel(s, (i + float2(x, y) - 0.5) / sz, 0);\n"
    "    bs += c * (bw[x].x * bw[y].y); cr += c * (cw[x].x * cw[y].y);\n"
    "    if ((x == 1 || x == 2) && (y == 1 || y == 2)) { mn = min(mn, c); mx = max(mx, c); }\n"
    "  }\n"
    "  cr = clamp(cr, mn, mx); float3 e = abs(cr.rgb - bs.rgb);\n"
    "  return lerp(bs, cr, smoothstep(0.012, 0.05, max(e.r, max(e.g, e.b))));\n"
    "}\n"
    "float skyIgn(float2 p) { return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))); }\n";

/* the output: one 8 bit step of triangular noise, so the frame's 8 bits show no bands */
static const char s_skyFxEnd[] =
    "  cur.rgb += (skyIgn(i.pos.xy) + skyIgn(i.pos.yx + 47.3) - 1.0) / 255.0;\n";

#endif
