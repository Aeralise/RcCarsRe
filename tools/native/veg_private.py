r"""veg's private build sources (the vegetation agent, 2026-12-28): copies of the shared files with veg's hook lines,
written to out\veg_src\ (never back into src\). Used only until the hooks are in the shared files.
    python tools\native\veg_private.py"""
import os, re, sys

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
OUT = ROOT if '--apply' in sys.argv else os.path.join(ROOT, 'out', 'veg_src')   # (--apply: into src itself)


def rd(rel):
    return open(os.path.join(ROOT, rel), encoding='latin-1').read()


def wr(rel, text):
    p = os.path.join(OUT, rel)
    os.makedirs(os.path.dirname(p), exist_ok=True)
    open(p, 'w', encoding='latin-1', newline='').write(text)


def sub1(text, old, new, name):
    if old not in text:
        sys.exit('veg_private: marker not found in %s: %r' % (name, old[:60]))
    return text.replace(old, new, 1)


nl = '\r\n' if '\r\n' in rd('src/native/ndrv.c') else '\n'

# ndrv.c
t = rd('src/native/ndrv.c')
if 'nvegTexUpload' not in t:
    t = sub1(t, '#include "texdepth.h"', '#include "texdepth.h"' + nl + '#include "nveg.h"', 'ndrv.c')
    t = sub1(t, '            texEmitUpload(t, nrD8Of(d->hw));',
             '            texEmitUpload(t, nrD8Of(d->hw));' + nl +
             '        if (ok)                     /* (modern Grass: the colours of the grass textures, light maps) */' + nl +
             '            nvegTexUpload(t, (const unsigned char *const *)levels, (int)p->h.width, (int)p->h.height, mips);',
             'ndrv.c')
    t = sub1(t, '        d->hw = nrTexCreate((int)p->h.width',
             '        nvegFoliageMips(t, levels, (int)p->h.width, (int)p->h.height, mips);   /* (modern Foliage) */' + nl +
             '        d->hw = nrTexCreate((int)p->h.width', 'ndrv.c')
    t = sub1(t, '    t->state &= ~0x4000000u;' + nl + '    nrTexRelease(d->hw);',
             '    t->state &= ~0x4000000u;' + nl + '    nvegTexRelease(t);               /* (modern Grass) */' + nl +
             '    nrTexRelease(d->hw);', 'ndrv.c')
wr('src/native/ndrv.c', t)

# gmscene.c
t = rd('src/core/gmscene.c')
if 'nvegView' not in t:
    t = sub1(t, '#include "menu3d.h"', '#include "menu3d.h"' + nl + '#ifdef RC_NATIVE_RENDER' + nl +
             '#include "nveg.h"' + nl + '#endif', 'gmscene.c')
    t = sub1(t, '    rhwSetOptions(0x1000000, 0);' + nl + '    rendFlushBlended();',
             '    rhwSetOptions(0x1000000, 0);' + nl + '#ifdef RC_NATIVE_RENDER' + nl +
             '    nvegView(cam, index);           /* (native renderer, [Graphics] Grass: the view\'s 3D grass, nveg.c) */' + nl +
             '#endif' + nl + '    rendFlushBlended();', 'gmscene.c')
wr('src/core/gmscene.c', t)

# nrd3d11.c
t = rd('src/native/nrd3d11.c')
if 'nrVegEnv' not in t:
    t = sub1(t, '#include "weather.h"', '#include "weather.h"' + nl + '#include "nveg.h"', 'nrd3d11.c')
    acc = ('/* (veg: [Graphics] Grass / Foliage, nveg.c; not in the original) the device and the view\'s dynamic shadow map for' + nl +
           ' * the vegetation\'s own pass, the 2D batch drawn first; nrVegDone after it: everything is bound again */' + nl +
           'int nrVegEnv(NRVEGENV *e)' + nl + '{' + nl +
           '    if (!s_dev || !s_ctx)' + nl + '        return 0;' + nl +
           '    flush2D();' + nl +
           '    e->dev = (struct ID3D11Device *)s_dev;' + nl +
           '    e->ctx = (struct ID3D11DeviceContext *)s_ctx;' + nl +
           '    e->shadow = s_shArrayCmp ? (struct ID3D11ShaderResourceView *)s_shSrv : NULL;' + nl +
           '    e->samples = s_samples;' + nl +
           '    return 1;' + nl + '}' + nl + nl +
           'void nrVegDone(void)' + nl + '{' + nl + '    afterPass();' + nl + '}' + nl + nl)
    t = t.rstrip('\r\n') + nl + nl + acc.rstrip('\r\n') + nl
