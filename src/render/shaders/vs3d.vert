#version 450
// The 3D path's vertices (HLSL vs3d, d8d3d11.c): world / view / projection, Direct3D 8's vertex lighting, the
// generated texture coordinates and the texture matrices, the shadow map's light space, the vertex fog, the clip
// plane. The FVF's layout comes as specialization constants (the HLSL's HAS_NORMAL / HAS_DIFFUSE / NTEX / TEXnT
// macros); every input exists (the missing ones read a zero buffer, vkrender.c).
#extension GL_GOOGLE_include_directive : require
#include "d8common.glsl"
#define VSOUT out
#include "d8io.glsl"

layout(constant_id = 0) const bool HAS_NORMAL = false;
layout(constant_id = 1) const bool HAS_DIFFUSE = false;
layout(constant_id = 2) const int NTEX = 0;
layout(constant_id = 3) const int TEX0SZ = 0;   // D3DFVF_TEXCOORDSIZE: 0 float2, 1 float3, 2 float4, 3 float
layout(constant_id = 4) const int TEX1SZ = 0;
layout(constant_id = 5) const int TEX2SZ = 0;
layout(constant_id = 6) const int TEX3SZ = 0;

layout(location = 0) in vec3 i_pos;
layout(location = 1) in vec3 i_nrm;
layout(location = 2) in vec4 i_col;
layout(location = 3) in vec4 i_t0;
layout(location = 4) in vec4 i_t1;
layout(location = 5) in vec4 i_t2;
layout(location = 6) in vec4 i_t3;

out gl_PerVertex { vec4 gl_Position; float gl_ClipDistance[1]; };

// a set as the texture transform takes it: the missing coordinates as Direct3D 8 fills them
vec4 tcOf(vec4 v, int sz)
{
    return sz == 3 ? vec4(v.x, 1, 0, 0) : sz == 0 ? vec4(v.xy, 1, 0) : sz == 1 ? vec4(v.xyz, 1) : v;
}

void main()
{
    vec4 wp = vec4(i_pos, 1) * world;
    gl_Position = (wp * view) * proj;
    vec4 vc = vec4(1);
    if (HAS_DIFFUSE)
        vc = i_col.zyxw;
    // Direct3D 8's vertex lighting in camera space (see the HLSL's comment); ratio: the share of the light that is
    // not directional (the modern ShadowSelf rule of a lit car, spos.w)
    vec3 ep = (wp * view).xyz; float ratio = 1.0;
    if (light.x != 0u) {
        vec3 n = vec3(0);
        if (HAS_NORMAL) {
            n = i_nrm * mat3(normalWV);
            if (texCtl.y != 0u) n = normalize(n);
        }
        vec4 md = light.z != 0u ? vc : matDiffuse, ma = light.w != 0u ? vc : matAmbient, me = light2.x != 0u ? vc : matEmissive;
        vec3 dif = vec3(0), amb = ambient.rgb;
        for (uint k = 0u; k < light.y; k++) {
            vec3 ld = lDir[k].xyz * mat3(view), L = ld; float att = 1.0;
            if (lDir[k].w != 3.0) {
                vec3 d = (vec4(lPos[k].xyz, 1) * view).xyz - ep; float dist = length(d); L = d / max(dist, 1e-6);
                att = dist > lPos[k].w ? 0.0 : 1.0 / max(lAtt[k].x + lAtt[k].y * dist + lAtt[k].z * dist * dist, 1e-6);
                if (lDir[k].w == 2.0) {
                    float rho = dot(-L, -ld);
                    att *= rho > lSpot[k].x ? 1.0 : rho <= lSpot[k].y ? 0.0 :
                           pow(clamp((rho - lSpot[k].y) / max(lSpot[k].x - lSpot[k].y, 1e-6), 0.0, 1.0), lAtt[k].w);
                }
            }
            dif += lDiffuse[k].rgb * max(dot(n, L), 0.0) * att; amb += lAmbient[k].rgb * att;
        }
        vec3 ac = me.rgb + ma.rgb * amb, tot = ac + md.rgb * dif;
        vc = vec4(clamp(tot, 0.0, 1.0), md.a);
        ratio = clamp(dot(ac, vec3(1)) / max(dot(tot, vec3(1)), 1e-4), 0.0, 1.0);
    }
    io_col = vc; io_spos = vec4((wp * shadowVP).xyz, ratio); io_wpos = wp; gl_ClipDistance[0] = dot(wp, clipPlane);
    vec4 sets[4] = vec4[4](vec4(0), vec4(0), vec4(0), vec4(0));
    if (NTEX > 0) sets[0] = tcOf(i_t0, TEX0SZ);
    if (NTEX > 1) sets[1] = tcOf(i_t1, TEX1SZ);
    if (NTEX > 2) sets[2] = tcOf(i_t2, TEX2SZ);
    if (NTEX > 3) sets[3] = tcOf(i_t3, TEX3SZ);
    // the generated coordinates (D3DTSS_TCI_*): the camera space normal, position and reflection vector
    vec3 en = vec3(0);
    if (HAS_NORMAL) {
        en = i_nrm * mat3(normalWV);
        if (texCtl.y != 0u) en = normalize(en);
    }
    vec3 ev = texCtl.x != 0u ? normalize(ep) : vec3(0, 0, 1);
    // the normal in the shadow map's light axes (ShadowSelf), the vertex fog
    vec3 sn = vec3(0);
    if (HAS_NORMAL)
        sn = (i_nrm * mat3(world)) * mat3(shadowVP);
    float fv = 1.0;
    if (fogCtl.x != 0u && fogCtl.y == 0u && fogCtl.z != 0u) fv = fogFactor(fogCtl.z, (fogCtl.w & 2u) != 0u ? length(ep) : ep.z);
    io_aux = vec4(sn, fv);
    vec3 er = ev - 2.0 * dot(en, ev) * en;
    vec4 tc[4];
    for (int n = 0; n < 4; n++) {
        uint g = texGen[n];
        vec4 c = g == 1u ? vec4(en, 1) : g == 2u ? vec4(ep, 1) : g == 3u ? vec4(er, 1) : sets[texIndex[n]];
        if ((texXform[n] & 0xffu) != 0u) c = c * texM[n];
        tc[n] = c;
    }
    io_tc0 = tc[0]; io_tc1 = tc[1]; io_tc2 = tc[2]; io_tc3 = tc[3];
    // the point lights: the world normal, the eye (the view's translation turned back: -R t) - the vertex
    vec3 wn = vec3(0);
    if (HAS_NORMAL)
        wn = i_nrm * mat3(world);
    io_wn = wn; io_wv = -(mat3(view) * vec3(view[0][3], view[1][3], view[2][3])) - wp.xyz;
}
