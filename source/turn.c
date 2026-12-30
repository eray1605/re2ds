#include "turn.h"

#ifdef ARM9
// libnds' quarter wave: 129 steps, 15 bits after the point
extern const uint16_t SIN_LUT[];

static inline int wave(int step) // sinLutLookup
{
    int k = step & 127;
    if (step & 128)
        k = 128 - k;
    return step & 256 ? -SIN_LUT[k] : SIN_LUT[k];
}

static inline int sine(int angle) // sinLerp, the same to the last bit
{
    int step = angle >> 6, a = wave(step);
    return (((wave(step + 1) - a) * (angle & 63) >> 6) + a) >> 3;
}

ITCM_CODE void model_turn(int x, int y, int z)
{
    int sx = sine(x), cx = sine(x + 8192), sy = sine(y), cy = sine(y + 8192), sz = sine(z), cz = sine(z + 8192);
    // Z * Y * X, rows as the geometry engine takes them; m, n: the middle and last columns of Y * X
    int m = (sy * sx) >> 12, n = -((sy * cx) >> 12);
    MATRIX_MULT3x3 = (cz * cy) >> 12;
    MATRIX_MULT3x3 = (cz * m + sz * cx) >> 12;
    MATRIX_MULT3x3 = (cz * n + sz * sx) >> 12;
    MATRIX_MULT3x3 = (-sz * cy) >> 12;
    MATRIX_MULT3x3 = (cz * cx - sz * m) >> 12;
    MATRIX_MULT3x3 = (cz * sx - sz * n) >> 12;
    MATRIX_MULT3x3 = sy;
    MATRIX_MULT3x3 = (-cy * sx) >> 12;
    MATRIX_MULT3x3 = (cy * cx) >> 12;
}
#endif
