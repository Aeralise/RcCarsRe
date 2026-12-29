/* The level's game object classes Stone ('STON' 0x50c5b0), People ('PEOP' 0x50ff10), Seagull ('GULL' 0x5124d0)
 * and Crab ('CRAB' 0x5139f0), registered by 0x4a37a0 (game event 0xe). Their objects are made by LOAD_INST
 * (gmload.c, gmCreateInstance 0x486ef0): the address's user data is the scene instance, the class's own data hangs
 * on instance + 0xe8. The classes are in stone.c, people.c, seagull.c and crab.c; here are their registration and
 * the part of the game's post procedure they share.
 *
 * Interim:
 *  - The game's post procedure 0x4a4680 is not installed (the cars' addresses in the rebuild carry a RACER, not
 *    the instance, as user data), so its game object part is done by the handlers through lvlObjPost: after 0x6d
 *    the instance's bit 1 at + 0xc, 0x6e destroys the address, GMP_DESTROY destroys the instance. Its network part
 *    (0x4ec020 / 0x4ec100) is src\net\netobj.c's netObjPost, called by the handlers. */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "rend.h"
#include "r3d_camera.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "lvlobj.h"
#include "modeitem.h"
#include "stone.h"
#include "dog.h"
#include "roadcar.h"
#include "guard.h"
#include "spider.h"
#include "vulture.h"
#include "placeholder.h"

#define CLS_VULTURE GMP_FOURCC('V', 'U', 'L', 'T')
#define CLS_SPIDER GMP_FOURCC('S', 'P', 'D', 'R')
#define CLS_RDCR GMP_FOURCC('R', 'D', 'C', 'R')
#define CLS_GUARD GMP_FOURCC('G', 'U', 'A', 'M')
#define CLS_STONE GMP_FOURCC('S', 'T', 'O', 'N')
#define CLS_PEOPLE GMP_FOURCC('P', 'E', 'O', 'P')
#define CLS_SEAGULL GMP_FOURCC('G', 'U', 'L', 'L')
#define CLS_CRAB GMP_FOURCC('C', 'R', 'A', 'B')
#define CLS_DOG GMP_FOURCC('D', 'O', 'G', '$')

/* the game objects' part of the game's post procedure 0x4a4680 (see the file header): for an address with flag 8
 * (its user data is the instance) */
int lvlObjPost(int msg, GMPADDR *self, R3DINST *inst, int result)
{
    if (!self || self->magic != GMP_MAGIC || !(self->flags & 8) || !inst)
        return result;
    switch (msg) {
    case GMP_DESTROY:               /* 0x4a47e6 */
        if (g_scene && inst->magic && inst->addr == self) {    /* (rebuild only: not after the scene went) */
            inst->addr = NULL;
            instDestroy(g_scene, inst);
        }
        break;
    case GMP_INIT:                  /* 0x4a47b4 */
        if (result)
            inst->unk00c |= 1;
        break;
    case GMP_TERM:                  /* 0x4a4789 */
        gmpDestroyAddressPtr(self);
        break;
    }
    return result;
}

/* the part of 0x4a37a0 (game event 0xe) for these classes, with the original's names, handlers' places and
 * priorities; Dog ('DOG$' 0x518a60, priority 0x3c) is in dog.c, RoadCar ('RDCR' 0x5167c0, 0x3b) in roadcar.c,
 * Guard ('GUAM' 0x51a540, 0x3e) in guard.c, Spider ('SPDR' 0x514eb0, 0x3a) in spider.c, Vulture ('VULT' 0x51b0f0,
 * 0x36) in vulture.c. ('$CAR' "Car" 0x32 is registered by racers.c; Shine, CarDummy come with their classes:
 * LOAD_INST passes their objects by until then.) */
int lvlObjRegisterClasses(void)
{
    return gmpRegisterClass(CLS_STONE, "Stone", stoneProc, 0x33) &
           gmpRegisterClass(CLS_PEOPLE, "People", peopleProc, 0x37) &
           gmpRegisterClass(CLS_SEAGULL, "Seagull", seagullProc, 0x38) &
           gmpRegisterClass(CLS_CRAB, "Crab", crabProc, 0x39) &
           gmpRegisterClass(CLS_VULTURE, "Vulture", vultureProc, 0x36) &
           gmpRegisterClass(CLS_SPIDER, "Spider", spiderProc, 0x3a) &
           gmpRegisterClass(CLS_RDCR, "RoadCar", roadcarProc, 0x3b) &
           gmpRegisterClass(CLS_DOG, "Dog", dogProc, 0x3c) &
           gmpRegisterClass(CLS_GUARD, "Guard", guardProc, 0x3e) &
           phModelClassRegister() &     /* (rebuild only: a missing model's stand-in, src\modern\placeholder.c) */
           modeItemClassRegister() & 1; /* (modern: the game modes' pickups, src\modern\modeitem.c) */
}
