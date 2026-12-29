/* The game's sound address 'GSND' (0x4838c0, made by game event 0xb): its GMP_INIT_APP applies the sound settings
 * (0x4836e0: Use_Sound, SoundQuality, SoundVolume for the effects, then the music's, 0x486480); GMP_INIT_MAP makes
 * the map's sound channels (0x483280), GMP_TERM_MAP silences every channel and frees them (0x4944a0, 0x4832b0),
 * GMP_INIT applies the sound and channel tables (0x483fa0), 0x83 pauses the effects (0x4944d0) and 0x8a is the
 * frame's update with the views' cameras as the listeners (0x483a80 -> 0x4942b0).
 *
 * The map's sounds (0x483310): every SNCH of the level's model. One whose parent is an EVOL (or that has none)
 * is an ambience channel and starts its sound 0 when the map is made; it then lives on the channel layer's clock
 * and is heard only while the listener is within its maximum distance (0x494ac0: a sphere EVOL makes a point at
 * its centre with the radius as the maximum distance, a prism EVOL a volume whose distance is 0 inside), with
 * the software attenuation and pan (0x494ce0). There is no other start / stop rule. Any other SNCH is the map's
 * ground noise channel. The shipped levels: every level has `ground_noise\ground_noise_snd` (2D; noise1 .. 4);
 * country_4 has `transformator` under the sphere EVOLs transformator1 / 2 (radius 6), urban_1 one (radius 8),
 * urban_2 `transformator` (radius 6) and `radar` (radius 10, sound `objects`); the beach levels have no ambience
 * channel of this kind (their water sounds are the stream objects' `water` / `water_fall` channels, 0x523160).
 *
 * The object channels (0x483b00, the scene's hook 0x710f24): a prototype keeps copies of its model's SNCH objects
 * (0x483830 / 0x483c20, by the SNCH's id 0 .. 3); every instance gets a channel of each (0x483c90) in its + 0x84,
 * destroyed with the instance (0x483cf0); the classes move them with their instance (0x483860).
 *
 * Interim: the per-sound extra data of an object channel (0x483dd0: the SOND's string list 0x44e8 hashed by
 * 0x43e100 and the number list of its string 0x40e9, sound entry + 0x24 .. + 0x30) is not read (src\mod drops
 * those chunks; no reader of the entry's fields was found in the sound layer); the finished buffers' collection
 * 0x496290 and the "FreeSnd" debug line of 0x8a are left out. */
#include <windows.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "gmp.h"
#include "gmload.h"
#include "gmview.h"
#include "music.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "snd.h"
#ifdef RC_NATIVE_RENDER
#include "menu3d.h"
#endif

const float *sceneVrHead(void);     /* src\core\gmscene.c (VR: the head) */

void mtxGetPos(const float *m, float *out);     /* 0x40cbb0 */

static SNDCHAN *s_mapChan[16];      /* 0x148230c the map's channels */
static int s_nMapChan;              /* 0x148234c */
static int s_groundNoise = -1;      /* 0x566dc0 the ground noise channel's index, -1 */
static int s_nObjChan;              /* rebuild only (the log): the instances' channels alive */
static int s_mapHeard[16];          /* rebuild only (the log): the channel had a buffer at the last frame, -1 */

/* the menus' and the race's music style */
int soundStyle(void)
{
    int style = -1;
    cfgGetInt("Sound", "Snd_Style", &style);
    return style;
}

/* @ 0x4836e0  the effects' settings (Use_Sound, SoundVolume; SoundQuality's file classes and reloading every sound
 * are not rebuilt), then the music's */
int soundSettings(void)
{
    sndSettings();
    return musicSettings() & 1;
}

/* @ 0x483310  every SNCH under the map's root (at most 16): one without a parent or under an EVOL plays its sound
 * 0 at once (the ambience), any other is the map's ground noise channel (one a map) */
