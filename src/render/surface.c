/* Texture surface types and face layer slots. */
#include "rc_base.h"

enum {
    SURF_DEFAULT, SURF_SAND, SURF_WETSAND, SURF_DUNESAND, SURF_UNUSED4, SURF_GRAVEL, SURF_ASPHALT, SURF_WOOD,
    SURF_STONE, SURF_METAL, SURF_WATER
};

/* @ 0x5351d0  texture +0x3c surface bits (GLTX dword[4] >> 4, see gltxSurfaceBits) -> surface id. */
int surfFromTexBits(uint32_t bits)
{
    if (bits & 0x001) return SURF_WETSAND;
    if (bits & 0x002) return SURF_SAND;
    if (bits & 0x004) return SURF_DUNESAND;
    if (bits & 0x008) return SURF_WOOD;
    if (bits & 0x010) return SURF_UNUSED4;
    if (bits & 0x020) return SURF_GRAVEL;
    if (bits & 0x080) return SURF_STONE;
    if (bits & 0x100) return SURF_ASPHALT;
    return (bits & 0x200) ? SURF_METAL : SURF_DEFAULT;
}

/* @ 0x46fc20  face layer FourCC -> render slot: BAS1-4 0-3, LM_1 0x10, DET1 0x100, ALP1-4 0x1000-0x1003. */
int layerToRenderSlot(uint32_t fourcc, int *slot)
{
    switch (fourcc) {
    case 0x42415331: *slot = 0; return 1;      /* BAS1 */
    case 0x42415332: *slot = 1; return 1;
    case 0x42415333: *slot = 2; return 1;
    case 0x42415334: *slot = 3; return 1;
    case 0x4c4d5f31: *slot = 0x10; return 1;   /* LM_1 */
    case 0x44455431: *slot = 0x100; return 1;  /* DET1 */
    case 0x414c5031: *slot = 0x1000; return 1; /* ALP1 */
    case 0x414c5032: *slot = 0x1001; return 1;
    case 0x414c5033: *slot = 0x1002; return 1;
    case 0x414c5034: *slot = 0x1003; return 1;
    default: return 0;
    }
}
