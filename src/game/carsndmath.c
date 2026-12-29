/* The leaf functions of the cars' sounds (0x50b4c0 - 0x50b540, 0x501b10) and their tables; compared with the
 * original in the harness (harness\sndtest.c). */
#include <math.h>
#include "carsnd.h"

const int g_carSndAccelEntry[4] = {0, 1380, 3350, 6810};        /* 0x573ad8 ms into motor_accel1 */
const int g_carSndReverseEntry[4] = {0, 1000, 3000, 3000};      /* 0x573ae8 ms into motor_reverse */
const float g_carSndSpeedBands[4] = {0.0f, 10.0f, 26.0f, 35.0f};    /* 0x573af8 km/h */

/* 0x5690e0  the I3DL2 reverb presets of snd8SetFx 0x493db0 (include\carsnd.h SNDI3DL2); 0xe is the tunnel's */
const SNDI3DL2 g_sndI3dl2Presets[SND_I3DL2_PRESETS] = {
    {-1000, -100, 0.0f, 1.49f, 0.83f, -2602, 0.007f, 200, 0.011f, 100.0f, 100.0f, 5000.0f},     /* 0x00 default */
    {-1000, -100, 0.0f, 1.49f, 0.83f, -2602, 0.007f, 200, 0.011f, 100.0f, 100.0f, 5000.0f},     /* 0x01 generic */
    {-1000, -6000, 0.0f, 0.17f, 0.10f, -1204, 0.001f, 207, 0.002f, 100.0f, 100.0f, 5000.0f},    /* 0x02 padded cell */
    {-1000, -454, 0.0f, 0.40f, 0.83f, -1646, 0.002f, 53, 0.003f, 100.0f, 100.0f, 5000.0f},      /* 0x03 room */
    {-1000, -1200, 0.0f, 1.49f, 0.54f, -370, 0.007f, 1030, 0.011f, 100.0f, 60.0f, 5000.0f},     /* 0x04 bathroom */
    {-1000, -6000, 0.0f, 0.50f, 0.10f, -1376, 0.003f, -1104, 0.004f, 100.0f, 100.0f, 5000.0f},  /* 0x05 living room */
    {-1000, -300, 0.0f, 2.31f, 0.64f, -711, 0.012f, 83, 0.017f, 100.0f, 100.0f, 5000.0f},       /* 0x06 stone room */
    {-1000, -476, 0.0f, 4.32f, 0.59f, -789, 0.020f, -289, 0.030f, 100.0f, 100.0f, 5000.0f},     /* 0x07 auditorium */
    {-1000, -500, 0.0f, 3.92f, 0.70f, -1230, 0.020f, -2, 0.029f, 100.0f, 100.0f, 5000.0f},      /* 0x08 concert hall */
    {-1000, 0, 0.0f, 2.91f, 1.30f, -602, 0.015f, -302, 0.022f, 100.0f, 100.0f, 5000.0f},        /* 0x09 cave */
    {-1000, -698, 0.0f, 7.24f, 0.33f, -1166, 0.020f, 16, 0.030f, 100.0f, 100.0f, 5000.0f},      /* 0x0a arena */
    {-1000, -1000, 0.0f, 10.05f, 0.23f, -602, 0.020f, 198, 0.030f, 100.0f, 100.0f, 5000.0f},    /* 0x0b hangar */
    {-1000, -4000, 0.0f, 0.30f, 0.10f, -1831, 0.002f, -1630, 0.030f, 100.0f, 100.0f, 5000.0f},  /* 0x0c carpeted hallway */
    {-1000, -300, 0.0f, 1.49f, 0.59f, -1219, 0.007f, 441, 0.011f, 100.0f, 100.0f, 5000.0f},     /* 0x0d hallway */
    {0, -237, 0.0f, 2.70f, 0.79f, -1214, 0.013f, 395, 0.020f, 100.0f, 100.0f, 5000.0f},         /* 0x0e stone corridor
                                                                                                * (lRoom 0, see the .h) */
    {-1000, -270, 0.0f, 1.49f, 0.86f, -1204, 0.007f, -4, 0.011f, 100.0f, 100.0f, 5000.0f},      /* 0x0f alley */
    {-1000, -3300, 0.0f, 1.49f, 0.54f, -2560, 0.162f, -613, 0.088f, 79.0f, 100.0f, 5000.0f},    /* 0x10 forest */
    {-1000, -800, 0.0f, 1.49f, 0.67f, -2273, 0.007f, -2217, 0.011f, 50.0f, 100.0f, 5000.0f},    /* 0x11 city */
    {-1000, -2500, 0.0f, 1.49f, 0.21f, -2780, 0.300f, -2014, 0.100f, 27.0f, 100.0f, 5000.0f},   /* 0x12 mountains */
    {-1000, -1000, 0.0f, 1.49f, 0.83f, -10000, 0.061f, 500, 0.025f, 100.0f, 100.0f, 5000.0f},   /* 0x13 quarry */
    {-1000, -2000, 0.0f, 1.49f, 0.50f, -2466, 0.179f, -2514, 0.100f, 21.0f, 100.0f, 5000.0f},   /* 0x14 plain */
    {-1000, 0, 0.0f, 1.65f, 1.50f, -1363, 0.008f, -1153, 0.012f, 100.0f, 100.0f, 5000.0f},      /* 0x15 parking lot */
    {-1000, -1000, 0.0f, 2.81f, 0.14f, 429, 0.014f, 648, 0.021f, 80.0f, 60.0f, 5000.0f},        /* 0x16 sewer pipe */
    {-1000, -4000, 0.0f, 1.49f, 0.10f, -449, 0.007f, 1700, 0.011f, 100.0f, 100.0f, 5000.0f},    /* 0x17 underwater */
};

/* @ 0x50b510  the highest speed band (3 .. 0) whose limit is below the speed, else 0 */
int carSndSpeedBand(float speed)
{
    int i;
    for (i = 3; i >= 0; i--)
        if (g_carSndSpeedBands[i] < speed)
            return i;
    return 0;
}

/* @ 0x50b540  the band of a position in the acceleration recording: -1 below the first entry, else 0 .. 3 */
int carSndAccelBand(int ms)
{
    int i;
    for (i = 0; i < 4; i++)
        if (ms < g_carSndAccelEntry[i])
            return i - 1;
    return 3;
}

/* @ 0x501b10 (its result)  a wheel's slip, 0 .. 1: |(slip + roll) - roll target| * 0.05 (wheel +0x10, +0x08, +0x0c;
 * 20 rad/s and more is 1) */
double carSndWheelSlip(float roll, float rollTarget, float slip)
{
    float d = (slip + roll) - rollTarget;
    d = (float)fabs(d);
    if (0.0f <= d) {
        if (d <= 20.0f)
            return (double)d * (double)0.05f;
        return 1.0;
    }
    return 0.0;
}

/* @ 0x50b4c0  the contact summary {surface, hit flag, speed} (car data + 0x4554) taken into the state: after a hit
 * only above 1 km/h, else above 0 */
int carSndTakeHit(CARSNDSTATE *s, const int *summary)
{
    if (s->hitKind != 0) {
        if (!(1.0f < s->speed))
            return 1;
    } else if (s->speed <= 0.0f)
        return 1;
    s->hitSurf = summary[0];
    s->hitKind = summary[1];
    s->hitSpeed = *(const float *)&summary[2];
    return 1;
}
