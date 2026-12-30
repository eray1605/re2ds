// A bone's turn about x, then y, then z (32768 = 360 degrees) on the current matrix: what
// glRotateXi, glRotateYi and glRotateZi do one after the other, as one matrix. 24 cockroaches have
// 1080 of these angles a frame.
#pragma once
#include <nds.h>

#ifdef ARM9
void model_turn(int x, int y, int z);
#else // host tests
static inline void model_turn(int x, int y, int z)
{
    glRotateXi(x);
    glRotateYi(y);
    glRotateZi(z);
}
#endif
