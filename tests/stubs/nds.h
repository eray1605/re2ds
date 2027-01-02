// Minimal stand-in for <nds.h> so door.c can run on the host (tests/door_host.c).
#pragma once
#include <stdint.h>
#include <stdbool.h>
typedef uint32_t u32;
typedef int32_t s32;
#define ITCM_CODE
#define GL_RGB256 4
#define TEXTURE_SIZE_128 4
#define TEXTURE_SIZE_256 5
#define TEXTURE_SIZE_32 2
#define GL_RGB8_A5 6
#define GL_QUADS 1
#define inttot16(n) ((n) << 4)
static inline void glBegin(int mode) { (void)mode; }
static inline void glEnd(void) { }
static inline void glTexCoord2t16(int u, int v) { (void)u; (void)v; }
static inline void glVertex3v16(int x, int y, int z) { (void)x; (void)y; (void)z; }
#define TEXGEN_TEXCOORD 0
#define GL_TEXTURE_COLOR0_TRANSPARENT 0
#define POLY_ALPHA(n) ((n) * 0)
#define POLY_CULL_NONE 0
#define POLY_ID(n) 0
static inline void DC_FlushRange(const void *p, uint32_t n) { (void)p; (void)n; }
static inline int glGenTextures(int n, int *ids) { (void)n; ids[0] = 1; return 1; }
static inline void glBindTexture(int t, int id) { (void)t; (void)id; }
static inline int glTexImage2D(int a, int b, int c, int d, int e, int f, int g, const void *h) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)f;(void)g;(void)h; return 1; }
static inline void glColorTableEXT(int a, int b, int c, int d, int e, const uint16_t *p) { (void)a;(void)b;(void)c;(void)d;(void)e;(void)p; }
static inline void glDeleteTextures(int n, int *ids) { (void)n; (void)ids; }
static inline void glColor3b(int r, int g, int b) { (void)r; (void)g; (void)b; }
static inline void glPolyFmt(int f) { (void)f; }
static inline void glPushMatrix(void) {}
static inline void glPopMatrix(int n) { (void)n; }
static inline void glTranslatef32(int x, int y, int z) { (void)x; (void)y; (void)z; }
static inline void glRotateXi(int a) { (void)a; }
static inline void glScalef32(int x, int y, int z) { (void)x; (void)y; (void)z; }
static inline void glRotateYi(int a) { (void)a; }
static inline void glRotateZi(int a) { (void)a; }
typedef struct { int m[12]; } m4x3;
static inline void glMultMatrix4x3(const m4x3 *m) { (void)m; }
static inline void glStoreMatrix(int i) { (void)i; }
static inline void glRestoreMatrix(int i) { (void)i; }
#define GL_TEXTURE 3
#define GL_MODELVIEW 2
static inline void glMatrixMode(int m) { (void)m; }
static inline void glLoadIdentity(void) {}
static inline void glCallList(const u32 *l) { (void)l; }
static inline void glFlush(int m) { (void)m; }
void setBrightness(int screen, int level);
static inline int cosLerp(int a) { return (int)(4096 * __builtin_cos(a * 6.283185307 / 32768)); }
static inline int sinLerp(int a) { return (int)(4096 * __builtin_sin(a * 6.283185307 / 32768)); }
// GX status / RAM counters (enemies/draw.c measures what each enemy costs)
#define GFX_BUSY 0
static volatile uint16_t host_gx_vertices, host_gx_polygons;
#define GFX_VERTEX_RAM_USAGE host_gx_vertices
#define GFX_POLYGON_RAM_USAGE host_gx_polygons
#define GL_DIFFUSE 2
#define GL_EMISSION 8
#ifndef RGB15
#define RGB15(r, g, b) ((r) | (g) << 5 | (b) << 10)
#endif
static inline void glMaterialf(int m, int c) { (void)m; (void)c; }
static inline void glNormal(u32 n) { (void)n; }
