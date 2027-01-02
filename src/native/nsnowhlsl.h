/* the native renderer (RC_NATIVE_RENDER), [Weather] Snow3D: the HLSL of the snow (nsnowcar.h; new code, not in the original).
 * After s_rainLib (nrainhlsl.h): the same constants b10, height maps t20 / t22, lamps b7; the car's snow grid t23. */
#ifndef NSNOWHLSL_H
#define NSNOWHLSL_H

/* the falling flakes: boxes of flakes standing in the world and repeated round the camera (as the rain's far drops),
 * each swaying on its way down and tumbling; layer: the box (m), its height, the size's scale, alpha */
static const char s_snowFlake[] =
    /* (the sky's light for snow: hardly its colour, or a dusty sky makes the snow look like sand) */
    "float3 skyN() { return lerp(sky.rgb, dot(sky.rgb, float3(0.3, 0.55, 0.15)) * float3(0.985, 1.0, 1.03), 0.85); }\n"
    "struct FlOut { float4 pos : SV_Position; float4 col : COLOR0; float3 uv : TEXCOORD0; };\n"
    "FlOut vsFlake(uint iid : SV_InstanceID, uint vid : SV_VertexID) {\n"
    "  FlOut o; o.pos = float4(0, 0, -1, 0); o.col = 0; o.uv = 0;\n"
    "  uint s = iid * 9u + (uint)(layer.x * 1000.0);\n"
    "  float big = rf(s + 4u), fm = 0.65 + 0.35 * big + 0.25 * rf(s + 3u), t = eye.w;\n"
    "  float3 B = float3(layer.x, layer.y, layer.x), q = float3(rf(s), rf(s + 1u), rf(s + 2u)) * B;\n"
    "  float3 fl = normalize(float3(fwd.x, 1e-4, fwd.z)), c = eye.xyz + float3(fl.x, 0, fl.z) * (layer.x * 0.36) + float3(0, layer.y * 0.14, 0);\n"
    "  q += float3(drift.x * (1.15 - 0.3 * big), drift.y * fm, drift.z * (1.15 - 0.3 * big));\n"
    "  float3 f = frac((q - c) / B + 0.5), p = c + (f - 0.5) * B;\n"
    "  float w1 = 1.1 + 1.6 * rf(s + 5u), ph = rf(s + 6u) * 6.28, am = 0.05 + 0.10 * rf(s + 7u);\n"
    "  p.xz += am * float2(sin(t * w1 + ph), cos(t * w1 * 0.73 + ph * 1.7));\n"
    "  float2 g = top(p.xz); if (p.y < g.x) return o;\n"
    "  float3 v = float3(vel.x, vel.y * fm, vel.z), upst = p - v * (1.1 / max(-v.y, 0.3));\n"
    "  if (top(upst.xz).x > upst.y) return o;\n"
    "  float3 E = p - eye.xyz; float d = length(E); if (d < 0.18) return o;\n"
    "  float r = (0.0035 + 0.0055 * big * big) * layer.z, mr = px.x * d * 0.75, a = layer.w * min(r / mr, 1.0); r = max(r, mr);\n"
    /* (close to the lens a flake is out of focus: bigger and fainter) */
    "  float nearB = saturate(1.0 - d / 1.1); a *= smoothstep(0.18, 0.55, d) * (1.0 - 0.72 * nearB); r *= 1.0 + 1.3 * nearB;\n"
    "  float3 e = abs(f - 0.5) * 2.0; a *= saturate((1.0 - max(e.x, e.z)) * 5.0) * saturate((1.0 - e.y) * 6.0) * saturate((p.y - g.x) / 0.04);\n"
    "  if (a <= 0.004) return o;\n"
    "  float3 V = E / d, S = normalize(cross(V, float3(0, 1, 0.001))), U = cross(S, V);\n"
    "  float an = t * (rf(s + 8u) - 0.5) * 5.0 + ph, sn, cs; sincos(an, sn, cs);\n"
    "  float2 k = kQuad[vid]; float3 X = S * cs + U * sn, Y = U * cs - S * sn;\n"
    "  float tilt = 0.4 + 0.6 * abs(cos(t * (0.8 + 2.0 * rf(s + 5u)) + ph * 3.0));\n"
    /* a fast camera draws it out along its way */
    "  float3 vr = v - camVel.xyz; vr -= V * dot(vr, V); float sp = length(vr) * 0.010;\n"
    "  if (sp > r * 1.2) { X = vr / max(length(vr), 1e-4); Y = cross(X, V); a *= max(r * 1.6 / sp, 0.3); p += X * (k.x * sp) + Y * (k.y * r); }\n"
    "  else p += X * (k.x * r) + Y * (k.y * r * tilt);\n"
    "  float3 ld, L = lamps(p, ld); float fg = fogOf(p);\n"
    "  o.col = float4(lerp(fogC.rgb, saturate(amb.rgb * (skyN() * 1.04 + 0.09) + L * 1.9), fg), saturate(a * (1.0 + 0.8 * min(dot(L, 0.333), 1.0))) * (0.3 + 0.7 * fg));\n"
    "  o.pos = mul(float4(p, 1), viewProj); o.uv = float3(k, max(nearB, saturate(mr / r) * 0.5)); return o;\n"
    "}\n"
    "float4 psFlake(FlOut i) : SV_Target {\n"
    "  float r = length(i.uv.xy); if (r > 1) discard;\n"
    "  float th = atan2(i.uv.y, i.uv.x), rr = r * (1.0 + 0.16 * (1.0 - i.uv.z) * cos(th * 6.0));\n"     /* (six blunt arms) */
    "  float a = i.col.a * (1.0 - smoothstep(lerp(0.45, 0.05, i.uv.z), 1.0, rr));\n"
    "  return float4(i.col.rgb * a, a);\n"
    "}\n";

