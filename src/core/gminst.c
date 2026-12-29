/* Game objects of scene instances (0x486ef0): an instance of a prototype with an address of its class. The
 * address has flag 8, the instance as its user data and the class's procedure and priority; the instance keeps
 * the class's FourCC (+0xec), the address's number (+0xf0) and the address (+0xf4). GMP_CREATE gets the start
 * data. Used by LOAD_INST (gmload.c 0x48d670) for the level's INST objects.
 * Interim: the rebuild's cars are still created by racers.c in their own way (their address carries a RACER). */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "r3dscene.h"
#include "gmload.h"

/* @ 0x486ef0  className NULL or "": the prototype's database name (+0x2c: MODL chunk 0x404d, else the MODL's
 * name). (After a failed GMP_INIT the original passes the address pointer to gmpDestroyAddress(id, nmb), which finds
 * nothing, and destroys the instance itself; here the address is destroyed, and the instance unless its class
 * handler already did it.) */
R3DINST *gmCreateInstance(R3DSCENE *s, const char *className, const char *protoName, INSTSTART *data, int sendInit)
{
    R3DPROTO *p;
    GMPCLASS *cls;
    R3DINST *inst;
    logLevel(6, "gmCreateInstance(): Find prototype %s\n", protoName);
    if (!(p = gmLoadProto(NULL, s, protoName))) {
        logErr("gmCreateInstance(): gmfFindProtoName(%s) failed", protoName);
        return NULL;
    }
    if (!className || !*className)
        className = p->name2;
    if (!(cls = gmpFindClassName(className, 2))) {
        logErr("gmCreateInstance(): gmpFindClassName(%s) for proto %s failed", className, protoName);
        return NULL;
    }
    if (!(inst = instCreate(s, p, data))) {
        logErr("gmCreateInstance(): scnCreateInstProto() failed");
        return NULL;
    }
    inst->clsId = cls->id;
    inst->nmb = gmpGetFreeNmb(cls->id);
    inst->addr = gmpCreateAddressParam(inst->clsId, inst->nmb, 8, NULL, inst, data, -1);
    if (!inst->addr) {
        logErr("gmCreateInstance(): gmpCreateAddressParam() failed");
        instDestroy(s, inst);
        return NULL;
    }
    if (sendInit && !gmpSendMsg(inst->addr, GMP_INIT, NULL, NULL)) {
        logErr("gmCreateInstance(): gmpSend(INIT) failed");
        gmpDestroyAddressPtr(inst->addr);
        if (inst->magic)
            instDestroy(s, inst);
        return NULL;
    }
    logLevel(6, "gmCreateInstance(): Success\n");
    return inst;
}
