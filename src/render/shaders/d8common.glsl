// The Vulkan backend's shared shader declarations (GLSL 4.50; new code, not in the original): the same constants as
// the Direct3D 11 backend's HLSL (d8d3d11.c s_shader; the C structs CBSTATE, CBXFORM, D8SHADOWCASCADES, D8WATER,
// CBPLIGHTS, CBPLDRAW in d8be.h / d3d8emu.h), std140 (every member is a 16-byte row, as in the cbuffers).
// Set 0: the constants (dynamic uniform buffers in vkrender.c's ring); set 1: the textures.

layout(set = 0, binding = 0, std140) uniform State {
    vec4 screen; uvec4 colorOp, colorArg1, colorArg2, alphaOp, alphaArg1, alphaArg2, texIndex, hasTex;
    vec4 tfactor; uvec4 alphaTest; uvec4 shadowCtl; vec4 shadowParam; uvec4 texGen, texXform, texCtl;
    vec4 fogColor, fogParam; uvec4 fogCtl, shInst; vec4 shInstP; uvec4 aoCtl; vec4 aoP;
    uvec4 tdCtl; vec4 tdP, tdL, tdQ;    // modern texture depth (ps.frag reads them only with TDEPTH)
    uvec4 emCtl; vec4 emP;              // modern emissive texture (ps.frag reads them only with PLIGHT)
    uvec4 snCtl; vec4 snP, snE;              // modern Snow: the level's surfaces under snow (d8be.h CBSTATE)
};

layout(set = 0, binding = 1, std140, row_major) uniform Xform {
    mat4 world, view, proj;
    vec4 matDiffuse, matAmbient, matEmissive, ambient; uvec4 light, light2;
    vec4 lDiffuse[8], lAmbient[8], lPos[8], lDir[8], lAtt[8], lSpot[8];
    mat4 shadowVP; mat4 texM[4]; mat4 normalWV; vec4 clipPlane;
};

// the shadow cascades (D8SHADOWCASCADES)
layout(set = 0, binding = 2, std140) uniform Shadow { vec4 shCasc[4]; vec4 shCascB[4]; vec4 shMisc; vec4 shEye; vec4 shStat; };
// the water pass (D8WATER)
layout(set = 0, binding = 3, std140) uniform Water { vec4 wEye, wFwd, wScr, wDep, wCol, wPar; };
// the experimental point lights
layout(set = 0, binding = 4, std140) uniform PLights { vec4 plPos[32]; vec4 plCol[32]; vec4 plView; vec4 plDir[32];
    vec4 plShM[8]; vec4 plShL; };  // (2026-12-04) the head lamps' shadows (d8be.h CBPLIGHTS)
layout(set = 0, binding = 5, std140) uniform PLDraw { uvec4 plCtl; vec4 plDraw; vec4 plEmis; vec4 plAmb; };

// Direct3D 8's fog factor of a depth: 1 EXP, 2 EXP2, 3 LINEAR (FOGSTART .. FOGEND)
float fogFactor(uint m, float d)
{
    float f = 1.0, t = d * fogParam.z;
    if (m == 1u) f = exp(-t); else if (m == 2u) f = exp(-t * t);
    else if (m == 3u) f = fogParam.y > fogParam.x ? (fogParam.y - d) / (fogParam.y - fogParam.x) : (d < fogParam.y ? 1.0 : 0.0);
    return clamp(f, 0.0, 1.0);
}
