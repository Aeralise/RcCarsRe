/* the native renderer (RC_NATIVE_RENDER): the atmosphere's HLSL (src\native\natmo.c; new code, not in the original).
 * Slots (gfx co-ordination): cbuffer CbAtmo b10 (as SSAO / tone mapping: a pass slot, bound before each pass), textures t24 .. t29, samplers s12 (wrap) / s13 (clamp); the
 * realtime shadow maps where nrShadowEnd binds them for the receivers (t8 dynamic, t9 the level's, s4 compare).
 * Conventions as the renderer's: row vectors (mul(v, M)), left-handed, depth 0 .. 1, world y up, metres.
 * DEPTH_MS (defined by natmo.c for a multisampled frame): the depth copy is read at sample 0. */
#ifndef NATMOHLSL_H
#define NATMOHLSL_H

static const char s_atmoHlsl[] =
    "cbuffer CbAtmo : register(b10) {\n"
    "  row_major float4x4 aInvVP;\n"    /* clip -> world (this view) */
    "  row_major float4x4 aPrevVP;\n"   /* world -> clip (the view's previous frame) */
    "  row_major float4x4 aShVP;\n"     /* world -> the shadow map's light space */
    "  float4 aEye;\n"                  /* the eye; w: the clouds' clock (s) */
    "  float4 aSun;\n"                  /* to the clouds' light (unit); w: its strength */
    "  float4 aSunCol;\n"               /* the light's colour */
    "  float4 aAmb;\n"                  /* the sky's mean colour (its texture) as the clouds' ambient */
    "  float4 aLayer;\n"                /* the base's and the top's height (m above y 0), the planet's radius, the
                                         * march's reach (m) */
    "  float4 aCover;\n"                /* coverage 0 .. 1, extinction (1 / m), the detail's erosion, the light
                                         * march's first step (m) */
    "  float4 aWind;\n"                 /* the shape noise's offset (m); w: the weather map's offset (m) */
    "  float4 aLow;\n"                  /* the clouds' target: w, h, 1 / w, 1 / h */
    "  float4 aView;\n"                 /* the view: x, y, w, h (pixels) */
    "  float4 aFog;\n"                  /* the dome's fog: colour, density */
    "  float4 aFogP;\n"                 /* start, end, mode (0 none, 1 EXP, 2 EXP2, 3 LINEAR), the clouds' power */
    "  float4 aProj;\n"                 /* the projection's _33, _43; the frame (the jitter), the history's weight */
    "  float4 aFade;\n"                 /* the sine of the elevation where the clouds begin / are whole, the
                                         * distance where they begin to fade / are gone (m) */
    "  float4 aCasc[4]; float4 aCascB[4]; float4 aMisc; float4 aStat;\n"   /* D8SHADOWCASCADES (d3d8emu.h) */
    "  float4 aShaft;\n"                /* to the shafts' light (unit); w: their strength */
    "  float4 aShaftC;\n"               /* the shafts' colour; w: the haze's extinction (1 / m) */
    "  float4 aShaftP;\n"               /* the march's reach (m), its steps, the phase's g, the level's map on */
    "  float4 aHalf;\n"                 /* the half resolution target: w, h, 1 / w, 1 / h */
    "  float4 aBlur;\n"                 /* the blur's step (texels x, y); zw: the sun on the view (uv) */
    "  float4 aRad;\n"                  /* screen-space shafts: the sun's fade 0 .. 1, the decay, the reach's share
                                         * (the shadow map's shafts: z = the trees' map is there);
                                         * w: the debug view (RCCARSRE_ATMODBG) */
    "  float4 aCovB;\n"                 /* the weather map's share of the coverage, the lowest clouds' height share, the
                                         * firmness after the detail, the extinction for the light (1 / m) */
    "  float4 aCovC;\n"                 /* x: the sky texture's height in texels (0: no painted skyline); y: the eye's height over the
                                         * painted horizon's distance */
    "  float4 aSunD;\n"                 /* (Sky) to the sun; w: the disc's angular radius (tangent) */
    "  float4 aSunC;\n"                 /* (Sky) the disc's edge colour; w: the glow's strength */
    "  float4 aSunG;\n"                 /* (Sky) the glow's colour; w: the painted skyline's texture height, 0 none */
    "  float4 aAirD;\n"                 /* (Atmosphere) to the sun / moon; w: how low it stands 0 .. 1 */
    "  float4 aAirC;\n"                 /* the air's colour at the horizon; w: its thickness (1 / m) */
    "  float4 aAirS;\n"                 /* the glow's colour towards the sun; w: the fog's share that takes the air's colour */
    "  float4 aAirF;\n"                 /* the level's fog: colour; w: density */
    "  float4 aAirP;\n"                 /* its start, end, mode; w: the horizon's blend */
    "};\n"
    "Texture3D aShape : register(t24); Texture3D aDetail : register(t25); Texture2D aWeather : register(t26);\n"
    "Texture2D aCur : register(t27); Texture2D aHist : register(t28);\n"
    "Texture2D aLine : register(t28);\n"  /* (psover: the painted skyline, one row) */
    "#ifdef DEPTH_MS\n"
    "Texture2DMS<float> aDepth : register(t29);\n"
    "float depthAt(int2 p) { return aDepth.Load(p, 0); }\n"
    "#else\n"
    "Texture2D<float> aDepth : register(t29);\n"
    "float depthAt(int2 p) { return aDepth.Load(int3(p, 0)); }\n"
    "#endif\n"
    "SamplerState aWrap : register(s12); SamplerState aClamp : register(s13);\n"
    "#ifdef SHAFTS\n"
    "Texture2DArray shadowMap : register(t8); Texture2DArray staticMap : register(t9);\n"
    "Texture2DArray folMap : register(t30);\n"    /* (veg, Foliage=1: the trees' own map, the last cascade's square) */
    "SamplerComparisonState shadowSmp : register(s4);\n"
    "#endif\n"
    "float4 vsfull(uint id : SV_VertexID) : SV_Position {\n"
    "  float2 t = float2((id << 1) & 2, id & 2); return float4(t * float2(2, -2) + float2(-1, 1), 0, 1);\n"
    "}\n"
    /* interleaved gradient noise (Jimenez 2014): the marches' start, a new pattern each frame */
    "float ign(float2 p) { return frac(52.9829189 * frac(dot(p, float2(0.06711056, 0.00583715)))); }\n"
    "float3 dirAt(float2 uv) {\n"     /* the view's ray at uv (0 .. 1 over the view) */
    "  float4 a = mul(float4(uv.x * 2 - 1, 1 - uv.y * 2, 0.5, 1), aInvVP);\n"
    "  return normalize(a.xyz / a.w - aEye.xyz);\n"
    "}\n"
    "float hg(float c, float g) { float g2 = g * g; return (1 - g2) / pow(max(1 + g2 - 2 * g * c, 1e-4), 1.5); }\n"
    /* ---- the clouds: a shell between two spheres around the planet's centre below the eye ---- */
    "float3 centre() { return float3(aEye.x, -aLayer.z, aEye.z); }\n"
    "float sphereOut(float3 o, float3 d, float r) {\n"  /* the far hit of a sphere around 0 from inside */
    "  float b = dot(o, d), q = dot(o, o) - r * r; return -b + sqrt(max(b * b - q, 0));\n"
    "}\n"
    "float h01At(float3 p) { return saturate((length(p - centre()) - aLayer.z - aLayer.x) / (aLayer.y - aLayer.x)); }\n"
    /* the shape: the Perlin-Worley noise (its values spread evenly over 0 .. 1, so the coverage is the covered share)
     * above a threshold that rises with the height: a flat base, a round top; the weather map moves the coverage and
     * the height from cloud to cloud. Kept soft (a slow rise from the edge inwards) for the detail to eat into */
    "float cloudBase(float3 p, float h) {\n"
    "  float2 wm = aWeather.SampleLevel(aWrap, (p.xz + aWind.w) * (1.0 / 21000.0), 0).rg;\n"
    "  float cov = saturate(aCover.x + (wm.r - 0.5) * aCovB.x), x = h / lerp(aCovB.y, 1.0, wm.g);\n"
    "  float s = aShape.SampleLevel(aWrap, (p + aWind.xyz) * (1.0 / 5600.0), 0).r;\n"
    "  return saturate(s - 1.0 + cov * saturate(1.0 - x * x)) * smoothstep(0.0, 0.06, h);\n"
    "}\n"
    /* the detail: billows of 100 .. 425 m, near ones down to some 15 m, bent by larger swirls, eaten out of the soft
     * shape (upside down at the base: wisps); the density then rises slowly from the edge inwards (squared), so the
     * outline frays into thin shreds and is no hard skin */
    "float cloudDetail(float3 p, float h, float b, float fine) {\n"
    "  float3 q = p + aWind.xyz * 1.6;\n"
    "  if (fine > 0) q += (aDetail.SampleLevel(aWrap, q.zxy * (1.0 / 4300.0), 0).rgb - 0.5) * 420.0 * fine;\n"
    "  float3 n = aDetail.SampleLevel(aWrap, q * (1.0 / 1700.0), 0).rgb;\n"
    "  float f = 1.0 - (n.r * 0.6 + n.b * 0.4);\n"
    "  if (fine > 0) {\n"
    "    float3 m = aDetail.SampleLevel(aWrap, q.yzx * (1.0 / 610.0), 0).rgb;\n"
    "    float g = aDetail.SampleLevel(aWrap, q.zxy * (1.0 / 230.0), 0).g;\n"
    "    f = lerp(f, 1.0 - (m.r * 0.45 + m.g * 0.3 + g * 0.25), 0.55 * fine);\n"
    "  }\n"
    /* (the octaves' mean lies close to a half: stretched, so that it bites deep in places and leaves others) */
    "  f = saturate((f - 0.5) * (1.0 + 1.5 * fine) + 0.5);\n"
    "  f = lerp(1.0 - f, f, saturate(h * 6.0));\n"
    "  b = saturate((b - f * aCover.z) * aCovB.z); return b * b * (1.6 - 0.6 * b);\n"
    "}\n"
    /* the optical depth towards the light: five steps, each longer */
    "float lightDepth(float3 p) {\n"
    "  float od = 0, s = aCover.w, t = 0;\n"
    "  [unroll] for (int k = 0; k < 5; k++) {\n"
    "    t += s * 0.5; float3 q = p + aSun.xyz * t; float hq = h01At(q), b = cloudBase(q, hq);\n"
    "    if (k < 2 && b > 0) b = cloudDetail(q, hq, b, 0); else b = saturate((b - 0.4 * aCover.z) * aCovB.z);\n"
    "    od += b * s; t += s * 0.5; s *= 1.8;\n"
    "  }\n"
    "  return od * aCovB.w;\n"
    "}\n"
    /* the march at low resolution: r the sun's light (x aSunCol later), g the ambient's, b the mean distance (m),
     * a the opacity; all premultiplied by the opacity and faded at the horizon and far away */
    "float4 psmarch(float4 sp : SV_Position) : SV_Target {\n"
    "  float3 d = dirAt(sp.xy * aLow.zw);\n"
    /* (seen from the dome's middle: from a high camera the painted horizon, about 160 m away, lies lower) */
    "  d = normalize(d + float3(0, aCovC.y, 0));\n"
    "  float reach = aLayer.w;\n"
    "  if (d.y < aFade.x) return float4(0, 0, reach, 0);\n"
    "  float3 o = aEye.xyz - centre();\n"
    "  float t0 = sphereOut(o, d, aLayer.z + aLayer.x), t1 = sphereOut(o, d, aLayer.z + aLayer.y);\n"
    "  if (t0 > aFade.w) return float4(0, 0, reach, 0);\n"
    "  t1 = min(t1, t0 + 5.5 * (aLayer.y - aLayer.x));\n"
    "  float n = lerp(96.0, 48.0, saturate(d.y * 1.6));\n"
    "  float dt = (t1 - t0) / n, skip = 0, t = t0 + dt * ign(sp.xy + aProj.z * 5.588238);\n"
    "  float c = dot(d, aSun.xyz);\n"
    /* the light in three octaves of the multiple scattering (Hillaire 2016: each octave a smaller extinction and a
     * flatter phase); the weights sum to about 1 on a side facing the light, the silver lining comes on top */
    "  float lining = min(hg(c, 0.7) * 0.07, 0.9), back = 0.85 - 0.2 * c;\n"
    "  float T = 1, sunS = 0, ambS = 0, dw = 0, ws = 0;\n"
    "  int near1 = 0;\n"
    "  [loop] for (int i = 0; i < 110; i++) {\n"
    "    if (t > t1) break;\n"
    "    float3 p = aEye.xyz + d * t; float h = h01At(p);\n"
    "    float b = cloudBase(p, h);\n"
    /* (steps twice as long through clear air; one back when a cloud is met) */
    "    if (b <= 0.0) { if (near1 > 0) { t += dt; near1--; } else { t += dt * 2.0; skip = 1; } continue; }\n"
    "    if (skip > 0) { t -= dt; skip = 0; near1 = 3; continue; }\n"
    "    near1 = 3;\n"
    "    {\n"
    "      b = cloudDetail(p, h, b, saturate((9000.0 - t) / 5000.0));\n"
    "      [branch] if (b > 0.004) {\n"
    "        float od = lightDepth(p), sig = b * aCover.y;\n"
    "        float sl = (0.62 * back + lining) * exp(-od) + 0.36 * exp(-od * 0.3) + 0.42 * exp(-od * 0.05);\n"
    "        float ex = exp(-sig * dt), k = T * (1.0 - ex);\n"
    "        sunS += k * sl; ambS += k * lerp(0.75, 1.0, h); dw += k * t; ws += k;\n"
    "        T *= ex;\n"
    "        if (T < 0.02) { T = 0; break; }\n"
    "      }\n"
    "    }\n"
    "    t += dt;\n"
    "  }\n"
    "  float dist = ws > 0 ? dw / ws : min(t0, reach);\n"
    "  float f = smoothstep(aFade.x, aFade.y, d.y) * saturate((aFade.w - dist) / (aFade.w - aFade.z));\n"
    "  return float4(sunS * f, ambS * f, min(dist, 60000.0), (1.0 - T) * f);\n"
    "}\n"
    /* the temporal resolve: the history at this point's place in the previous frame, clamped to the 3 x 3 of the
     * new march */
    "float4 psresolve(float4 sp : SV_Position) : SV_Target {\n"
    "  int2 ip = int2(sp.xy), hi = int2(aLow.xy) - 1;\n"
    "  float4 c = aCur.Load(int3(ip, 0)), mn = c, mx = c;\n"
    "  [unroll] for (int y = -1; y <= 1; y++) [unroll] for (int x = -1; x <= 1; x++) {\n"
    "    float4 v = aCur.Load(int3(clamp(ip + int2(x, y), 0, hi), 0)); mn = min(mn, v); mx = max(mx, v);\n"
    "  }\n"
    "  float3 d = dirAt(sp.xy * aLow.zw);\n"
    "  float4 pc = mul(float4(aEye.xyz + d * max(c.b, 1.0), 1), aPrevVP);\n"
    "  float2 pu = float2(pc.x / pc.w * 0.5 + 0.5, 0.5 - pc.y / pc.w * 0.5);\n"
    "  float w = aProj.w;\n"
    "  if (pc.w <= 0 || pu.x < 0 || pu.y < 0 || pu.x > 1 || pu.y > 1) w = 0;\n"
    "  float4 h = clamp(aHist.SampleLevel(aClamp, pu, 0), mn, mx);\n"
    "  return lerp(c, h, w);\n"
    "}\n"
    /* the clouds over the dome's own pixels, premultiplied (the frame x (1 - a) + the clouds' light). The dome's
     * vertex shader is still bound: its texture coordinates find the painted skyline (natmoTexUpload skyLine), and
     * nothing below it - the painted rocks - gets clouds. The clouds fade into the dome's fog, less than the dome
     * itself does (aFogP.w: the power of the fog's clear share) */
    "struct OverIn { float4 pos : SV_Position; float4 col : COLOR; float4 tc0 : TEXCOORD0; };\n"
    /* (Sky=1: the dome's distance, smooth over the edges between its faces, natmo.c smFill; else the pixel's own) */
    "Texture2D<float4> skySm : register(t53);\n"
    "float domeW(float2 uv, float w) {\n"
    "  float3 d = dirAt(uv); float2 p = float2(atan2(d.x, d.z) / 6.2831853 * 48, (asin(clamp(d.y, -1, 1)) * 57.29578 + 20) / 110 * 24) - 0.5;\n"
    "  float2 i = floor(p), f = p - i, g = 1 - f; float c = 0;\n"
    "  float2 bw[4] = { g * g * g / 6, (4 - 6 * f * f + 3 * f * f * f) / 6, (4 - 6 * g * g + 3 * g * g * g) / 6, f * f * f / 6 };\n"
    "  [unroll] for (int y = 0; y < 4; y++) [unroll] for (int x = 0; x < 4; x++) {\n"
    "    int2 q = (int2)i + int2(x, y) - 1; if (q.y > 23) q = int2(q.x + 24, 47 - q.y);\n"
    "    c += skySm.Load(int3((q.x + 96) % 48, max(q.y, 0), 0)).a * (bw[x].x * bw[y].y);\n"
    "  }\n"
    "  return c > 0.01 ? c * dot(d, dirAt(0.5)) : w;\n"
    "}\n"
    "float4 psover(OverIn i) : SV_Target {\n"
    "  float4 sp = i.pos, c = aCur.SampleLevel(aClamp, (sp.xy - aView.xy) / aView.zw, 0);\n"
    "  float f = 1, m = 1; sp.w = domeW((sp.xy - aView.xy) / aView.zw, sp.w);\n"
    "  if (aFogP.z == 1) f = exp(-sp.w * aFog.w);\n"
    "  else if (aFogP.z == 2) f = exp(-(sp.w * aFog.w) * (sp.w * aFog.w));\n"
    "  else if (aFogP.z == 3) f = saturate((aFogP.y - sp.w) / max(aFogP.y - aFogP.x, 1e-4));\n"
    "  f = pow(f, aFogP.w);\n"
    "  if (aCovC.x > 0) {\n"          /* (the skyline's texture height; two texels soft) */
    "    float2 uv = i.tc0.xy; float line0 = aLine.SampleLevel(aWrap, float2(uv.x, 0.5), 0).r;\n"
    "    m = saturate((line0 - uv.y) * aCovC.x * 0.5);\n"
    "  }\n"
    "  if (aRad.w > 0) {\n"           /* (RCCARSRE_ATMODBG: 1 opacity, 2 sun, 3 ambient, 4 fog, 5 the mask) */
    "    float v = aRad.w == 1 ? c.a : aRad.w == 2 ? c.r : aRad.w == 3 ? c.g : aRad.w == 4 ? f : m;\n"
    "    return float4(v.xxx, 1);\n"
    "  }\n"
    /* (aSunCol.w, dust in the air: the light comes from all sides, so sunlit and shaded parts lie closer together) */
    "  c.r = lerp(c.r, c.a * 0.62, 0.42 * aSunCol.w);\n"
    "  c *= m;\n"
    "  return float4(f * (aSunCol.rgb * c.r + aAmb.rgb * c.g) + (1 - f) * aFog.rgb * c.a, c.a);\n"
    "}\n"
    /* (Sky) the sun on the dome's pixels: a round disc, a soft glow round it, both behind the painted land */
    "float4 pssun(OverIn i) : SV_Target {\n"
    "  float3 d = dirAt((i.pos.xy - aView.xy) / aView.zw); float c = dot(d, aSunD.xyz);\n"
    "  float r = length(cross(d, aSunD.xyz)) / max(c, 1e-4) / aSunD.w, fw = max(fwidth(r), 1e-4);\n"
    "  if (c <= 0 || r > 14) discard;\n"
    "  float m = 1;\n"
    "  if (aSunG.w > 0) m = saturate((aLine.SampleLevel(aWrap, float2(i.tc0.x, 0.5), 0).r - i.tc0.y) * aSunG.w * 0.5);\n"
    "  float disc = saturate((1 - r) / fw + 0.5), q = max(r - 1, 0);\n"
    "  float g = aSunC.w * (0.45 * exp(-q * 1.2) + 0.55 * exp(-q * 0.35)) * saturate((14 - r) * 0.25);\n"
    "  float3 body = lerp(lerp(1, aSunC.rgb, 0.35), aSunC.rgb, smoothstep(0, 1, r));\n"
    /* (the glow is light added: it never darkens a bright sky; the disc covers) */
    "  return float4((aSunG.rgb * (g * (1 - disc)) + body * disc + (ign(i.pos.xy) - 0.5) / 255.0) * m, disc * m);\n"
    "}\n"
    /* the dome's depth (the screen-space shafts' sky mask; blend MIN) */
    "float4 psdomez(float4 sp : SV_Position) : SV_Target { return sp.z; }\n"
    "float3 worldAt(float2 uv, float z) {\n"
    "  float4 a = mul(float4(uv.x * 2 - 1, 1 - uv.y * 2, z, 1), aInvVP); return a.xyz / a.w;\n"
    "}\n"
    "float hazeAt(float up) { return 0.45 + 1.35 * exp(-max(up + 0.5, 0) * 0.35); }\n"
    /* ---- the shafts through the realtime shadow map ---- */
    "#ifdef SHAFTS\n"
    "float folVis(float3 ls) {\n"
    "  float4 cc = aCasc[(uint)aMisc.x - 1];\n"
    "  float2 uv = float2((ls.x - cc.x) * cc.z + 0.5, 0.5 - (ls.y - cc.y) * cc.z), m = min(uv, 1.0 - uv);\n"
    "  float z = (ls.z - cc.w) * aMisc.y, e = min(m.x, m.y);\n"
    "  if (e <= 0 || z <= 0 || z >= 1) return 1;\n"
    "  return lerp(1.0, folMap.SampleCmpLevelZero(shadowSmp, float3(uv, 0), z), saturate(e * 8.0));\n"
    "}\n"
    "float shadowVis(float3 q) {\n"
    "  float3 ls = mul(float4(q, 1), aShVP).xyz;\n"
    "  [loop] for (uint c = 0; c < (uint)aMisc.x; c++) {\n"
    "    float4 cc = aCasc[c];\n"
    "    float2 uv = float2((ls.x - cc.x) * cc.z + 0.5, 0.5 - (ls.y - cc.y) * cc.z);\n"
    "    float z = (ls.z - cc.w) * aMisc.y;\n"
    "    if (uv.x > 0.01 && uv.y > 0.01 && uv.x < 0.99 && uv.y < 0.99 && z > 0 && z < 1) {\n"
    "      float v = shadowMap.SampleCmpLevelZero(shadowSmp, float3(uv, c), z - aCascB[c].x);\n"
    "      if (aShaftP.w > 0) v = min(v, staticMap.SampleCmpLevelZero(shadowSmp, float3(uv, c), z - aCascB[c].x - aStat.y * aMisc.y));\n"
    "      if (c + 1 == (uint)aMisc.x) {\n"     /* (no hard end at the last map's edge) */
    "        float2 e = min(uv, 1.0 - uv); v = lerp(1.0, v, saturate(min(e.x, e.y) * 8.0));\n"
    "      }\n"
    "      return aRad.z > 0 ? min(v, folVis(ls)) : v;\n"
    "    }\n"
    "  }\n"
    "  return 1;\n"
    "}\n"
    /* a part of the resolution (aHalf): r the share of the haze along the ray that lies in shadow, g the pixel's distance
     * (m). The world is a model's: a post is a few centimetres wide, so the steps lie close together near the eye and
     * grow with the distance (t ~ u^2). The haze is thicker near the ground. The dither is the same in every frame (no
     * shimmer; the blur takes it out) */
    "float4 psshaft(float4 sp : SV_Position) : SV_Target {\n"
    "  int2 fp = min(int2(sp.xy * aHalf.zw * aView.zw), int2(aView.zw) - 1);\n"
    "  float z = depthAt(fp + int2(aView.xy));\n"
    "  float3 v = worldAt((fp + 0.5) / aView.zw, z) - aEye.xyz;\n"
    "  float len = length(v), L = min(len, aShaftP.x); float3 d = v / max(len, 1e-4);\n"
    "  int n = (int)aShaftP.y; float j = ign(sp.xy), s = 0, a = 0, T = 1;\n"
    "  [loop] for (int i = 0; i < n; i++) {\n"
    "    float u = (i + j) / n, t = L * u * u, k = aShaftC.w * hazeAt(d.y * t) * L * 2 * u / n, w = T * k;\n"
    "    T *= exp(-k); a += w; s += (1.0 - shadowVis(aEye.xyz + d * t)) * w;\n"
    "  }\n"
    "  return float4(s / max(a, 1e-5), len, 0, 0);\n"
    "}\n"
    "#endif\n"
    /* the blur: 9 taps along aBlur.xy, weighted by the distance's likeness */
    "float4 psblur(float4 sp : SV_Position) : SV_Target {\n"
    "  float2 c = aCur.Load(int3(sp.xy, 0)).rg; float s = 0, w = 0;\n"
    "  [unroll] for (int k = -4; k <= 4; k++) {\n"
    "    float2 v = aCur.SampleLevel(aClamp, (sp.xy + aBlur.xy * k) * aHalf.zw, 0).rg;\n"
    "    float g = exp(-k * k * 0.12) * exp(-abs(v.g - c.g) / max(c.g * 0.08, 0.5));\n"
    "    s += v.r * g; w += g;\n"
    "  }\n"
    "  return float4(s / w, c.g, 0, 0);\n"
    "}\n"
    /* the view's mean share of the haze that lies in shadow (16 x 9 points), blended into the last frames' (1 x 1
     * texel; r / g) */
    "float4 psshmean(float4 sp : SV_Position) : SV_Target {\n"
    "  float s = 0, a = 0;\n"
    "  [loop] for (int y = 0; y < 9; y++) [loop] for (int x = 0; x < 16; x++) {\n"
    "    float2 v = aCur.Load(int3((float2(x, y) + 0.5) / float2(16, 9) * aHalf.xy, 0)).rg;\n"
    "    float w = 1.0 - exp(-aShaftC.w * min(v.g, aShaftP.x)); s += v.r * w; a += w;\n"
    "  }\n"
    "  return float4(saturate(s / max(a, 1e-4)) * 0.06, 0.06, 0, 0.06);\n"
    "}\n"
    "bool isSky(float z, float dz) { return 1 - z <= (1 - dz) * 1.06 + 4e-6; }\n"   /* (relative: the dome's cap is steep) */
    /* full resolution: the half resolution haze picked by the distance's likeness. The level's own fog already has the
     * light of a haze lit all over, so the shafts are only the contrast round the view's mean: haze with more light
     * than the mean is brighter (more so towards the sun), with less darker. A place all in the sun or all in shade
     * stays as it is. */
    "float4 psshcomp(float4 sp : SV_Position) : SV_Target {\n"
    "  int2 fp = int2(sp.xy) - int2(aView.xy);\n"
    "  float3 v = worldAt((fp + 0.5) / aView.zw, depthAt(int2(sp.xy))) - aEye.xyz;\n"
    "  float len = length(v); float3 d = v / max(len, 1e-4);\n"
    "  float2 hp = (fp + 0.5) / aView.zw * aHalf.xy - 0.5; int2 h0 = int2(floor(hp)); float2 fr = hp - h0;\n"
    "  float s = 0, w = 0;\n"
    "  [unroll] for (int k = 0; k < 4; k++) {\n"
    "    int2 o = int2(k & 1, k >> 1);\n"
    "    float2 v2 = aCur.Load(int3(clamp(h0 + o, 0, int2(aHalf.xy) - 1), 0)).rg;\n"
    "    float b = (o.x ? fr.x : 1 - fr.x) * (o.y ? fr.y : 1 - fr.y) + 1e-3;\n"
    "    float g = b * exp(-abs(v2.g - len) / max(len * 0.06, 0.3));\n"
    "    s += v2.r * g; w += g;\n"
    "  }\n"
    "  s /= max(w, 1e-5);\n"
    "  float2 mn = aHist.Load(int3(0, 0, 0)).rg; float m = mn.x / max(mn.y, 1e-4);\n"
    /* (forward scattering: strong towards the sun, hardly any away from it, so no veil there) */
    "  float ph = clamp(hg(dot(d, aShaft.xyz), aShaftP.z), 0.3, 3.0);\n"
    "  float a = 1.0 - exp(-aShaftC.w * hazeAt(d.y * min(len, aShaftP.x) * 0.4) * min(len, aShaftP.x)), more = (m - s) * a;\n"
    /* (a dark place with a hole: most of the view's air lies in shadow; the light that falls in stands out from every
     * side, and the thin air of a few metres counts more) */
    "  float dark = smoothstep(0.55, 0.95, m) * exp(-len * 0.05); ph = max(ph, 1.1 * dark);\n"
    "  float li = aShaft.w * ph * max(more, 0) * (1 + 2.5 * dark) * (len > 400 ? 0.45 : 1); \n"
    /* a clear track (aStat.w: 1, one with a haze of its own 0): the sky keeps its blue but close round the sun, over the land less
     * light; the contrast is the shaded air's (aStat.z: the dome's depth is there, t26) */
    "  bool sky = len > 400; if (aStat.z > 0) sky = sky || isSky(depthAt(int2(sp.xy)), aWeather.Load(int3(int2(sp.xy), 0)).r);\n"
    "  float near = smoothstep(0.94, 0.995, dot(d, aShaft.xyz)), cap = lerp(0.36, sky ? lerp(0.032, 0.12, near) : 0.15, aStat.w);\n"
    "  li = cap * (1.0 - exp(-li / cap));\n"      /* (no white-out in thick haze) */
    "  float dk = 0.5 * (1.0 - exp(-max(-more, 0) * aShaft.w * min(ph, 1.6) * 1.6 / 0.5)) * (len > 400 ? 0.4 : lerp(1, sky ? 0.5 : 0.65, aStat.w));\n"
    /* (the clear blue sky over the land: a rock's shade in the air was a straight dark edge across it) */
    "  if (sky) { float up = 1 - 0.9 * smoothstep(0.03, 0.22, d.y) * (1 - near) * aStat.w; li *= up; dk *= up; }\n"
    "  return float4(aShaftC.rgb * li + (more > 0.002 ? (ign(sp.xy) - 0.5) / 255.0 : 0), dk);\n"
    "}\n"
    /* ---- (Atmosphere) the air between the eye and the land: one full resolution pass at the view's end, before the shafts.
     * Nothing within 25 m. Where the level has its own fog the fog's part of the pixel only takes the air's colour of
     * that direction (no second haze), and the painted sky is touched at its horizon alone. ---- */
    "float4 psair(float4 sp : SV_Position) : SV_Target {\n"
    "  int2 p = int2(sp.xy); float2 uv = (sp.xy - aView.xy) / aView.zw;\n"
    "  float z = depthAt(p), dz = aHist.Load(int3(p, 0)).r;\n"
    "  float3 v = worldAt(uv, z) - aEye.xyz; float len = length(v); float3 d = v / max(len, 1e-4);\n"
    "  float cs = dot(d, aAirD.xyz), away = 0.5 - 0.5 * cs;\n"
    "  float mie = pow(saturate(cs), 5) * (0.35 + 0.65 * aAirD.w) + 0.35 * pow(saturate(cs), 40);\n"
    "  float3 A = saturate(aAirC.rgb * lerp(1, float3(0.90, 0.97, 1.05), away) + aAirS.rgb * mie);\n"
    "  float a = 0, h = 0;\n"
    "  if (z >= 1 && dz >= 1) return 0;\n"
    "  float D = dz < 1 ? length(worldAt(uv, dz) - aEye.xyz) : 1e6;\n"
    "  float sky = smoothstep(0.55, 0.96, len / D);\n"     /* (a backdrop near the dome: between the two, no edge) */
    "  float hor = aAirP.w * exp(-abs(d.y) * 9);\n"        /* (land, sea and sky meet in the same air) */
    "  float as = max(hor, (0.16 * exp(-max(d.y, 0) * 6) + 0.12 * mie) * aAirP.w);\n"
    "  if (sky < 1) {\n"
    "    float t = max(len - 25, 0), x = t * t / (t + 25);\n"
    "    float up = max(aEye.y + v.y * 0.5, 0);\n"          /* (thinner above) */
    "    a = 1 - exp(-aAirC.w * exp(-up / 60) * x);\n"
    "    float f = aAirP.z == 1 ? exp(-aAirF.w * len) : aAirP.z == 2 ? exp(-aAirF.w * aAirF.w * len * len) :\n"
    "              aAirP.z == 3 ? saturate((aAirP.y - len) / max(aAirP.y - aAirP.x, 1e-3)) : 1;\n"
    "    h = (1 - f) * aAirS.w * saturate(t / 50) * (1 - sky);\n"
    "  }\n"
    "  a = lerp(a, max(as, a * saturate(-d.y * 12)), sky);\n"      /* (the far sea below the horizon goes on getting hazier) */
    "  float3 add = A * a + (1 - a) * h * (A - aAirF.rgb);\n"
    "  return float4(add + (ign(sp.xy) - 0.5) / 255.0 * saturate(a * 20), a);\n"
    "}\n"
    /* ---- the screen-space shafts (no realtime shadow; the sun on the view) ---- */
    /* half resolution: r the sky's pixels (the dome's depth where the frame's depth is not nearer) near the sun, g the same
     * with nothing in the way; the radial blur keeps both, so r / g is what reaches a pixel past the edges */
    "float4 psrmask(float4 sp : SV_Position) : SV_Target {\n"
    "  int2 fp = min(int2(sp.xy * aHalf.zw * aView.zw), int2(aView.zw) - 1) + int2(aView.xy);\n"
    "  float z = depthAt(fp), dz = aHist.Load(int3(fp, 0)).r;\n"
    "  float sky = isSky(z, dz) ? 1.0 : 0.0;\n"
    "  float2 uv = sp.xy * aHalf.zw; float2 r = (uv - aBlur.zw) * float2(aView.z / aView.w, 1);\n"
    "  float g = exp(-dot(r, r) * 5.0); return float4(sky * g, g, 0, 0);\n"
    "}\n"
    /* the radial blur towards the sun: 24 taps with a decay (two rounds: aRad.z the reach's share) */
    "float4 psradial(float4 sp : SV_Position) : SV_Target {\n"
    "  float2 uv = sp.xy * aHalf.zw, st = (aBlur.zw - uv) * aRad.z / 24.0; float2 s = 0; float w = 1, n = 0;\n"
    "  float j = ign(sp.xy);\n"
    "  [unroll] for (int k = 0; k < 24; k++) { s += aCur.SampleLevel(aClamp, uv + st * (k + j), 0).rg * w; n += w; w *= aRad.y; }\n"
    "  return float4(s / n, 0, 0);\n"
    "}\n"
    "float4 psradcomp(float4 sp : SV_Position) : SV_Target {\n"
    "  float2 uv = (sp.xy - aView.xy) / aView.zw;\n"
    "  float2 s = aCur.SampleLevel(aClamp, uv, 0).rg; float k = aShaft.w * aRad.x, open = saturate(s.x / max(s.y, 1e-3));\n"
    "  float z = depthAt(int2(sp.xy)), avg = 0; bool sky = isSky(z, aHist.Load(int3(int2(sp.xy), 0)).r);\n"
    /* how much is in the sun's way in the rays beside this one (5, 12 and 26 degrees round the sun): over open ground nothing
     * cuts the light, so there are no rays and no veil */
    "  float2 as = float2(aView.z / aView.w, 1), r = (uv - aBlur.zw) * as;\n"
    "  [unroll] for (int i = 0; i < 6; i++) {\n"
    "    float an = (i & 1 ? 1 : -1) * (i < 2 ? 0.087 : i < 4 ? 0.21 : 0.45), cs = cos(an), sn = sin(an);\n"
    "    float2 q = aCur.SampleLevel(aClamp, aBlur.zw + float2(r.x * cs - r.y * sn, r.x * sn + r.y * cs) / as, 0).rg;\n"
    "    avg += saturate(q.x / max(q.y, 1e-3)) / 6;\n"
    "  }\n"
    "  float cut = smoothstep(0.03, 0.45, 1 - min(avg, open));\n"
    "  if (sky)\n"          /* (the sky has its light: only less behind an edge) */
    "    return float4(0, 0, 0, lerp(0.24, 0.08, aStat.w) * (1 - exp(-k * 1.5 * s.y * smoothstep(0, 1, 1 - open) / 0.24)));\n"
    /* (the light between the eye and the land there: little in front of what is near, so the car keeps its contrast; the
     * rays of a gap stand out: more than in proportion to how open the way to the sun is) */
    "  float len = length(worldAt(uv, z) - aEye.xyz), li = k * s.x * (0.2 + 1.3 * open * open) * (0.12 + 0.88 * cut) * (1 - exp(-len * 0.22));\n"
    "  float cap = lerp(0.36, 0.12, aStat.w), sh = smoothstep(0, 1, 1 - open) * smoothstep(0.02, 0.35, avg) * (1 - exp(-len * 0.22));\n"
    "  li = cap * (1 - exp(-li / cap));\n"
    /* (a clear track: the rays between the lit ones are darker) */
    "  float dk = aStat.w * 0.22 * (1 - exp(-k * 1.6 * s.y * sh / 0.22));\n"
    "  return float4(aShaftC.rgb * li + (ign(sp.xy) - 0.5) / 255.0 * min(s.x * 20, 1), dk);\n"
    "}\n";

#endif
