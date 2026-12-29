#version 450
// Tone mapping and bloom (HLSL s_pfShader, d8d3d11.c; [Graphics] ToneMap / Bloom, not in the original; 2026-11-18).
// One source, three passes picked by a specialization constant: 0 psbright (quarter resolution: what is brighter
// than the threshold, in linear light), 1 psblur (9 taps along pfPar2.zw), 2 pscomp (the view's pixels: the frame in
// linear light + the bloom, exposure, the tone curve, saturation, contrast, back to display values).
layout(constant_id = 0) const int PASS = 0;
layout(set = 0, binding = 0, std140) uniform Pf { vec4 pfVp; vec4 pfSize; vec4 pfPar; vec4 pfPar2; };
layout(set = 0, binding = 1) uniform sampler2D pfScene;
layout(set = 0, binding = 2) uniform sampler2D pfIn;
layout(set = 0, binding = 3) uniform sampler2D pfUnused;
layout(location = 0) out vec4 o_color;

vec3 toLin(vec3 c) { return pow(max(c, vec3(0.0)), vec3(2.2)); }
vec3 toDisp(vec3 c) { return pow(clamp(c, 0.0, 1.0), vec3(1.0 / 2.2)); }
vec3 aces(vec3 x) { return (x * (2.51 * x + 0.03)) / (x * (2.43 * x + 0.59) + 0.14); }
vec3 hable(vec3 x) { return ((x * (0.15 * x + 0.05) + 0.004) / (x * (0.15 * x + 0.5) + 0.06)) - 0.0667; }

vec4 psbright()
{
    vec2 uv = gl_FragCoord.xy * 4.0 * pfSize.xy, o = pfSize.xy;
    vec2 lo = (pfVp.xy + 0.5) * pfSize.xy, hi = (pfVp.xy + pfVp.zw - 0.5) * pfSize.xy;
    vec3 s = toLin(texture(pfScene, clamp(uv + vec2(-o.x, -o.y), lo, hi)).rgb) +
             toLin(texture(pfScene, clamp(uv + vec2(o.x, -o.y), lo, hi)).rgb) +
             toLin(texture(pfScene, clamp(uv + vec2(-o.x, o.y), lo, hi)).rgb) +
             toLin(texture(pfScene, clamp(uv + vec2(o.x, o.y), lo, hi)).rgb);
    s *= 0.25;
    float l = max(s.r, max(s.g, s.b)), t = pow(pfPar.z, 2.2);
    float k = clamp((l - t) / max(1.0 - t, 1e-3), 0.0, 1.0);
    return vec4(s * (k * k * (3.0 - 2.0 * k)), 1.0);
}

vec4 psblur()
{
    vec2 uv = gl_FragCoord.xy * pfSize.zw, d = pfPar2.zw * pfSize.zw;
    vec2 lo = (floor(pfVp.xy / 4.0) + 0.5) * pfSize.zw, hi = (ceil((pfVp.xy + pfVp.zw) / 4.0) - 0.5) * pfSize.zw;
    vec3 s = texture(pfIn, uv).rgb * 0.227027;
    s += (texture(pfIn, clamp(uv + d * 1.0, lo, hi)).rgb + texture(pfIn, clamp(uv - d * 1.0, lo, hi)).rgb) * 0.1945946;
    s += (texture(pfIn, clamp(uv + d * 2.0, lo, hi)).rgb + texture(pfIn, clamp(uv - d * 2.0, lo, hi)).rgb) * 0.1216216;
    s += (texture(pfIn, clamp(uv + d * 3.0, lo, hi)).rgb + texture(pfIn, clamp(uv - d * 3.0, lo, hi)).rgb) * 0.054054;
    s += (texture(pfIn, clamp(uv + d * 4.0, lo, hi)).rgb + texture(pfIn, clamp(uv - d * 4.0, lo, hi)).rgb) * 0.016216;
    return vec4(s, 1.0);
}

vec4 pscomp()
{
    vec4 src = texelFetch(pfScene, ivec2(gl_FragCoord.xy), 0);
    vec3 c = toLin(src.rgb);
    if (pfPar.y > 0.0)
        c += texture(pfIn, gl_FragCoord.xy * 0.25 * pfSize.zw).rgb * pfPar.y;
    // each curve is entered at the scale that leaves mid grey where it is at Exposure 1 (as the HLSL); 1.6 x the
    // exposed white is the display's white: room for the bloom's sum
    float m = pfPar.w == 1.0 ? 0.52 : pfPar.w == 2.0 ? 1.5 : pfPar.w == 3.0 ? 0.457 : 1.0;
    c *= pfPar.x * m;
    float w = 1.6 * pfPar.x * m;
    if (pfPar.w == 1.0)
        c = aces(c) / aces(vec3(w));
    else if (pfPar.w == 2.0)
        c = hable(c) / hable(vec3(w));
    else if (pfPar.w == 3.0)
        c = (c / (1.0 + c)) / (w / (1.0 + w));
    float lum = dot(c, vec3(0.2126, 0.7152, 0.0722));
    c = mix(vec3(lum), c, pfPar2.x);
    c = pow(max(c, vec3(0.0)) / 0.18, vec3(pfPar2.y)) * 0.18;
    return vec4(toDisp(c), src.a);
}

void main()
{
    if (PASS == 0) o_color = psbright();
    else if (PASS == 1) o_color = psblur();
    else o_color = pscomp();
}
