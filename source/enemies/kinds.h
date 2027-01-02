// re2ds - the kinds of enemies: the numbers sce_em_set gives them, and the list of who does what.
#pragma once

#include "enemy.h"
#include "state.h"

#define TYPE_ZOMBIE_LAST 0x1F
#define TYPE_DOG 0x20
#define TYPE_CROW 0x21
#define TYPE_LICKER 0x22
#define TYPE_ALLIGATOR 0x23
#define TYPE_LICKER2 0x24
#define TYPE_SPIDER 0x25
#define TYPE_SPIDERLING 0x26
#define TYPE_G_EMBRYO 0x27
#define TYPE_G_ADULT 0x28
#define TYPE_ROACH 0x29
#define TYPE_TYRANT 0x2a
#define TYPE_SUPER_TYRANT 0x2b
#define TYPE_CLAW_ARM 0x2c      // the burning clawed arm of 603's scene (Leon B); its overlay is 500 bytes
#define TYPE_ARM 0x2d
#define TYPE_IVY 0x2e
#define TYPE_VINE 0x2f
#define TYPE_G1 0x30
#define TYPE_G2 0x31
#define TYPE_GB 0x33
#define TYPE_GLAST 0x34
#define TYPE_LAST 0x36
#define TYPE_TENTACLE 0x37
#define TYPE_IVY2 0x39
#define TYPE_MOTH 0x3a
#define TYPE_LARVA 0x3b

// People (types 0x40 and up: Kendo 0x48, ...) do not fight; the room scripts
// move them, otherwise they stand.
#define FIRST_PERSON_TYPE 0x40
#define TYPE_IRONS 0x40
#define TYPE_ADA 0x41           // ... and 0x43 at the end
#define TYPE_ADA2 0x43
#define TYPE_BEN 0x44
#define TYPE_SHERRY 0x45
#define TYPE_BEN2 0x46
#define TYPE_MARVIN 0x4A
#define TYPE_SHERRY2 0x4F       // in Claire's jacket

const EnemyKind *enemy_kind_of(int type);
void kinds_reset(void);
void kinds_begin(const EnemyTarget *p);

static inline int is_person(const Enemy *e) { return types[e->type].type >= FIRST_PERSON_TYPE; }
static inline int is_girl(const Enemy *e) { int t = types[e->type].type; return t == TYPE_SHERRY || t == TYPE_SHERRY2; }
static inline int is_prop(const Enemy *e) { int t = types[e->type].type; return t == 0x3e || t == 0x3f; }
static inline int is_zombie(const Enemy *e) { return types[e->type].type <= TYPE_ZOMBIE_LAST; }
static inline int is_dog(const Enemy *e) { return types[e->type].type == TYPE_DOG; }
static inline int is_crow(const Enemy *e) { return types[e->type].type == TYPE_CROW; }
static inline int is_licker(const Enemy *e) { int t = types[e->type].type; return t == TYPE_LICKER || t == TYPE_LICKER2; }
static inline int is_spider(const Enemy *e) { int t = types[e->type].type; return t == TYPE_SPIDER || t == TYPE_SPIDERLING; }
static inline int is_spiderling(const Enemy *e) { return types[e->type].type == TYPE_SPIDERLING; }
static inline int is_arm(const Enemy *e) { return types[e->type].type == TYPE_ARM; }
static inline int is_moth(const Enemy *e) { return types[e->type].type == TYPE_MOTH; }
static inline int is_larva(const Enemy *e) { return types[e->type].type == TYPE_LARVA; }
static inline int is_ivy(const Enemy *e) { int t = types[e->type].type; return t == TYPE_IVY || t == TYPE_IVY2; }
static inline int is_vine(const Enemy *e) { return types[e->type].type == TYPE_VINE; }
static inline int is_alligator(const Enemy *e) { return types[e->type].type == TYPE_ALLIGATOR; }
static inline int is_g2(const Enemy *e) { return types[e->type].type == TYPE_G2; }
static inline int is_glast(const Enemy *e) { return types[e->type].type == TYPE_GLAST; }
static inline int is_roach(const Enemy *e) { return types[e->type].type == TYPE_ROACH; }
static inline int is_super_tyrant(const Enemy *e) { return types[e->type].type == TYPE_SUPER_TYRANT && e->kill_flag; }
static inline int is_embryo(const Enemy *e) { return types[e->type].type == TYPE_G_EMBRYO; }
static inline int embryo_free(const Enemy *e) { return is_embryo(e) && e->em_free; }
static inline int is_g_adult(const Enemy *e) { return types[e->type].type == TYPE_G_ADULT && e->ga_fight; }
static inline int is_g1(const Enemy *e) { return types[e->type].type == TYPE_G1 && e->g1_fight; }
static inline int is_gb(const Enemy *e) { return types[e->type].type == TYPE_GB && e->gb_fight; }
static inline int is_last(const Enemy *e) { return types[e->type].type == TYPE_LAST; }
static inline int is_tentacle(const Enemy *e) { return types[e->type].type == TYPE_TENTACLE; }
static inline int is_train(const Enemy *e) { return is_last(e) || is_tentacle(e); }
static inline int is_crawler(const Enemy *e) { return is_zombie(e) && !is_person(e) && (e->flags & 1); }