static int mapSound(MODOBJ *o, int msg, void *param)
{
    SNDCHAN *ch;
    (void)msg, (void)param;
    if (o->cls != MOD_SNCH) {
        modForAllChild(o, mapSound, NULL);
        return 1;
    }
    if (s_nMapChan > 15) {
        logErr("Too many ground noise sounds is found");
        return 1;
    }
    ch = sndChannelCreate(o);
    sndChannelSetAmbient(ch, 1);        /* (modern Lua rc.levelAmbient: the map's ambience and ground noise) */
    if (ch) {
        if (!o->parent || o->parent->cls == MOD_EVOL)
            sndChannelPlay(ch, 0);
        else {
            if (s_groundNoise != -1) {
                logErr("WARNING: more than 1 ground noise sounds is found");
                sndChannelDestroy(ch);          /* (the original leaves the channel unreferenced) */
                return 1;
            }
            s_groundNoise = s_nMapChan;
        }
        logLevel(5, "convert and load background noise sound: %s\n", sndChannelName(ch));
        s_mapHeard[s_nMapChan] = -1;
        s_mapChan[s_nMapChan++] = ch;
        if (sndChannelKind(ch) != 3 && o->parent && o->parent->cls == MOD_EVOL) {  /* (rebuild only: the log) */
            const float *p = sndChannelPos(ch);
            logLevel(5, "SND: ambience channel %i %s / %s: a point of %s at %.2f %.2f %.2f, heard within %.2f\n",
                     s_nMapChan - 1, sndChannelName(ch), sndChannelSoundName(ch, 0), o->parent->name, p[0], p[1],
                     p[2], sndChannelMaxDist(ch));
        } else if (sndChannelKind(ch) == 3)
            logLevel(5, "SND: ambience channel %i %s / %s: the volume %s, heard within %.2f of it\n", s_nMapChan - 1,
                     sndChannelName(ch), sndChannelSoundName(ch, 0), o->parent->name, sndChannelMaxDist(ch));
        else
            logLevel(5, "SND: map channel %i %s / %s: %s\n", s_nMapChan - 1, sndChannelName(ch),
                     sndChannelSoundName(ch, 0), o->parent ? "the ground noise" : "ambience without a place");
    } else                                      /* (rebuild only: the log) */
        logLevel(5, "SND: map channel %s is not made (its parent is %s)\n", o->name,
                 o->parent && o->parent->cls == MOD_EVOL ? "an EVOL that is neither a prism nor a sphere"
                 : o->parent && o->parent->cls == MOD_MESH ? "a MESH without flag 0x20" : "-");
    return 1;
}

/* rebuild only: a log line when a map channel becomes heard (it got a buffer: the listener came within its
 * maximum distance) or unheard */
static void mapSoundsLog(void)
{
    int i, h;
    for (i = 0; i < s_nMapChan; i++) {
        if (i == s_groundNoise)
            continue;
        h = sndChannelHeard(s_mapChan[i]);
        if (h != s_mapHeard[i]) {
            logLevel(5, "SND: ambience channel %i %s %s (listener at %.2f of its place, maximum %.2f)\n", i,
                     sndChannelName(s_mapChan[i]), h ? "starts to be heard" : "is out of hearing",
                     sndChannelDist(s_mapChan[i]), sndChannelMaxDist(s_mapChan[i]));
            s_mapHeard[i] = h;
        }
    }
}

/* @ 0x483280 */
static int mapSoundsLoad(MODOBJ *root)
{
    s_groundNoise = -1;
    s_nMapChan = 0;
    modForAllChild(root, mapSound, NULL);
    logLevel(5, "SND: the map has %i sound channel(s), ground noise %s\n", s_nMapChan,
             s_groundNoise != -1 ? sndChannelSoundName(s_mapChan[s_groundNoise], 0) : "none");
    return 1;
}

/* @ 0x4832b0 */
static void mapSoundsFree(void)
{
    int i;
    s_groundNoise = -1;
    for (i = 0; i < s_nMapChan; i++) {
        sndChannelDestroy(s_mapChan[i]);
        s_mapChan[i] = NULL;
    }
    s_nMapChan = 0;
}

/* @ 0x483230  the ground noise on (its sound 0) or off, when it is not so already */
void soundGroundNoise(int on)
{
    if (s_groundNoise == -1)
        return;
    if (on != sndChannelPlaying(s_mapChan[s_groundNoise])) {
        sndChannelPlay(s_mapChan[s_groundNoise], (on != 0) - 1);
        logLevel(5, "SND: ground noise %s\n", on ? "on" : "off");
    }
}

