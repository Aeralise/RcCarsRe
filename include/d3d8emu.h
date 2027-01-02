/* The Direct3D 8 device calls of the game's renderer driver, emulated on Direct3D 11 or Vulkan (new code, not in the
 * original; d3d8emu.c is the backend-neutral front end, d8be.h the backend interface, [Display] Renderer picks one). Render states, texture stage states and texture stages keep their Direct3D 8 numbers and values, so
 * the driver logic (0x45c000 - 0x46d000) is ported unchanged on top; a fixed-function pixel shader evaluates the
 * texture stages. Vertices are the driver's pre-transformed ones (D3DFVF_XYZRHW | DIFFUSE | TEX2, 36 bytes), or
 * vertex buffers of the 3D objects (D3DFVF_XYZ with a normal, a colour and up to 4 texture coordinate sets) drawn with
 * the world / view / projection transforms and the fixed-function lights. */
#ifndef D3D8EMU_H
#define D3D8EMU_H

#include <windows.h>

/* Direct3D 8 render states used by the driver */
enum {
    D8RS_ZENABLE = 7, D8RS_FILLMODE = 8, D8RS_SHADEMODE = 9, D8RS_ZWRITEENABLE = 14, D8RS_ALPHATESTENABLE = 15, D8RS_SRCBLEND = 19,
    D8RS_DESTBLEND = 20, D8RS_CULLMODE = 22, D8RS_ZFUNC = 23, D8RS_ALPHAREF = 24, D8RS_ALPHAFUNC = 25,
    D8RS_DITHERENABLE = 26, D8RS_ALPHABLENDENABLE = 27, D8RS_FOGENABLE = 28, D8RS_SPECULARENABLE = 29,
    D8RS_FOGCOLOR = 34, D8RS_FOGTABLEMODE = 35, D8RS_FOGSTART = 36, D8RS_FOGEND = 37, D8RS_FOGDENSITY = 38,
    D8RS_EDGEANTIALIAS = 40, D8RS_ZBIAS = 47, D8RS_RANGEFOGENABLE = 48, D8RS_TEXTUREFACTOR = 60,
    D8RS_LIGHTING = 137, D8RS_AMBIENT = 139, D8RS_FOGVERTEXMODE = 140,
    D8RS_COLORVERTEX = 141, D8RS_LOCALVIEWER = 142, D8RS_NORMALIZENORMALS = 143, D8RS_DIFFUSEMATERIALSOURCE = 145,
    D8RS_SPECULARMATERIALSOURCE = 146, D8RS_AMBIENTMATERIALSOURCE = 147, D8RS_EMISSIVEMATERIALSOURCE = 148,
    D8RS_MULTISAMPLEANTIALIAS = 161, D8RS_COUNT = 256
};
/* texture stage states */
enum {
    D8TSS_COLOROP = 1, D8TSS_COLORARG1 = 2, D8TSS_COLORARG2 = 3, D8TSS_ALPHAOP = 4, D8TSS_ALPHAARG1 = 5,
    D8TSS_ALPHAARG2 = 6, D8TSS_TEXCOORDINDEX = 11, D8TSS_ADDRESSU = 13, D8TSS_ADDRESSV = 14, D8TSS_MAGFILTER = 16,
    D8TSS_MINFILTER = 17, D8TSS_MIPFILTER = 18, D8TSS_MIPMAPLODBIAS = 19, D8TSS_TEXTURETRANSFORMFLAGS = 24,
    D8TSS_COUNT = 29
};
#define D8_STAGES 4

typedef struct D8VERTEX {           /* D3DFVF_XYZRHW | D3DFVF_DIFFUSE | D3DFVF_TEX2 */
    float x, y, z, rhw;
    unsigned color;                 /* D3DCOLOR 0xAARRGGBB */
    float u0, v0, u1, v1;
} D8VERTEX;

typedef struct D8TEXTURE D8TEXTURE;

enum { D8PT_LINELIST = 2, D8PT_TRIANGLELIST = 4, D8PT_TRIANGLESTRIP = 5, D8PT_TRIANGLEFAN = 6 };

/* the 3D path (hardware transform): transforms, viewport, lights, vertex / index buffers. D8TS_TEXTURE0 + n: the
 * texture matrix of stage n (D3DTS_TEXTURE0 = 16), applied to the stage's coordinates when its
 * TEXTURETRANSFORMFLAGS give a count (the identity until set) */
