import sys

src = r'D:/Games/RcCars/_re/rebuild/src/render/drv3d.c'
dst = r'D:/Games/RcCars/_re/rebuild/src/native/ndrv3d.c'
s = open(src, encoding='utf-8').read()


def rep(old, new, count=1):
    global s
    n = s.count(old)
    if n != count:
        sys.exit('expected %d, found %d: %r' % (count, n, old[:80]))
    s = s.replace(old, new)


def cut(start, end, new):
    """replace s[start marker .. end marker) by new"""
    global s
    a = s.index(start)
    b = s.index(end, a)
    s = s[:a] + new + s[b:]


# ---- header and includes ----
a = s.index('#include <math.h>')
s = '''/* native renderer (RC_NATIVE_RENDER): the renderer driver's 3D part (0x462a20 - 0x46a8c0) on the native renderer (nr.h)
 * instead of the Direct3D 8 emulation. The logic is src\\render\\drv3d.c's - the camera pass (0x462a20 / 0x462f00 /
 * 0x462f80), the vertex kinds (0x467690 / 0x468bb0), the shader selection (0x463360) and every pass procedure
 * (0x463e70, 0x464e50, 0x465aa0, 0x465910, 0x464980, 0x464620, 0x464440, 0x465270, 0x50ce70) with their fog handling,
 * the projected light / shadow polygons (0x466350, 0x463c50), the dirt layer (0x4670e0), the detail pass (0x466ae0 /
 * 0x466cf0 / 0x466d80) and the hardware light (0x460be0 / 0x460dc0 / 0x460e30) - with the device calls replaced:
 * - SetRenderState / SetTextureStageState keep the original's numbers and values and go straight into the pass's
 *   fields (nstate.h); a draw takes the pass as it is (nrDrawMesh);
 * - an object's vertex buffer is a static mesh: its vertices as drv3d.c fills them (the fill procedures 0x468e20 ..
 *   0x46a8c0), the fans of the faces (0x4636b0 draws one per face) turned into one triangle index list, so a shader
 *   entry's packets are one indexed draw per pass instead of one draw per face;
 * - the transforms, the viewport and the lights go to the native renderer's constants.
 * The modern features (not in the original) stay as drv3d.c has them - the realtime shadow's casters and receivers,
 * Reflections=realtime's cube, WaterFx, SSAO, PointLights / the Night weather's lamps and emissive textures, texture
 * depth, Snow, AlphaCutout - and their d8* calls go to the native renderer through nd8compat.c. */
''' + s[a:]

rep('#include "vr.h"\n#include "snow.h"\n', '#include "vr.h"\n#include "snow.h"\n#include "nr.h"\n#include "nstate.h"\n')

# ---- the object's buffers ----
rep('    D8BUFFER *vb;                   /* +0x10 */\n',
    '    NRMESH *vb;                     /* +0x10 (the vertex buffer; here with its index list) */\n')
rep('    int *start, *count;             /* +0xf8, +0x1c0 per packet: first vertex, vertices */\n',
    '    int *start, *count;             /* +0xf8, +0x1c0 per packet: first vertex, vertices */\n'
    '    int *istart, *icount;           /* (native) per packet: its first index, its indices */\n')

# ---- the camera pass ----
rep('''    float eye[3], at[3], up[3], dir[3], view[16], proj[16];
    D8VIEWPORT vp;
    unsigned tf;''', '''    float eye[3], at[3], up[3], dir[3], view[16], proj[16];
    unsigned tf;''')
rep('''    d8SetTransform(D8TS_VIEW, view);
    d8SetTransform(D8TS_PROJECTION, proj);
    memcpy(cam->proj, proj, sizeof(proj));
    vp.x = (unsigned)ftol(cam->vpX);
    vp.y = (unsigned)ftol(cam->vpY);
    vp.width = (unsigned)ftol(cam->vpW);
    vp.height = (unsigned)ftol(cam->vpH);
    vp.minZ = 0.0f;
    vp.maxZ = 1.0f;
    d8SetViewport(&vp);''', '''    nrCamera(view, proj);
    memcpy(cam->proj, proj, sizeof(proj));
    nrViewport(ftol(cam->vpX), ftol(cam->vpY), ftol(cam->vpW), ftol(cam->vpH));''')
rep('''static void camEnd(void)
{
    D8VIEWPORT vp = {0, 0, 0, 0, 0.0f, 1.0f};
    s_cam = NULL;
    vp.width = (unsigned)d8Width();
    vp.height = (unsigned)d8Height();
    d8SetViewport(&vp);''', '''static void camEnd(void)
{
    s_cam = NULL;
    nrViewport(0, 0, nrWidth(), nrHeight());''')
rep('''static void camEnd2(void)
{
    D8VIEWPORT vp = {0, 0, 0, 0, 0.0f, 1.0f};
    vp.width = (unsigned)d8Width();
    vp.height = (unsigned)d8Height();
    d8SetViewport(&vp);''', '''static void camEnd2(void)
{
    nrViewport(0, 0, nrWidth(), nrHeight());''')

