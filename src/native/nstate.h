/* the native renderer (RC_NATIVE_RENDER): the Direct3D 8 state numbers the driver's 3D part (0x462a20 - 0x46a8c0) writes, turned
 * into the fields of the native pass (nr.h g_nrPass) they stand for. New code, not in the original: the ported pass
 * procedures keep the original's SetRenderState / SetTextureStageState calls with their numbers and values (so they
 * can be read against the disassembly), and these inline functions put each value straight into its field - there
 * is no state array, no dirty tracking and no shader-constant packing behind them (the state numbers are constants
 * at every call, so each call compiles to one store). Anything not listed is a state the native shaders keep fixed
 * at the value the driver sets (0x45dd70: SHADEMODE Gouraud, no dithering, no specular, NORMALIZENORMALS 0). The alpha
 * test and LOCALVIEWER are only set by the modern features (AlphaCutout, Reflections=realtime). */
#ifndef NSTATE_H
#define NSTATE_H

#include <string.h>
#include "d3d8emu.h"
#include "nr.h"

static __inline void nrTss(unsigned stage, unsigned type, unsigned v)
{
    NRSTAGE *st;
    if (stage >= NR_STAGES)
        return;
    st = &g_nrPass.st[stage];
    switch (type) {
    case D8TSS_COLOROP: st->cop = (unsigned char)v; break;
    case D8TSS_COLORARG1: st->ca1 = (unsigned char)v; break;
    case D8TSS_COLORARG2: st->ca2 = (unsigned char)v; break;
    case D8TSS_ALPHAOP: st->aop = (unsigned char)v; break;
    case D8TSS_ALPHAARG1: st->aa1 = (unsigned char)v; break;
    case D8TSS_ALPHAARG2: st->aa2 = (unsigned char)v; break;
    case D8TSS_TEXCOORDINDEX:       /* the low word the set, the high word D3DTSS_TCI_* (1 normal, 2 position, 3 reflection) */
        st->set = (unsigned char)(v & 7);
        st->gen = (unsigned char)(v >> 16 & 3);
        break;
    case D8TSS_ADDRESSU: st->addrU = (unsigned char)v; break;
    case D8TSS_ADDRESSV: st->addrV = (unsigned char)v; break;
    case D8TSS_MAGFILTER: st->magF = (unsigned char)v; break;
    case D8TSS_MINFILTER: st->minF = (unsigned char)v; break;
    case D8TSS_MIPFILTER: st->mipF = (unsigned char)v; break;
    case D8TSS_MIPMAPLODBIAS: memcpy(&st->lodBias, &v, 4); break;
    case D8TSS_TEXTURETRANSFORMFLAGS: st->xform = (unsigned char)v; break;
    }
}

static __inline unsigned nrTssGet(unsigned stage, unsigned type)
{
    const NRSTAGE *st;
    unsigned v = 0;
    if (stage >= NR_STAGES)
        return 0;
    st = &g_nrPass.st[stage];
    switch (type) {
    case D8TSS_COLOROP: return st->cop;
    case D8TSS_COLORARG1: return st->ca1;
    case D8TSS_COLORARG2: return st->ca2;
    case D8TSS_ALPHAOP: return st->aop;
    case D8TSS_ALPHAARG1: return st->aa1;
    case D8TSS_ALPHAARG2: return st->aa2;
    case D8TSS_TEXCOORDINDEX: return st->set | (unsigned)st->gen << 16;
    case D8TSS_ADDRESSU: return st->addrU;
    case D8TSS_ADDRESSV: return st->addrV;
    case D8TSS_MAGFILTER: return st->magF;
    case D8TSS_MINFILTER: return st->minF;
    case D8TSS_MIPFILTER: return st->mipF;
    case D8TSS_MIPMAPLODBIAS: memcpy(&v, &st->lodBias, 4); return v;
    case D8TSS_TEXTURETRANSFORMFLAGS: return st->xform;
    }
    return 0;
}

