/* Real roots of polynomials (src\math\polyroot.c, 0x40bdc0 - 0x40c4b0). Leaf math: compared in the harness. */
#ifndef POLYROOT_H
#define POLYROOT_H

int polyQuadratic(float a, float b, float c, float *r0, float *r1);                                 /* 0x40bdc0 */
int polyCubic(float a, float b, float c, float d, float *r0, float *r1, float *r2);                 /* 0x40bea0 */
int polyQuartic(float a, float b, float c, float d, float *r0, float *r1, float *r2, float *r3);    /* 0x40c180 */

#endif