# ---- objUpdate ----
rep('''    d8ReleaseBuffer(h->vb);
    memFree(h->start);
    memFree(h->count);''', '''    nrMeshRelease(h->vb);
    memFree(h->start);
    memFree(h->count);
    memFree(h->istart);
    memFree(h->icount);''')
rep('''static int objUpdate(R3DOBJ *o, unsigned what)
{
    OBJHW *h = (OBJHW *)o->hw;
    int env = 0, corners = 0, i, kindNo, total = 0;
    unsigned char *dst;''', '''static int objUpdate(R3DOBJ *o, unsigned what)
{
    OBJHW *h = (OBJHW *)o->hw;
    int env = 0, corners = 0, tris = 0, i, kindNo, total = 0, itotal = 0;
    unsigned char *dst;
    unsigned *idx;''')
rep('''    for (i = 0; i < o->nFaces; i++)
        corners += o->faces[i].n;''', '''    for (i = 0; i < o->nFaces; i++) {
        corners += o->faces[i].n;
        if (o->faces[i].n >= 3)
            tris += o->faces[i].n - 2;
    }''')
rep('''        h->count = (int *)memCalloc((size_t)o->nPackets + 1, sizeof(int));
        if (h->kind->fvf != 0xffffffffu)
            h->vb = d8CreateBuffer(corners * h->kind->stride, 0);
        if (!h->start || !h->count || (h->kind->fvf != 0xffffffffu && !h->vb)) {''', '''        h->count = (int *)memCalloc((size_t)o->nPackets + 1, sizeof(int));
        h->istart = (int *)memCalloc((size_t)o->nPackets + 1, sizeof(int));
        h->icount = (int *)memCalloc((size_t)o->nPackets + 1, sizeof(int));
        if (h->kind->fvf != 0xffffffffu)
            h->vb = nrMeshCreate(h->kind->fvf, h->kind->stride, corners, tris > 0 ? tris * 3 : 3);
        if (!h->start || !h->count || !h->istart || !h->icount || (h->kind->fvf != 0xffffffffu && !h->vb)) {''')
rep('''    dst = (unsigned char *)d8LockBuffer(h->vb, 0, 0);
    if (!dst)
        return 0;
    for (i = 0; i < o->nPackets; i++) {
        const R3DPACKET *p = &o->packets[i];
        int f, first = packetFace(o, p);
        h->start[i] = total;
        for (f = first; first >= 0 && f < first + p->count && f < o->nFaces; f++)
            total += fillFace(o, f, h->kind, dst + total * h->kind->stride);
        h->count[i] = total - h->start[i];
    }
    d8UnlockBuffer(h->vb);
    return 1;''', '''    dst = (unsigned char *)nrMeshVertices(h->vb);
    idx = nrMeshIndices(h->vb);
    if (!dst || !idx)
        return 0;
    for (i = 0; i < o->nPackets; i++) {
        const R3DPACKET *p = &o->packets[i];
        int f, first = packetFace(o, p);
        h->start[i] = total;
        h->istart[i] = itotal;
        for (f = first; first >= 0 && f < first + p->count && f < o->nFaces; f++) {
            int n = fillFace(o, f, h->kind, dst + total * h->kind->stride), k;
            /* (native) the face's fan as triangles (0, k, k + 1): the order of a Direct3D triangle fan */
            for (k = 1; k + 1 < n; k++) {
                idx[itotal++] = (unsigned)total;
                idx[itotal++] = (unsigned)(total + k);
                idx[itotal++] = (unsigned)(total + k + 1);
            }
            total += n;
        }
        h->count[i] = total - h->start[i];
        h->icount[i] = itotal - h->istart[i];
    }
    nrMeshCommit(h->vb);
    return 1;''')

# ---- the state calls ----
rep('#define TSS d8SetTextureStageState\n',
    '')

# ---- drawing a packet / an entry ----
cut('/* a packet of the entry: one triangle list, or a fan per face */\n',
    '/* ---- the projected light / shadow polygons',
    '''/* @ 0x4636b0  the draw of a shader entry (material +0x0c): its packets - one triangle list, or a fan per face, in
 * the original; here their indices are one list (objUpdate), and the entry's packets follow each other in it, so
 * the entry is one indexed draw */
static void drawEntry(const R3DOBJ *o, const OBJHW *h, const R3DSHADER *sh)
{
    int first = sh->start, last = sh->start + sh->count;
    (void)o;
    if (first < 0)
        first = 0;
    if (last > h->nPackets)
        last = h->nPackets;
    if (first >= last)
        return;
    nrDrawMesh(h->vb, h->istart[first], h->istart[last - 1] + h->icount[last - 1] - h->istart[first]);
}

''')

