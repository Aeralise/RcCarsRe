#version 450
// A full-screen triangle (HLSL vsfxaa / vsao): uv (0, 0) at the top left of the viewport.
layout(location = 0) out vec2 o_uv;
out gl_PerVertex { vec4 gl_Position; };

void main()
{
    vec2 t = vec2((gl_VertexIndex << 1) & 2, gl_VertexIndex & 2);
    gl_Position = vec4(t * vec2(2, 2) + vec2(-1, -1), 0, 1);   // (Vulkan's clip y points down: no flip)
    o_uv = t;
}