enum { D8TS_VIEW = 2, D8TS_PROJECTION = 3, D8TS_TEXTURE0 = 16, D8TS_WORLD = 256 };
/* TEXCOORDINDEX high word (D3DTSS_TCI_*): coordinates generated from the camera space normal, position or
 * reflection vector (the 3D path only; the low word keeps the set) */
enum { D8TCI_CAMERASPACENORMAL = 0x10000, D8TCI_CAMERASPACEPOSITION = 0x20000,
       D8TCI_CAMERASPACEREFLECTIONVECTOR = 0x30000 };

typedef struct D8VIEWPORT {         /* D3DVIEWPORT8 */
    unsigned x, y, width, height;
    float minZ, maxZ;
} D8VIEWPORT;

typedef struct D8MATERIAL {         /* D3DMATERIAL8: colours r, g, b, a */
    float diffuse[4], ambient[4], specular[4], emissive[4];
    float power;
} D8MATERIAL;

typedef struct D8LIGHT {            /* D3DLIGHT8 */
    int type;                       /* 1 point, 2 spot, 3 directional */
    float diffuse[4], specular[4], ambient[4];
    float position[3], direction[3];
    float range, falloff, attenuation0, attenuation1, attenuation2, theta, phi;
} D8LIGHT;

typedef struct D8BUFFER D8BUFFER;

int d8Init(HWND hwnd, int width, int height, int vsync);
void d8Term(void);
int d8Width(void);
int d8Height(void);
void d8SetRenderState(unsigned state, unsigned value);
unsigned d8GetRenderState(unsigned state);
unsigned d8GetTextureStageState(unsigned stage, unsigned type);
void d8SetTextureStageState(unsigned stage, unsigned type, unsigned value);
void d8SetTexture(unsigned stage, D8TEXTURE *tex);
/* a texture from B, G, R, A rows (one per mip level, pitch = width * 4) */
D8TEXTURE *d8CreateTexture(int width, int height, int mips, const unsigned char *const *levels);
/* a cube texture (IDirect3DCubeTexture8): six square faces in D3DCUBEMAP_FACES order (+X, -X, +Y, -Y, +Z, -Z),
 * levels[face * mips + level] as for d8CreateTexture; a stage samples it with its 3D coordinates */
D8TEXTURE *d8CreateCubeTexture(int size, int mips, const unsigned char *const *levels);
void d8ReleaseTexture(D8TEXTURE *tex);
void d8Draw(int primitive, const D8VERTEX *v, int count);
/* not in the original (the Godot link, src\modern\lvlexport.c): called for every d8Draw into the back buffer (not
 * the reflections' and other own targets) with stage 0's texture */
extern void (*g_d8DrawHook)(int primitive, const D8VERTEX *v, int count, D8TEXTURE *tex0, D8TEXTURE *tex1);
void d8Clear(int target, int zbuffer, unsigned color, float z);
void d8ClearRect(int target, int zbuffer, unsigned color, float z, int x0, int y0, int x1, int y1);
void d8BeginScene(void);
void d8EndScene(void);
void d8Present(void);
void d8SetVSync(int on);
int d8SaveBackBuffer(const char *path);     /* debug aid: 24-bit BMP */
void d8DumpNextFrame(const char *path);     /* debug aid: the next presented frame to path */
void d8DumpRebase(void);                    /* test aid: RCCARSRE_FRAMEDUMP counts the frames from now on */
const char *d8RendererName(void);           /* the backend in use ("Direct3D 11", "Vulkan") */
unsigned char *d8CopyBackBuffer(int *w, int *h);    /* developer mode: top-down BGRA, malloc'd (free it) */
/* Modern AlphaCutout (RcCarsRe.ini [Modern], not in the original): d8CutoutMark(1): the following draws mark the
 * pixels whose depth they write (stencil 1; the cutout round of the blended objects, which write no depth in the
 * original); d8CutoutIgnore(1): the following draws (the camera pass's sorted screen polygons, decals and
 * particles) do not test against those marked depths: a marked pixel is drawn without the depth test, as the
 * original's depth there holds no blended object. */
void d8CutoutMark(int on);
void d8GhostMode(int mode, float alpha);    /* modern GhostAlpha: 1 depth pre-pass, 2 blended colour, 0 off */
void d8CutoutIgnore(int on);

