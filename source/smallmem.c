// Small blocks of memory (up to 296 bytes) in a place of their own.
//
// libnds asks malloc and calloc for a few of them per texture. Every room makes its textures anew,
// while its files are loaded, so these blocks came to lie in the middle of the free memory and cut it
// up: after a few doors a room's large files (617: an enemy of 354 KB) found no place although 1.1 MB
// were free. The linker sends every malloc, calloc, realloc and free here first (Makefile: --wrap); the
// C library's own calls inside itself are not touched.
#include <nds.h>
#include <malloc.h>
#include <stdlib.h>
#include <string.h>

// two sizes: what belongs to one texture, and libnds' lists of them
#define SMALL_SIZE   72
#define SMALL_COUNT  200 // most seen in all rooms of both discs: 149
#define MIDDLE_SIZE  296
#define MIDDLE_COUNT 16  // mostly 3-8 in use; what finds no place here goes to the heap

void *__real_malloc(size_t size);
void *__real_calloc(size_t count, size_t size);
void *__real_realloc(void *p, size_t size);
void __real_free(void *p);

typedef struct Link {
    struct Link *next; // while the block is free
} Link;

typedef struct {
    uint8_t *blocks;
    uint16_t size, count;
    uint16_t fresh;    // blocks from here on were never given out
    Link *free_list;
} Pool;

static uint64_t small_blocks[SMALL_COUNT * SMALL_SIZE / 8], middle_blocks[MIDDLE_COUNT * MIDDLE_SIZE / 8];
static Pool pools[] = {
    { (uint8_t *)small_blocks, SMALL_SIZE, SMALL_COUNT, 0, NULL },
    { (uint8_t *)middle_blocks, MIDDLE_SIZE, MIDDLE_COUNT, 0, NULL },
};
#define POOLS (int)(sizeof(pools) / sizeof(pools[0]))

static Pool *pool_of(const void *p)
{
    for (int i = 0; i < POOLS; i++)
        if ((const uint8_t *)p >= pools[i].blocks && (const uint8_t *)p < pools[i].blocks + pools[i].size * pools[i].count)
            return &pools[i];
    return NULL;
}

static void *pool_take(size_t size)
{
    Pool *pool = size <= SMALL_SIZE ? &pools[0] : &pools[1];
    if (!size || size > MIDDLE_SIZE)
        return NULL;
    int irq = enterCriticalSection(); // the music has a thread of its own
    void *p = pool->free_list;
    if (p)
        pool->free_list = pool->free_list->next;
    else if (pool->fresh < pool->count)
        p = pool->blocks + pool->size * pool->fresh++;
    leaveCriticalSection(irq);
    return p;
}

static void pool_give(Pool *pool, void *p)
{
    int irq = enterCriticalSection();
    Link *link = p;
    link->next = pool->free_list;
    pool->free_list = link;
    leaveCriticalSection(irq);
}

void *__wrap_malloc(size_t size)
{
    void *p = pool_take(size);
    return p ? p : __real_malloc(size);
}

void *__wrap_calloc(size_t count, size_t size)
{
    void *p = count && size <= MIDDLE_SIZE && count <= MIDDLE_SIZE ? pool_take(count * size) : NULL;
    return p ? memset(p, 0, count * size) : __real_calloc(count, size);
}

void __wrap_free(void *p)
{
    Pool *pool = pool_of(p);
    if (pool)
        pool_give(pool, p);
    else
        __real_free(p);
}

void *__wrap_realloc(void *p, size_t size)
{
    Pool *pool = pool_of(p);
    if (!pool)
        return p ? __real_realloc(p, size) : __wrap_malloc(size);
    if (size && size <= pool->size)
        return p;
    void *q = size ? __wrap_malloc(size) : NULL;
    if (q)
        memcpy(q, p, pool->size);
    if (q || !size)
        pool_give(pool, p);
    return q;
}
