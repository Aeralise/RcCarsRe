/* The light map tint's leaf arithmetic against the mapped original (src\render\lmtintmath.c):
 *  - the triangle coordinates 0x410480 on random edge pairs (all three planes);
 *  - the whole chain of 0x532ef0 with the caller's contact (mode 0): the original gets a made-up scene (0x148fc48
 *    -> mesh table -> a render object with one lightmapped face, a light map texture with a picture), a contact on
 *    that face and a tint record; it runs 0x455730, 0x4572c0 (layer sort 0x46fa50, 0x410480, csiGetImPixel), the
 *    curve 0x40f120, the easing, 0x451390 and 0x457190. The rebuild's side is lmSample + lmTintTarget + lmTintEase
 *    on the same numbers; the records, the object's colour (+0x2fc), draw flags (+0x14), flags and dirty bits must
 *    match bit for bit (the colour goes to the tree's children). Records with a running timer take the path without a look at the light map.
 * (In this 32-bit build LMTINT, SPLINE and csiPICTURE have the original's layouts. The original's configuration
 * does not exist here: see the note at the patch of 0x404770 below; Video/VIDEO_CharLight and
 * Video/VIDEO_LightMaps count as not set, which both functions take as on.) */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "peload.h"
#include "rc_base.h"
#include "lmtint.h"

static unsigned s_seed = 777001;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return (s_seed >> 8) & 0xffffff;
}

static float fr(float lo, float hi)
{
    return lo + (hi - lo) * (float)rnd() / 16777216.0f;
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %5ld bad  %s\n", name, calls, bad, bad ? "FAIL" : "ok");
    return bad != 0;
}

#define PIC_W 64
#define PIC_H 32