D8BUFFER *d8CreateBuffer(int bytes, int index);     /* a vertex buffer, or a 16-bit index buffer */
void d8ReleaseBuffer(D8BUFFER *b);
void *d8LockBuffer(D8BUFFER *b, int offset, int bytes);    /* bytes 0: to the end */
void d8UnlockBuffer(D8BUFFER *b);
void d8SetVertexShader(unsigned fvf);       /* the FVF of the stream (D3DFVF_XYZ based) */
void d8SetStreamSource(D8BUFFER *vb, int stride);
void d8SetIndices(D8BUFFER *ib, int baseVertex);
void d8DrawPrimitive(int primitive, int startVertex, int primCount);
void d8DrawIndexedPrimitive(int primitive, int minIndex, int numVertices, int startIndex, int primCount);
void d8SetTransform(int which, const float *m);
void d8GetTransform(int which, float *m);
void d8SetViewport(const D8VIEWPORT *vp);
void d8GetViewport(D8VIEWPORT *vp);
void d8SetMaterial(const D8MATERIAL *m);
void d8SetLight(int index, const D8LIGHT *l);
void d8LightEnable(int index, int on);

/* the modern shadow map (RcCarsRe.ini Shadows=realtime; not in the original): a texture array of up to 4 layers
 * (cascades). Between Begin and End the casters are drawn depth only into the layer chosen by d8ShadowLayer, from
 * the light (row-vector view / projection as D8TS_VIEW / D8TS_PROJECTION); then the draws from buffers made while
 * Receive is on are darkened where the map says so. The light space of the receivers: basis (world -> the light's
 * x, y, z axes in metres, row vectors); each cascade an orthographic square in it. */
typedef struct D8SHADOWCASCADES {   /* the pixel shader's cbuffer Shadow (b2) */
    float casc[4][4];   /* per cascade: the square's centre x, y in light space (m), 1 / its side (1 / m), the
                         * light space z of depth 0 (m) */
    float cascB[4][4];  /* per cascade: the compare's bias (depth units), the filter's radius (uv), the margin a
                         * point must keep from the edge (uv: the radius and a texel), the ShadowSelf normal offset
                         * (m: the radius and a texel) */
    float misc[4];      /* the cascades, 1 / the depth range (1 / m), the blend band inside a cascade's edge (uv),
                         * the limit of the receiver plane's slope dz / dxy */
    float eye[4];       /* the view's eye in light space (m); w 1: the receivers facing away from the light take no
                         * shadow */
    float stat[4];      /* ShadowCasters=all: the level's map's texel (uv; 0: no masking), its bias (m); z 1: the
                         * characters' map is on */
} D8SHADOWCASCADES;
int d8ShadowBegin(int size, int layers, const float *basis);
void d8ShadowLayer(int layer, const float *lightView, const float *lightProj);
void d8ShadowEnd(void);
/* the extra maps, a layer per cascade at half the side (d8ShadowExtraSize, 0: none): 0 the level (ShadowCasters=all:
 * it only masks the dynamic shadows), 1 the characters (taken by every receiver but a character: no character
 * shadows itself). d8ShadowExtraLayer: the following casters go into map k, or (-1) into the dynamic one again */
int d8ShadowExtraSize(int k);
void d8ShadowExtraLayer(int k);
/* the following receivers are characters: they do not take the characters' map */
void d8ShadowCharacter(int on);
void d8ShadowReceive(int on, int lmStage);
/* ShadowSelf (the receivers that are instances: characters, cars): their own depth bias and filter radius in metres
 * (occluders nearer than bias along the light are ignored: no hard self-shadow of their own small parts), the lookup
 * moved off the surface along the vertex normal by the cascade's filter radius and a texel (objects with normals),
 * and with tint the TEXTUREFACTOR's grey is taken as the object's baked light (min(1, ambient / tint), as the light
 * map rule of the level); off: the level's rule */
void d8ShadowInstance(int on, int tint, float bias, float soft);
/* a car under the car light (Direct3D lighting on): a shadow leaves the lit colour's ambient share (per vertex),
 * and its light value counts as baked light (min(1, max(share, ambient / value))) */
void d8ShadowLit(int on, float value);

/* SSAO (RcCarsRe.ini [Graphics] SSAO; not in the original): Begin at a view's camera pass in the frame's target (the
 * opaque draws then leave their weight, Weight, in the frame's alpha), Apply before its blended objects: the
 * occlusion from the depth multiplied into the frame */
void d8SsaoBegin(void);
void d8SsaoSurface(int lightmapped, int dynamic);   /* the following draws' surface (light-mapped, an instance) */
void d8SsaoApply(float radius, float strength);
/* modern tone mapping and bloom ([Graphics] ToneMap / Bloom): the view drawn so far - everything but the HUD - in the
 * view's viewport; called once at the end of a view's camera pass */
