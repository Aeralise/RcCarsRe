/* Vertical prisms: a 2D polygon (x, z) extruded between two heights (0x412300 - ...). */
#include "rc_base.h"
#include "frustum.h"

/* @ 0x412300  the 8 corners of the first 4 polygon points: bottom (y0) 0-3, top (y1) 4-7 */
void prismCorners(const PRISM *p, float *out)
{
    int k;
    for (k = 0; k < 4; k++) {
        out[3 * k] = p->base.pt[k][0];
        out[3 * k + 2] = p->base.pt[k][1];
        out[3 * k + 1] = p->y0;
        out[12 + 3 * k] = p->base.pt[k][0];
        out[14 + 3 * k] = p->base.pt[k][1];
        out[13 + 3 * k] = p->y1;
    }
}
