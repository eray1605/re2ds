// re2ds - free heap, vertices, polygons and frame time over the game's screen: make DEBUG_HEAP=1
// (after make clean) only; a normal build has nothing of it.
#pragma once

#ifdef DEBUG_HEAP
void debugtop_init(void);
// after the frame's drawing, before the vblank is waited for: the hardware's counts of it
void debugtop_work_done(int room, int vertices, int polygons);
void debugtop_frame(void); // after the vblank
#else
#define debugtop_init() ((void)0)
#define debugtop_work_done(room, vertices, polygons) ((void)0)
#define debugtop_frame() ((void)0)
#endif