void d8PostFx(void);
/* test aid (RCCARSRE_GPUTIME=1): GPU timestamps around a slot's work, the means logged every 120 frames */
enum { D8GT_SSAO, D8GT_SHADOW };
void d8GpuTimer(int slot, int end);
int d8FrameNo(void);                /* the frames presented so far (a test aid: the frame dumps' numbering) */
void d8ShadowParams(float ambient, const D8SHADOWCASCADES *cascades);
int d8ShadowStats(int layer, int *covered, float *minDepth);    /* debug aid: a layer of the map read back */

/* the experimental point lights (RcCarsRe.ini PointLights=1, src\modern\ptlight.c; not in the original). With the
 * option off nothing here is made or bound and the shaders are compiled exactly as without it. The view's lights
 * (at most D8_POINTLIGHTS: world position, range in m; colour x gain x flicker) go to the pixel shader's b4; each
 * draw from buffers then takes the lights of its mask (bit k = light k) with a gain (smaller on light-mapped
 * surfaces) and an emissive colour added (the lamp's own glass), b5. */
#define D8_POINTLIGHTS 32
void d8PointLightsSet(const float (*pos)[4], const float (*col)[4], int n, float wrap);
/* (modern Night, 2026-12-03) the view's lights' spot directions for the next d8PointLightsSet (NULL: all points) */
void d8PointLightsDir(const float (*dir)[4]);
/* (modern Night, 2026-12-04) the head lamps' shadows for the next d8PointLightsSet: n (0 .. 2) world -> clip matrices
 * (row vectors, Direct3D's clip space), their layers from firstLayer in the shadow map, its texel (uv), the depth
 * bias; the lights whose col w is s + 1 take shadow s. Cleared by each d8PointLightsSet */
void d8PointLightsShadow(const float (*m)[16], int n, int firstLayer, float texel, float bias);
/* (modern Night) the view's 3D pass is lit by the night: every draw but the 2D ones out of the pass and the
 * multiplying blends (the light maps' passes) takes rgb as its own light, the point lights adding to it; NULL off.
 * d8NightUnlit(1) .. (0): the draws between keep their colour (the moon, the lamps' glows) */
void d8NightLight(const float *rgb);
void d8NightUnlit(int on);
/* (modern emissive textures) the object drawn next belongs to a braking car: its emissive red texels x gain */
void d8EmitBrake(float gain);
void d8EmitBoost(float on);         /* the drawn car's boost-only emissive texels (alpha 0): 0 .. 1 */
void d8PointLightDraw(unsigned mask, float gain, const float *emissive);
/* (modern, the user's wish 2026-12-03) a texture's emissive companion (a mod's <name>_emit, texdepth.c
 * texEmitUpload): its colour is added to the surfaces drawn with the texture during a night race's lit pass; it goes
 * with the texture (d8ReleaseTexture). tex NULL: emit is released. */
void d8EmitAttach(D8TEXTURE *tex, D8TEXTURE *emit);
int d8PointLightShader(int on);     /* the lit pixel shader on (1) or the plain one (0); 0 if not made */
void d8ShaderRefresh(void);         /* (Lua rc.graphics) the pixel shader for the current Shadows bound again */

/* the modern reflections (RcCarsRe.ini Reflections=realtime / WaterFx, src\modern\reflect.c; not in the original) */
D8TEXTURE *d8CreateRenderCube(int size);            /* a mipmapped cube render target with its own depth */
D8TEXTURE *d8CreateRenderTexture(int width, int height);    /* a 2D render target with its own depth */
/* the following draws go into face `face` (0 .. 5; 0 for a 2D target) of t, cleared to color (0xAARRGGBB) and
 * depth 1, until d8TargetEnd; the pre-transformed 2D path and d8Clear do nothing meanwhile */
int d8TargetBegin(D8TEXTURE *t, int face, unsigned color);
void d8TargetEnd(void);
void d8GenerateMips(D8TEXTURE *t);                  /* a cube target's smaller levels */
void d8FlipWinding(int on);                         /* front faces counter-clockwise (a mirrored picture) */
void d8SetClipPlane(const float *plane);            /* world plane a, b, c, d: keep >= 0; NULL none */
typedef struct D8WATER {            /* the water pass's constants (pswater, cbuffer b3) */
    float eye[4];                   /* the eye (world), the time in seconds */
    float fwd[4];                   /* the camera's direction */
    float screen[4];                /* 1 / the frame's width, 1 / its height, width, height */
    float depth[4];                 /* zn, zf, the shore's fade (m of depth), the path that turns the water opaque (m) */
    float color[4];                 /* the shallow water's tint (rgb), the planar reflection is valid (a) */
    float params[4];                /* F0, the reflection's strength, the ripples, the distortion */
} D8WATER;
int d8WaterCapture(void);           /* the frame's colour and depth now (before the sea is drawn) */
int d8WaterBegin(const D8WATER *p, D8TEXTURE *reflection);
void d8WaterEnd(void);