# ---- the dynamic polygon buffer ----
cut('static D8BUFFER *s_dynVb;', 'static void drawDynPoly(int n, const DYNVERT *v)\n',
    '''static int s_dynPolys;              /* 0xe32ad0 the polygons counted */

/* @ 0x463c50  n vertices as one triangle fan through the dynamic buffer: z bias 4, stream and FVF 0x442, the draw, z
 * bias 0 (native: the renderer's own ring of vertices drawn once, nrDrawUser) */
''')
cut('static void drawDynPoly(int n, const DYNVERT *v)\n{', '/* @ 0x466350',
    '''static void drawDynPoly(int n, const DYNVERT *v)
{
    if (g_drvZBias != 4) {
        d8SetRenderState(D8RS_ZBIAS, 4);
        g_drvZBias = 4;
    }
    nrWorld(s_ident);
    nrDrawUser(0x442, (int)sizeof(DYNVERT), NRPT_TRIANGLEFAN, v, n);
    if (g_drvZBias != 0) {
        d8SetRenderState(D8RS_ZBIAS, 0);
        g_drvZBias = 0;
    }
}

''')

# ---- the casters and objDraw: drv3d.c's, the stream / FVF calls gone (the mesh has them) ----
rep('''    g_drvShadowCastN++;
    d8SetStreamSource(h->vb, h->kind->stride);
    d8SetVertexShader(h->kind->fvf);
    d8SetTransform(D8TS_WORLD, o->world);''', '''    g_drvShadowCastN++;
    nrWorld(o->world);''')
rep('''        drawEntry(o, h, sh);
    }
    d8SetTransform(D8TS_WORLD, s_ident);
}''', '''        drawEntry(o, h, sh);
    }
    nrWorld(s_ident);
}''')
rep('''    drvSetZWrite(!(o->draw & 1) || (o->draw & 0x40));
    d8SetStreamSource(h->vb, h->kind->stride);
    d8SetVertexShader(h->kind->fvf);
    d8SetTransform(D8TS_WORLD, o->world);
    s_worldIdent = 0;
    d8EmitBrake(''', '''    drvSetZWrite(!(o->draw & 1) || (o->draw & 0x40));
    nrWorld(o->world);
    s_worldIdent = 0;
    d8EmitBrake(''')
rep('''    d8SetTransform(D8TS_WORLD, s_ident);    /* 0x4639c0(0x100, NULL) */''',
    '''    nrWorld(s_ident);               /* 0x4639c0(0x100, NULL) */''')

# ---- dirt / detail ----
rep('''    drvSetZWrite(!(o->draw & 1) || (o->draw & 0x40));
    d8SetStreamSource(h->vb, h->kind->stride);
    d8SetVertexShader(h->kind->fvf);
    d8SetTransform(D8TS_WORLD, o->world);
    s_worldIdent = 0;
    if (g_drvZBias != 0) {''', '''    drvSetZWrite(!(o->draw & 1) || (o->draw & 0x40));
    nrWorld(o->world);
    s_worldIdent = 0;
    if (g_drvZBias != 0) {''')
rep('    d8SetTransform(D8TS_TEXTURE0 + 1, s_ident);     /* 0x467366: SetTransform(D3DTS_TEXTURE1, 0x5619e8) */',
    '    nrTexMatrix(1, s_ident);        /* 0x467366: SetTransform(D3DTS_TEXTURE1, 0x5619e8) */')
rep('''        s_texIdent0 = 1;
        d8SetTransform(D8TS_TEXTURE0, s_ident);''', '''        s_texIdent0 = 1;
        nrTexMatrix(0, s_ident);''')
rep('''    drvSetZWrite(0);
    d8SetStreamSource(h->vb, h->kind->stride);
    d8SetVertexShader(h->kind->fvf);
    d8SetTransform(D8TS_WORLD, o->world);   /* (0xe2b158 set: the matrix copied and set; clear: likewise) */''',
    '''    drvSetZWrite(0);
    nrWorld(o->world);              /* (0xe2b158 set: the matrix copied and set; clear: likewise) */''')
rep('        d8SetTransform(D8TS_TEXTURE0, mt);', '        nrTexMatrix(0, mt);')

# ---- lights ----
rep('''static void materialInit(void)
{
    D8MATERIAL m;
    int i;
    memset(&m, 0, sizeof(m));
    for (i = 0; i < 3; i++)
        m.diffuse[i] = m.ambient[i] = m.specular[i] = 1.0f;
    d8SetMaterial(&m);
    s_materialSet = 1;
}''', '''static void materialInit(void)
{
    s_materialSet = 1;              /* (native: the renderer's lighting constants hold this material) */
}''')
rep('    d8SetLight(index, l);', '    nrLight(index, l->type, l->diffuse, l->ambient, l->direction);')
rep('        d8LightEnable(index, on);', '        nrLightEnable(index, on);')
rep('''    if (s_dynVb) {                  /* (rebuild only: the dynamic polygon buffer of the last device, 0x461470) */
        d8ReleaseBuffer(s_dynVb);
        s_dynVb = NULL;
        s_dynPos = DYN_VERTS;
    }
''', '')

s = s.replace('#include "nstate.h"\n', '#include "nstate.h"\n\n/* the original\'s SetTextureStageState / SetRenderState calls, straight into the pass (nstate.h) */\n#define TSS nrTss\n#define d8SetRenderState nrRs\n#define d8GetRenderState nrRsGet\n#define d8GetTextureStageState nrTssGet\n', 1)
open(dst, 'w', encoding='utf-8', newline='\n').write(s)
print('ok', len(s))
