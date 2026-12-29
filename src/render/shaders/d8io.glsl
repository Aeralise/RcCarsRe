// The vertex -> fragment interface of the main shaders (HLSL PSIn): tc0 .. tc3 the stages' coordinates; spos the
// position in the shadow map's light axes and the lit car's ambient share; wpos the world position; aux the normal
// in the light axes and the vertex fog factor; wn, wv (the point lights) the world normal and the eye minus the
// world position. The clip plane is gl_ClipDistance[0]. VSOUT is "out" in the vertex shaders, "in" in the fragment.
layout(location = 0) VSOUT vec4 io_col;
layout(location = 1) VSOUT vec4 io_tc0;
layout(location = 2) VSOUT vec4 io_tc1;
layout(location = 3) VSOUT vec4 io_tc2;
layout(location = 4) VSOUT vec4 io_tc3;
layout(location = 5) VSOUT vec4 io_spos;
layout(location = 6) VSOUT vec4 io_wpos;
layout(location = 7) VSOUT vec4 io_aux;
layout(location = 8) VSOUT vec3 io_wn;
layout(location = 9) VSOUT vec3 io_wv;
