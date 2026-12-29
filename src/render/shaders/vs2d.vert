#version 450
// The pre-transformed vertices (HLSL vsmain, d8d3d11.c): D3DFVF_XYZRHW | DIFFUSE | TEX2, (x + 0.5, y + 0.5) in
// pixels keeps Direct3D 8's pixel centres, position * (1 / rhw) keeps the driver's own perspective.
#extension GL_GOOGLE_include_directive : require
#include "d8common.glsl"
#define VSOUT out
#include "d8io.glsl"

layout(location = 0) in vec4 i_pos;
layout(location = 1) in vec4 i_col;     // R8G8B8A8_UNORM of the D3DCOLOR's bytes B, G, R, A
layout(location = 2) in vec2 i_uv0;
layout(location = 3) in vec2 i_uv1;

out gl_PerVertex { vec4 gl_Position; float gl_ClipDistance[1]; };

vec4 tc2d(uint ti, vec2 a, vec2 b) { return ti == 0u ? vec4(a, 0, 0) : ti == 1u ? vec4(b, 0, 0) : vec4(0); }

void main()
{
    float w = 1.0 / i_pos.w;
    gl_Position = vec4(((i_pos.x + 0.5 - screen.z) * screen.x - 1.0) * w, (1.0 - (i_pos.y + 0.5 - screen.w) * screen.y) * w,
                       i_pos.z * w, w);
    io_col = i_col.zyxw; io_spos = vec4(0); io_wpos = vec4(0); io_aux = vec4(0, 0, 0, 1); gl_ClipDistance[0] = 1.0;
    io_tc0 = tc2d(texIndex[0], i_uv0, i_uv1); io_tc1 = tc2d(texIndex[1], i_uv0, i_uv1);
    io_tc2 = tc2d(texIndex[2], i_uv0, i_uv1); io_tc3 = tc2d(texIndex[3], i_uv0, i_uv1);
    io_wn = vec3(0); io_wv = vec3(0);
}
