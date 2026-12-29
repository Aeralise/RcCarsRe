/* The float slider conversion of the settings loader (see src\core\settings.c); a file of its own so the harness
 * (harness\difftest.c) can link it. */
#include "settings.h"

/* @ 0x487960 (0x487af7 - 0x487b64)  a float slider's value: the ints are loaded as unsigned 32-bit (fild qword with
 * a zero high dword), min is rounded to float once, the rest stays on the x87 stack (53-bit precision at startup)
 * with one final rounding to float; a range below 1e-6 gives 0. No clamping: a value outside min .. max
 * extrapolates. */
float setSliderFloat(int min, int max, int value, float fmin, float fmax)
{
    float minf = (float)(unsigned)min;
    double range = (double)(unsigned)max - minf;
    if ((range < 0 ? -range : range) < 1e-06f)
        return 0.0f;
    return (float)((((double)(unsigned)value - minf) * ((double)fmax - fmin)) / range + fmin);
}