/* @ 0x483a80  the frame: the views' cameras are the listeners */
static void soundFrame(void)
{
    const float *cams[10];
    int n = viewCount(), i, k = 0;
    for (i = 0; i < n && k < 10; i++) {
        R3D_CAMERA *c = viewGet(i);
        if (c)
            cams[k++] = c->world;
    }
    if (k > 0 && sceneVrHead())     /* (modern VR: the listener is the headset's camera, not the view's) */
        cams[0] = sceneVrHead();
#ifdef RC_NATIVE_RENDER
    if (k == 0 && (cams[0] = menu3dListener()) != NULL)    /* (native renderer: the 3D menu's background race's engines,
                                                             * heard from the menu scene's camera) */
        k = 1;
#endif
    sndUpdate(k, cams);
    mapSoundsLog();
}

/* ---- the objects' channels ---- */

typedef struct NAMEFIND {
    const char *name;
    R3DOBJ *found;
} NAMEFIND;

static int findName(R3DOBJ *o, void *param)
{
    NAMEFIND *f = (NAMEFIND *)param;
    if (!strcmp(o->name, f->name)) {
        f->found = o;
        return 0;
    }
    return objForAllChild(o, findName, param);
}

/* @ 0x483c20  each SNCH of a model: its copy (0x439990) is the prototype's template of the SNCH's id; 0 when that
 * template exists already or the copy fails */
static int protoChannel(MODOBJ *o, int msg, void *param)
{
    R3DPROTO *p = (R3DPROTO *)param;
    (void)msg;
    if (o->cls != MOD_SNCH)
        return modForAllChild(o, protoChannel, param);
    if (o->id < 0 || o->id > 3)                 /* (the rebuild's guard: the original indexes + 0x84 with any id) */
        return 0;
    if (!p->snd[o->id]) {
        p->snd[o->id] = modDuplicateTree(o);
        if (p->snd[o->id]) {
            logLevel(5, "SND: prototype %s: channel template %i %s (%i sound(s), bone \"%s\")\n", p->name, o->id,
                     o->name, modGetNObjects(o, MOD_SOND), ((const MODSNCH *)o)->bone);    /* (rebuild only) */
            return 1;
        }
    }
    return 0;
}

/* @ 0x483830  gmsnLoadSndChannels: the channel templates of a prototype just converted from its model */
int soundLoadProtoChannels(R3DPROTO *proto, MODOBJ *model)
{
    if (!sndRunning())
        return 1;
    return modForAllChild(model, protoChannel, proto);
}

/* @ 0x483c90  an instance's channel of a template: the channel (0x4954e0), its node (0x483d60: the object of the
 * instance's tree with the SNCH's bone name, when it has one; a missing node fails it), then the sounds' extra
 * data (0x483dd0, interim: not read, see the file header). The original leaves the channel in the layer when the
 * node is missing; here it is destroyed. */
static SNDCHAN *objChannelCreate(MODOBJ *snch, R3DOBJ *root)
{
    SNDCHAN *ch = sndChannelCreate(snch);
    const char *bone = ((const MODSNCH *)snch)->bone;
    NAMEFIND f;
    if (!ch)
        return NULL;
    if (!*bone || !root) {
        sndChannelSetBone(ch, NULL);
        return ch;
    }
    f.name = bone;
    f.found = NULL;
    findName(root, &f);                         /* 0x4513e0 */
    sndChannelSetBone(ch, f.found);
    if (!f.found) {
        logErr("can't initialize additional data for %s", snch->name);
        sndChannelDestroy(ch);
        return NULL;
    }
    return ch;
}

/* @ 0x483b00  the scene's hook 0x710f24: 0 a prototype was made (no templates), 1 it is freed (the templates
 * destroyed), 2 an instance was made (unless its flag 0x100000 is set: a channel of each of its prototype's
 * templates), 3 it is destroyed (0x483cf0: its channels destroyed) */