/* texture depth (RcCarsRe.ini [Surfaces] NormalMaps / DetailTexture / Specular / Parallax, src\modern\texdepth.c;
 * not in the original). With every option off (d8TexDepthEnabled 0) nothing here is made, compiled or bound. A 2D
 * texture may get a companion of the same mip chain (r, g: the tangent space normal's x, y as 0.5 + 0.5 x; b: the
 * height; a: the gloss) and flags; a draw of the 3D path between d8TexDepthSurface(1) and (0) that has such a texture
 * on a stage (the first one) is lit per pixel with it (pixel shader TDEPTH). */
#define D8TD_LIGHTMAP 0x01          /* a light map (no companion: the shader reads its brightness) */
#define D8TD_TYRE 0x02              /* a car's tyre / wheel: TyreNormalStrength */
#define D8TD_GROUND 0x04            /* the ground / the track: parallax allowed */
int d8TexDepthEnabled(void);        /* an option is on (from g_modern; fixed for the run) */
void d8TexDepthAttach(D8TEXTURE *tex, D8TEXTURE *depth, unsigned flags);   /* released with tex */
void d8TexDepthSurface(int on, int instance);
void d8TexDepthLight(const float *toLight);     /* the level's light (world, to the light) */
#ifdef RC_NATIVE_RENDER
/* (native renderer, the material system and the depth effects, [Surfaces] Materials, DetailLayers, DepthTracks,
 * DepthParticles, DepthClouds, Grass, Foliage ...; research\reimpl\material_system.md; not in the original) */
void d8TexMaterial(D8TEXTURE *tex, const float *mat10);    /* the texture's material (d8be.h D8TEXTURE.mat) */
void d8TexLamp(D8TEXTURE *tex, const float *lamp8);        /* (LampLights) a lamp's glass (d8be.h D8TEXTURE.lamp) */
void d8DepthCopy(void);             /* the view's depth as it is now, for the soft particles */
void d8DepthParticle(int kind);     /* the following 2D polygons are lit, soft particles (0: no longer) */
void d8DepthOpaqueDone(void);       /* the view's opaque scene is complete (rend.c rendFlushBlended): the ruts */
/* the ruts (DepthTracks): a piece of a deformable surface's tyre trace (cartrace.c traceQuad) between the points a and
 * b (on the ground, the tyre's middle), their directions to the side, the surface normal, the strength 0 .. 1 at each;
 * way: the length along the strip (m); collected per view and drawn at d8DepthOpaqueDone */
typedef struct D8RUTEND {
    float p[3], side[3], strength, way;
    float half, turn, slip;         /* half the tread's width (m), the tread's turns per metre (signed), 0 .. 1 slipping */
} D8RUTEND;
/* left: the time the piece still has (s) */
void d8RutQuad(const D8RUTEND *a, const D8RUTEND *b, const float *normal, float depth, int kind, int slice, float left);
/* a wheel's way of a frame from a to b, for the shared deformation map (nrdeform.h): the ground's rut depth and kind at
 * each end, the tyre's tread, how long the print lasts (s) */
typedef struct D8RUTSTAMP {
    D8RUTEND a, b;
    float depth[2], left;
    int kind[2], slice;             /* (kind 6, TrackDirt: dirt from the tyre on hard ground; strength: how much, rgb: its colour; 7: a paw in the snow, a to b
                                     * its length, way 0 at its middle) */
    float rgb[3];
} D8RUTSTAMP;
void d8RutStamp(const D8RUTSTAMP *s);
void d8RutClock(float dt);          /* the tracks' time goes on (s) */
void d8RutReset(void);              /* a level begins or ends: no prints */
float d8Wetness(void);              /* ([Graphics] Wetness) the surfaces' wetness now, 0 .. 1 */
#endif

/* modern Snow weather (src\modern\snow.c; not in the original): while the cover is above 0, a draw of the
 * 3D path between d8SnowSurface(1) and (0) (a level mesh's own colour, drv3d.c) turns white where its face looks up */
void d8WeatherDim(float k);         /* (native renderer: the next draws' own light x k, 1 none; ndrv3d.c, a level mesh without a light map) */
void d8SnowCover(float cover);
void d8SnowSurface(int on);         /* 0 off, 1 the ground, 2 the ice (a thin cover), 3 plants (foliage) */

#endif