/* the snow on a car: the drawn mesh again in shells lifted along the car's up, kept where the grid (t23: thickness,
 * height of the body the sky sees there) has snow of that height. film: the grid's corner x, z and its cells a metre;
 * layer: the shells, the thickest (m), the grid's cells across and along; invVP: the world into the car's space */
static const char s_snowCar[] =
    "float3 skyN() { return lerp(sky.rgb, dot(sky.rgb, float3(0.3, 0.55, 0.15)) * float3(0.985, 1.0, 1.03), 0.85); }\n"
    "Texture2D<float2> snT : register(t23);\n"
    "struct SOut { float4 pos : SV_Position; float3 bp : TEXCOORD0; float3 wp : TEXCOORD1; float3 bw : TEXCOORD2; nointerpolation float h : TEXCOORD3; };\n"
    "SOut vsCarSnow(float3 pos : POSITION, uint iid : SV_InstanceID) {\n"
    "  SOut o; float4 w = mul(float4(pos, 1), world); o.bw = w.xyz; o.bp = mul(w, invVP).xyz;\n"
    "  o.h = (iid + 0.15) / layer.x * layer.y; o.wp = w.xyz + camVel.xyz * o.h;\n"          /* (camVel: here the car's up) */
    "  precise float4 cp = mul(mul(float4(o.wp, 1), viewM), projM); o.pos = cp; return o;\n"
    "}\n"
    "float vn(float2 p, uint k) {\n"
    "  float2 c = floor(p), f = p - c; f = f * f * (3 - 2 * f); int2 i = (int2)c;\n"
    "  return lerp(lerp(cellf(i, k), cellf(i + int2(1, 0), k), f.x), lerp(cellf(i + int2(0, 1), k), cellf(i + int2(1, 1), k), f.x), f.y);\n"
    "}\n"
    /* the snow's height over the body at b (car space) */
    "float snowAt(float3 b, float lump) {\n"
    "  float2 q = (b.xz - film.xy) * film.zw - 0.5, c = floor(q), f = q - c; f = f * f * (3 - 2 * f); float s = 0, w = 0;\n"
    "  [unroll] for (int k = 0; k < 4; k++) {\n"
    "    int2 o = int2(k & 1, k >> 1), i = (int2)c + o; if (any(i < 0) || i.x >= (int)layer.z || i.y >= (int)layer.w) continue;\n"
    "    float2 v = snT.Load(int3(i, 0)); float m = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) * smoothstep(0.024, 0.006, abs(v.y - b.y));\n"
    "    s += v.x * m; w += m;\n"
    "  }\n"
    "  return s / max(w, 0.45) * lump;\n"
    "}\n"
    "float lumpAt(float3 b) { return 0.55 + 0.6 * vn(b.xz * 110.0, 3u) + 0.3 * vn(b.xz * 330.0, 4u); }\n"
    "float4 psCarSnow(SOut i) : SV_Target {\n"
    "  float3 n = cross(ddx(i.bw), ddy(i.bw)); n *= rsqrt(max(dot(n, n), 1e-30)); float3 V = eye.xyz - i.bw; if (dot(n, V) < 0) n = -n;\n"
    "  float up = dot(n, camVel.xyz); float T = snowAt(i.bp, lumpAt(i.bp)) * smoothstep(0.25, 0.5, up);\n"
    /* the first shell is the thin cover itself, its edge ragged; the others stand where the snow is as high */
    "  float grain = (0.0003 * vn(i.bp.xz * 420.0, 5u) + 0.0008 * vn(i.bp.xz * 120.0, 6u));\n"
    /* the dust the wheels throw up: on the first shell, low, thinner upwards, patchy; the paint shows through */
    "  float hy = saturate((i.bp.y - szP.x) * szP.y), nd = vn(i.bp.xz * 60.0 + i.bp.y * 47.0, 7u) * 0.6 + vn(i.bp.zy * 210.0 + i.bp.x * 90.0, 8u) * 0.4;\n"
    "  float ad = i.h < layer.y / layer.x * 0.5 ? 0.25 * szP.z * smoothstep(0.15, 0.85, szP.z * 0.25 + 1.0 - hy * 1.7 + (nd - 0.5) * 0.9) * saturate(up * 2 + 1.2) : 0;\n"
    "  float hs = layer.y / layer.x, tp = max(T, hs * 0.16); if ((T < grain + 0.00005 || i.h > tp) && ad < 0.01) discard;\n"
    "  float e = 0.0035; float2 gr = float2(snowAt(i.bp + float3(e, 0, 0), lumpAt(i.bp + float3(e, 0, 0))), snowAt(i.bp + float3(0, 0, e), lumpAt(i.bp + float3(0, 0, e)))) - T;\n"
    "  float3 X = vel.xyz, Z = drift.xyz, N = normalize(n - (X * gr.x + Z * gr.y) / e * 0.8);\n"      /* (the car's side and front) */
    "  float3 ld, L = lamps(i.wp, ld); float nl = saturate(dot(N, normalize(ld + n * 1e-4)) * 0.75 + 0.25);\n"
    "  float side = lerp(0.80, 1.0, saturate(i.h / max(T, 1e-4) * 1.4));\n"
    "  float3 c = float3(0.93, 0.955, 1.0) * (amb.rgb * (skyN() * (0.62 + 0.40 * saturate(N.y)) + 0.10 * saturate(dot(N, normalize(sun.xyz))) * sun.w * 3.0) * side + L * nl * 1.5);\n"
    /* (a shell's edge fades over its own height: no steps seen from the side) */
    "  float a = T < grain + 0.00005 || i.h > tp ? 0 : smoothstep(0.0, 1.0, (T - grain) / 0.0016) * (i.h < hs * 0.5 ? 1 : saturate((tp - i.h) / hs + 0.12));\n"
    "  a = max(a, ad);\n"
    "  c = lerp(fogC.rgb, saturate(c), fogOf(i.wp)); return float4(c * a, a);\n"
    "}\n";

#endif
