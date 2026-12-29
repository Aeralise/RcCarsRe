/* The material system (native renderer only, RC_NATIVE_RENDER; added 2026-12-28 at the user's request; not in the original
 * game, whose textures are flat colour under baked light maps). Each texture of a 3D model gets a material that
 * says whether it has relief at all, and how much: normal strength, parallax height in metres, roughness,
 * metalness, a procedural detail layer of a surface kind, the deformable ruts, 3D grass and foliage.
 * Sources, the first that names the texture wins:
 *   1. the mods' materials.ini (a mod's top folder; the highest priority mod first): [texture] sections, globs;
 *   2. the built-in curated table for the game's own textures (research\reimpl\material_texture_suggestions.md);
 *   3. a conservative fallback by the texture's surface bits (the ground kinds the car physics knows);
 *   4. nothing: no relief at all (the old texture depth gave every 3D texture one).
 * Override pictures <name>_n / _h / _r (normal, height, roughness) are texdepth.c's. docs\modding\MATERIALS.en.md
 * documents the file format; research\reimpl\material_system.md the design. */
#ifndef MATERIAL_H
#define MATERIAL_H

#include "tex.h"

/* the procedural detail layers (MATDEF.detailKind; the shaders' detail texture array slices) */
enum { MATD_NONE, MATD_GRAVEL, MATD_SAND, MATD_WETSAND, MATD_ASPHALT, MATD_ROCK, MATD_MUD, MATD_CONCRETE, MATD_STRAW,
       MATD_COUNT };

#define MATF_DEPTH 0x01             /* the texture gets a companion (relief) at all */
#define MATF_PARALLAX 0x02          /* parallax occlusion with the depth below */
#define MATF_TYRE 0x04              /* a car's tyre: TyreNormalStrength */
#define MATF_GROUND 0x08            /* a drivable ground (the old D8TD_GROUND) */
#define MATF_WET 0x10               /* a wet surface: darker, glossy */
#define MATF_INVHEIGHT 0x20         /* the height is the inverted luminance (bright joints low) */
#define MATF_FOLIAGE 0x40           /* foliage: coverage-preserving mips, crown light, wind */
#define MATF_COVERAGE 0x80          /* a cut-out (fence, net): coverage-preserving mips only */
#define MATF_HAY 0x100               /* loose straw: the 3D grass lies about, no sway (Grass) */
#define MATF_LAMP 0x200             /* a lamp's glass: a light at each lamp with this texture (LampLights) */
#define MATF_DEFORM 0x400           /* (texdepth.c, on the texture: its deform is above 0) */
#define MATF_LAMPDARK 0x800          /* (with MATF_LAMP) lampLight = 0: the glass shines itself, no light on the level */
#define MATF_LAMPNIGHT 0x8000       /* (with MATF_LAMP) lampDay = 0: the lamp is out by day */
#define MATF_CURATED 0x1000         /* (from the curated table) */
#define MATF_MOD 0x2000             /* (from a mod's materials.ini) */
#define MATF_FALLBACK 0x4000        /* (from the surface-bits fallback) */

typedef struct MATDEF {
    unsigned flags;                 /* MATF_* */
    float normal;                   /* the relief's strength (x NormalStrength); 1 = as the old default */
    float depth;                    /* the parallax height in metres (x ParallaxScale / 0.02) */
    float rough;                    /* the GGX roughness 0 (mirror) .. 1 (matte) */
    float metal;                    /* the metalness 0 .. 1 */
    int detailKind;                 /* MATD_* */
    float detail;                   /* the detail layer's strength 0 .. 1 */
    float detailScale;              /* its repeats per metre */
    float deform;                   /* the ruts' depth in metres (0: the surface takes none) */
    float grass;                    /* 3D grass: clumps per square metre (0: none) */
    float grassHeight;              /* the blades' height in metres */
    float lampRange;                /* LampLights: the lamp's reach in metres (0: the default) */
    float lampCol[3];               /* ... its colour (all 0: warm white; [0] < 0: the texture's at the lamp's faces) */
    float lampGlass[4];             /* ... where the glass is in its picture: u0 v0 u1 v1 (all 0: everywhere) */
    float lampDim;                  /* ... 1 - lampGlow: how much less the glass shines itself (0: fully) */
    float wind;                     /* foliage: the sway's strength (1 normal) */
} MATDEF;

/* the material of a texture by its name and surface bits (TEXTURE.surface); 0 when it has none (no relief) */
int matFind(const char *name, unsigned surface, MATDEF *out);
int matOfTexture(const TEXTURE *t, MATDEF *out);
/* the first base layer's material of a level face (r3dobj faces: the light map layers skipped); 0 none */
struct R3DOBJ;
int matOfFace(const struct R3DOBJ *o, int face, MATDEF *out);
int matOfFaceRuts(const struct R3DOBJ *o, int face, MATDEF *out);
/* (DepthTracks) straw drawn by a mesh of its own over the ground at a point (a wheel's hit is the ground below) */
void matStrawScan(void);
int matStrawOver(const float *p, MATDEF *out);
/* (Foliage) a cut-out texture's mips: each level's alpha scaled so its coverage at alpha 0.5 is level 0's */
void matCoverageMips(unsigned char *const *levels, int width, int height, int mips);
/* the mods' materials.ini read again (the mods' table changed) */
void matReload(void);
/* test aid RCCARSRE_MATSCAN (material.c) */
void matScanLevel(void);
/* the name of a detail kind ("gravel" ..), for the log */
const char *matDetailName(int kind);

#endif