int test_lm(int iters)
{
    typedef void (__cdecl *f_bary)(const float *, const float *, const float *, float *, float *);
    typedef void (__cdecl *f_update)(void *, void *, void *, float);
    f_bary oBary = (f_bary)0x410480;
    f_update oUpdate = (f_update)0x532ef0;
    static unsigned char pixels[PIC_W * PIC_H * 3];
    static unsigned char obj[0x330], kid[2][0x330], inst[0x2a0], scene[0x70], tex[2][0xac];
    static csiPICTURE pic;
    unsigned char cfgSaved[3];
    long calls, bad;
    int i, k, fails = 0, n = iters > 20000 ? 20000 : iters;

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float e0[3], e1[3], d[3], a1 = 0, b1 = 0, a2 = 0, b2 = 0;
        for (k = 0; k < 3; k++)
            e0[k] = fr(-3.0f, 3.0f), e1[k] = fr(-3.0f, 3.0f), d[k] = fr(-3.0f, 3.0f);
        if (i % 3 == 1)                 /* a face in the x / z plane */
            e0[1] = fr(-0.01f, 0.01f), e1[1] = fr(-0.01f, 0.01f);
        if (i % 3 == 2)                 /* nearly upright */
            e0[k = (int)(rnd() % 3)] = 0.0f, e1[k] = 0.0f;
        baryCoords(e0, e1, d, &a1, &b1);
        oBary(e0, e1, d, &a2, &b2);
        calls++;
        if (memcmp(&a1, &a2, 4) || memcmp(&b1, &b2, 4))
            bad++;
    }
    fails += line("baryCoords", calls, bad);

    /* the picture: R8G8B8, random pixels */
    memset(&pic, 0, sizeof(pic));
    csiHeaderApplyFormat(&pic.h, CSI_RGB888);
    pic.h.magic = CSI_MAGIC;
    pic.h.headerSize = 0xa0;
    pic.h.width = PIC_W;
    pic.h.height = PIC_H;
    pic.h.mips = 1;
    pic.mip[0] = pixels;
    for (i = 0; i < (int)sizeof(pixels); i++)
        pixels[i] = (unsigned char)rnd();
    memset(tex, 0, sizeof(tex));
    *(csiPICTURE **)(tex[1] + 0x6c) = &pic;

    /* the configuration read 0x404770 needs the configuration's lists, which do not exist in the mapped image:
     * for this test its entry in the mapped copy (this process's memory only) becomes "xor eax, eax / ret", the
     * answer for a variable that is not there; the bytes are put back afterwards */
    {
        DWORD old;
        VirtualProtect((void *)0x404770, 3, PAGE_EXECUTE_READWRITE, &old);
        memcpy(cfgSaved, (void *)0x404770, 3);
        memcpy((void *)0x404770, "\x33\xc0\xc3", 3);
        FlushInstructionCache(GetCurrentProcess(), (void *)0x404770, 3);
    }

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        float verts[3][3], uvs[3][2], p[3], keys[6 * 5], w0, w1, dt, lm;
        unsigned short idx[3] = {0, 1, 2}, uvIdx[6] = {0, 0, 0, 1, 0, 2};
        unsigned char *texPtr[2];
        int slots[2] = {0, 0x10};
        unsigned char face[0x18], hit[0x3c];
        void *meshes[1], *entry[1];
        LMTINT r1, r2;
        SPLINE spl;
        unsigned c1;
        int nk = 2 + (int)(rnd() % 5), look;
        for (k = 0; k < 3; k++) {
            verts[k][0] = fr(-20.0f, 20.0f), verts[k][1] = fr(-2.0f, 2.0f), verts[k][2] = fr(-20.0f, 20.0f);
            uvs[k][0] = fr(0.05f, 0.95f), uvs[k][1] = fr(0.05f, 0.95f);
        }
        if (i % 4 == 3)                 /* a wall */
            verts[1][0] = verts[0][0] + fr(-0.01f, 0.01f), verts[2][0] = verts[0][0] + fr(-0.01f, 0.01f),
            verts[1][1] = verts[0][1] + 3.0f;
        w0 = fr(0.0f, 1.0f), w1 = fr(0.0f, 1.0f - w0);
        for (k = 0; k < 3; k++)
            p[k] = verts[0][k] * w0 + verts[1][k] * w1 + verts[2][k] * (1.0f - w0 - w1);
        /* the object, its face (BAS1 + LM_1; the light map coordinates are layer 1), the scene, the instance */
        memset(obj, 0, sizeof(obj));
        memset(face, 0, sizeof(face));
        face[0] = 3, face[1] = 2, face[2] = 2;
        texPtr[0] = tex[0], texPtr[1] = tex[1];
        *(void **)(face + 4) = idx;
        *(void **)(face + 8) = texPtr;
        *(void **)(face + 0xc) = uvIdx;
        *(void **)(face + 0x10) = slots;
        *(void **)(obj + 0xf0) = face;
        *(void **)(obj + 0x100) = verts;
        *(void **)(obj + 0x110) = uvs;
        *(int *)(obj + 0x2fc) = (int)0xffffffff;
        /* the tree under it: a child and its child (0x451390 colours the children, not the root) */
        memset(kid, 0, sizeof(kid));
        *(void **)(obj + 0x60) = kid[0];
        *(void **)(kid[0] + 0x64) = kid[0], *(void **)(kid[0] + 0x68) = kid[0];
        *(void **)(kid[0] + 0x60) = kid[1];
        *(void **)(kid[1] + 0x64) = kid[1], *(void **)(kid[1] + 0x68) = kid[1];
        meshes[0] = obj;
        memset(scene, 0, sizeof(scene));
        *(void **)(scene + 8) = meshes;
        ORIG(void *, 0x148fc48) = scene;
        memset(inst, 0, sizeof(inst));
        *(void **)(inst + 0x10) = obj;
        memset(hit, 0, sizeof(hit));
        memcpy(hit + 0xc, p, 12);
        *(unsigned *)(hit + 0x1c) = 4;
        /* the curve: Hermite keys over 0 .. 255, values beyond 0 .. 255 too */
        memset(&spl, 0, sizeof(spl));
        spl.type = 0x311;
        spl.count = nk;
        spl.keySize = 20;
        spl.keys = keys;
        for (k = 0; k < nk; k++) {
            float *key = keys + k * 5;
            *(int *)key = 0;
            key[1] = 255.0f * (float)k / (float)(nk - 1);
            key[2] = fr(-40.0f, 300.0f);
            key[3] = fr(-2.0f, 2.0f);
            key[4] = fr(-2.0f, 2.0f);
        }
        entry[0] = &spl;
        memset(&r1, 0, sizeof(r1));
        r1.target = fr(0.0f, 1.0f);
        r1.cur = fr(0.0f, 1.0f);
        r1.speed = fr(0.2f, 3.0f);
        r1.threshold = i % 6 == 0 ? 0.0f : fr(0.0f, 0.3f);
        r1.period = i % 2 ? -1.0f : 1.0f;
        r1.timer = i % 3 == 0 ? fr(0.5f, 2.0f) : fr(-1.0f, 0.01f);
        r1.curve = i % 5 == 4 ? NULL : (struct SPLENTRY *)entry;
        r1.mode = 0;
        dt = i % 7 == 6 ? 0.0f : fr(0.001f, 0.2f);
        r2 = r1;
        /* the original */
        oUpdate(&r2, inst, hit, dt);
        /* the rebuild: the timer of 0x532f40 .. 0x532f81, then the leaves */
        look = 1;
        if (dt > 0.0f) {
            r1.timer = r1.timer - dt;
            if (r1.timer > 0.0f)
                look = 0;
            else
                r1.timer = r1.period;
        } else
            r1.timer = 0.0f;
        if (look) {
            lm = lmSample(verts, uvs, p, &pic);
            lmTintTarget(&r1, lm, r1.curve ? &spl : NULL);
        }
        c1 = lmTintEase(&r1, dt);
        c1 = 0xff000000u | c1 << 16 | c1 << 8 | c1;
        calls++;
        if (memcmp(&r1, &r2, sizeof(r1)) || *(unsigned *)(kid[0] + 0x2fc) != c1 ||
            *(unsigned *)(kid[1] + 0x2fc) != c1 || *(unsigned *)(kid[0] + 0x14) != 0x100 ||
            *(unsigned *)(kid[1] + 0x14) != 0x100 || *(unsigned *)(obj + 0x2fc) != 0xffffffffu ||
            *(unsigned *)(obj + 0x14) != 0 || *(unsigned *)(obj + 0x10) != 0x20 || *(unsigned *)obj != 0x100) {
            if (bad < 5)
                printf("  lmTint #%d: target %08x / %08x cur %08x / %08x timer %g / %g colour %08x / %08x\n", i,
                       *(unsigned *)&r1.target, *(unsigned *)&r2.target, *(unsigned *)&r1.cur,
                       *(unsigned *)&r2.cur, r1.timer, r2.timer, c1, *(unsigned *)(kid[1] + 0x2fc));
            bad++;
        }
    }
    ORIG(void *, 0x148fc48) = NULL;
    memcpy((void *)0x404770, cfgSaved, 3);
    FlushInstructionCache(GetCurrentProcess(), (void *)0x404770, 3);
    fails += line("lmTint (0x532ef0)", calls, bad);
    return fails;
}