static __inline void nrRs(unsigned state, unsigned v)
{
    NRPASS *p = &g_nrPass;
    switch (state) {
    case D8RS_ZWRITEENABLE: p->zWrite = (unsigned char)(v != 0); break;
    case D8RS_ZFUNC: p->zFunc = (unsigned char)v; break;
    case D8RS_SRCBLEND: p->srcBlend = (unsigned char)v; break;
    case D8RS_DESTBLEND: p->dstBlend = (unsigned char)v; break;
    case D8RS_ALPHABLENDENABLE: p->blendOn = (unsigned char)(v != 0); break;
    case D8RS_CULLMODE: p->cull = (unsigned char)v; break;
    case D8RS_FILLMODE: p->fill = (unsigned char)v; break;
    case D8RS_ZBIAS: p->zBias = (unsigned char)(v > 16 ? 16 : v); break;
    case D8RS_FOGENABLE: p->fogOn = (unsigned char)(v != 0); break;
    case D8RS_FOGCOLOR: p->fogColor = v; break;
    case D8RS_FOGTABLEMODE: p->fogMode = (unsigned char)(v <= 3 ? v : 0); break;
    case D8RS_FOGSTART: memcpy(&p->fogStart, &v, 4); break;
    case D8RS_FOGEND: memcpy(&p->fogEnd, &v, 4); break;
    case D8RS_FOGDENSITY: memcpy(&p->fogDensity, &v, 4); break;
    case D8RS_TEXTUREFACTOR: p->tfactor = v; break;
    case D8RS_LIGHTING: p->lighting = (unsigned char)(v != 0); break;
    case D8RS_AMBIENT: nrAmbient(v); break;
    case D8RS_LOCALVIEWER: p->localViewer = (unsigned char)(v != 0); break;     /* (modern: the realtime cube) */
    case D8RS_ALPHATESTENABLE: p->alphaOn = (unsigned char)(v != 0); break;    /* (modern: AlphaCutout) */
    case D8RS_ALPHAFUNC: p->alphaFunc = (unsigned char)(v <= 8 ? v : 8); break;
    case D8RS_ALPHAREF: p->alphaRef = (unsigned char)v; break;
    }
}

static __inline unsigned nrRsGet(unsigned state)
{
    const NRPASS *p = &g_nrPass;
    unsigned v = 0;
    switch (state) {
    case D8RS_ZENABLE: return 1;
    case D8RS_ZWRITEENABLE: return p->zWrite;
    case D8RS_ZFUNC: return p->zFunc;
    case D8RS_SRCBLEND: return p->srcBlend;
    case D8RS_DESTBLEND: return p->dstBlend;
    case D8RS_ALPHABLENDENABLE: return p->blendOn;
    case D8RS_CULLMODE: return p->cull;
    case D8RS_FILLMODE: return p->fill;
    case D8RS_ZBIAS: return p->zBias;
    case D8RS_FOGENABLE: return p->fogOn;
    case D8RS_FOGCOLOR: return p->fogColor;
    case D8RS_FOGTABLEMODE: return p->fogMode;
    case D8RS_FOGSTART: memcpy(&v, &p->fogStart, 4); return v;
    case D8RS_FOGEND: memcpy(&v, &p->fogEnd, 4); return v;
    case D8RS_FOGDENSITY: memcpy(&v, &p->fogDensity, 4); return v;
    case D8RS_TEXTUREFACTOR: return p->tfactor;
    case D8RS_LIGHTING: return p->lighting;
    case D8RS_SHADEMODE: return 2;
    case D8RS_LOCALVIEWER: return p->localViewer;
    case D8RS_ALPHATESTENABLE: return p->alphaOn;
    case D8RS_ALPHAFUNC: return p->alphaFunc;
    case D8RS_ALPHAREF: return p->alphaRef;
    }
    return 0;
}

#endif