if 'PF_FOL' not in t:
    t = sub1(t, '#include "nveg.h"', '#include "nveg.h"' + nl + '#include "nveghlsl.h"', 'nrd3d11.c')
    t = sub1(t, '       PF_MAT = 0x100, PF_PART = 0x200 };',
             '       PF_MAT = 0x100, PF_PART = 0x200 };' + nl +
             '#define PF_FOL 0x400                    /* (veg, [Graphics] Foliage: nveghlsl.h s_vegFolPs*) */', 'nrd3d11.c')
    old = ('        sb(b, "PSIn vsmain(VSIn i) {\\n  PSIn o; float4 wp = mul(float4(i.pos, 1), world);\\n"' + nl +
           '              "  precise float4 cp')
    new = ('        if (k->dfx & 2)             /* (veg, Foliage: the sway by height, nveghlsl.h) */' + nl +
           '            sbs(b, s_vegFolLib);' + nl +
           '        sbs(b, (k->dfx & 2) ? "PSIn vsmain(VSIn i) {\\n  PSIn o; float4 wp = vegFolWind(mul(float4(i.pos, 1), world));\\n"' + nl +
           '                            : "PSIn vsmain(VSIn i) {\\n  PSIn o; float4 wp = mul(float4(i.pos, 1), world);\\n");' + nl +
           '        sb(b, "  precise float4 cp')
    t = sub1(t, old, new, 'nrd3d11.c')
    old = '    sbs(b, "float4 psmain(PSIn i) : SV_Target {\\n  float4 d = i.col, cur = i.col, tf = tfactor; float aoW = 1;\\n");'
    new = ('    if (k->fx & PF_FOL)             /* (veg, Foliage) */' + nl + '        sbs(b, s_vegFolLib);' + nl +
           '    if ((k->fx & PF_FOL) && k->at && s_samples > 1)   /* (... alpha to coverage) */' + nl +
           '        sbs(b, "float4 psmain(PSIn i, out uint cov : SV_Coverage) : SV_Target {\\n  cov = 0xffffffffu;\\n"' + nl +
           '               "  float4 d = i.col, cur = i.col, tf = tfactor; float aoW = 1;\\n");' + nl +
           '    else' + nl + '    ' + old)
    t = sub1(t, old, new, 'nrd3d11.c')
    old = '        sbs(b, (k->fx & PF_MAT) ? s_mtPost : s_fxTdPost);' + nl
    new = old + ('    if (k->fx & PF_FOL) {           /* (veg, Foliage: the crown\'s light, the crisp alpha) */' + nl +
                 '        sbs(b, s_vegFolPs1);' + nl +
                 '        sbs(b, (k->fx & (PF_SH | PF_TD)) ? "shLit" : "1");' + nl +
                 '        sbs(b, s_vegFolPs2);' + nl +
                 '        sbs(b, k->at && s_samples > 1 ? s_vegFolCov : s_vegFolSmooth);' + nl + '    }' + nl)
    t = sub1(t, old, new, 'nrd3d11.c')
    old = '    if (fx & (PF_SH | PF_PL | PF_EM | PF_TD | PF_SN))' + nl + '        fx |= PF_FULL;'
    new = ('    {   /* (veg, Foliage: a draw of a foliage object with a foliage texture, nveg.c) */' + nl +
           '        int s;' + nl +
           '        for (s = 0; fvf && s < NR_STAGES && p->st[s].cop != NRTOP_DISABLE; s++)' + nl +
           '            if (p->tex[s] && nvegFoliageFx(&p->tex[s]->b)) {' + nl +
           '                fx |= PF_FOL | PF_FULL;' + nl +
           '                nvegFoliageBind((struct ID3D11Device *)s_dev, (struct ID3D11DeviceContext *)s_ctx, s_samples,' + nl +
           '                                &p->tex[s]->b);' + nl +
           '                break;' + nl + '            }' + nl + '    }' + nl + old)
    t = sub1(t, old, new, 'nrd3d11.c')
    old = '    vk.dfx = (unsigned char)(!fvf && (fx & PF_PART) ? 1 : 0);' + nl
    t = sub1(t, old, old + '    if (fx & PF_FOL)                /* (veg, Foliage: the sway) */' + nl +
             '        vk.dfx |= 2;' + nl, 'nrd3d11.c')
wr('src/native/nrd3d11.c', t)

# ndrv3d.c
t = rd('src/native/ndrv3d.c')
if 'nvegFoliageObject' not in t:
    t = sub1(t, '#include "nstate.h"', '#include "nstate.h"' + nl + '#include "nveg.h"', 'ndrv3d.c')
    old = ('    drvSetZWrite(!(o->draw & 1) || (o->draw & 0x40));' + nl + '    nrWorld(o->world);' + nl +
           '    s_worldIdent = 0;' + nl)
    t = sub1(t, old, old + '    nvegFoliageObject(o);           /* (veg, [Graphics] Foliage: its crown, nveg.c) */' + nl,
             'ndrv3d.c')
wr('src/native/ndrv3d.c', t)
print('veg_private: written to', OUT)
