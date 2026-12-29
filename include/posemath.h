/* The table lookups of the Buggy's and the Hummer's wheel poses (src\game\posemath.c). */
#ifndef POSEMATH_H
#define POSEMATH_H

#define POSE_STEPS 1800             /* 0x708 entries: -90 .. +89.9 degrees in steps of 0.1 */

double poseArmAngle(const float (*tab)[POSE_STEPS], int k, float y);   /* 0x505ed0 */
double poseAxleAngle(const float *t, float y);                          /* 0x5071c0 */

#endif