int soundObjHook(void *obj, int what)
{
    R3DPROTO *p = (R3DPROTO *)obj;
    R3DINST *inst = (R3DINST *)obj;
    int i;
    if (!sndRunning())
        return 1;
    switch (what) {
    case 0:
        memset(p->snd, 0, sizeof(p->snd));
        return 1;
    case 1:
        for (i = 0; i < 4; i++) {
            modDestroy(p->snd[i]);
            p->snd[i] = NULL;
        }
        return 1;
    case 2:
        memset(inst->snd, 0, sizeof(inst->snd));
        if (inst->flags & 0x100000)
            break;
        for (i = 0; i < 4; i++)
            if (inst->proto->snd[i]) {
                inst->snd[i] = objChannelCreate(inst->proto->snd[i], inst->root);
                sndChannelSetAmbient(inst->snd[i], 1);  /* (modern Lua rc.levelAmbient: a level object's sound) */
                if (inst->snd[i])
                    s_nObjChan++;
                logLevel(6, "SND: object channel %s of %s%s\n", inst->proto->snd[i]->name, inst->name,
                         inst->snd[i] ? "" : " is not made");
            }
        return 1;
    case 3:
        for (i = 0; i < 4; i++)
            if (inst->snd[i]) {
                sndChannelDestroy(inst->snd[i]);        /* 0x483cf0 (with the sounds' extra data) */
                s_nObjChan--;
                inst->snd[i] = NULL;
            }
        break;
    }
    return 1;
}

/* @ 0x483860  the instance's channels (not a volume's) take its place; no velocity, no direction */
void soundObjMove(R3DINST *inst)
{
    float pos[3];
    int i;
    if (!sndRunning())
        return;
    for (i = 0; i < 4; i++)
        if (inst->snd[i] && sndChannelKind(inst->snd[i]) != 3) {
            mtxGetPos(inst->matrix, pos);
            sndChannelSetPos(inst->snd[i], pos, NULL, NULL);
        }
}

/* @ 0x4838c0  'GSND' */
static int gsndProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:
    case GMP_DESTROY:
    case GMP_TIMER_CLASS:
    case GMP_TERM_APP:
    case GMP_TERM:
        return 1;
    case GMP_INIT_APP:
        return soundSettings();
    case GMP_INIT_MAP: {                        /* the map's sounds (0x483280 with the map's +0x148) */
        const GMMAP *map = (const GMMAP *)param;
        return mapSoundsLoad(map ? map->model : NULL);
    }
    case GMP_TERM_MAP:
        sndStopAll();
        mapSoundsFree();
        return 1;
    case GMP_INIT:
        sndTablesApply();
        logLevel(5, "SND: %i object channel(s) of the instances\n", s_nObjChan);
        return 1;
    case 0x83:                                  /* {paused, how}: the effects paused or on */
        sndPause(param && *(const int *)param != 0);
        return 1;
    case 0x8a:
        if (sndDiag()) {                        /* rebuild only (RCCARSRE_SNDDIAG): the update's time, the frame rate
                                                 * and whether the game's window is the foreground one, once a second */
            static LARGE_INTEGER freq, last;
            static double sum;
            static int frames;
            LARGE_INTEGER t0, t1;
            if (!freq.QuadPart) {
                freq.QuadPart = platCounterFreq();
                last.QuadPart = platCounter();
            }
            t0.QuadPart = platCounter();
            soundFrame();
            t1.QuadPart = platCounter();
            sum += (double)(t1.QuadPart - t0.QuadPart) * 1e6 / (double)freq.QuadPart;
            frames++;
            if (t1.QuadPart - last.QuadPart >= freq.QuadPart) {
                float pv = -999.0f;             /* (the primary buffer's volume: Windows' volume of the game) */
                sndPrimaryGetVolume(&pv);
                logLevel(5, "SNDDIAG: %.1f fps, sound update %.1f us a frame, window %s, primary volume %.1f dB\n",
                         (double)frames * (double)freq.QuadPart / (double)(t1.QuadPart - last.QuadPart),
                         sum / frames, platIsForeground() ? "in the foreground" : "NOT in the foreground", pv);
                last = t1;
                sum = 0.0;
                frames = 0;
            }
            return 1;
        }
        soundFrame();
        return 1;
    }
    return 0;
}

int soundCreateAddress(void)
{
    return gmpCreateAddress(GMP_FOURCC('G', 'S', 'N', 'D'), 0, GMPA_CLASS_TICK, gsndProc, NULL, 0x50) != NULL;
}
