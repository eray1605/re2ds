// re2ds - the kinds of enemies: the numbers sce_em_set gives them, and the list of who does what.
#include <nds.h>
#include <stdint.h>

#include "kinds.h"
#include "actor.h"
#include "alligator.h"
#include "arm.h"
#include "birkin_b.h"
#include "birkin_g1.h"
#include "birkin_g2.h"
#include "birkin_last.h"
#include "crow.h"
#include "dog.h"
#include "embryo.h"
#include "enemy.h"
#include "g_adult.h"
#include "ivy.h"
#include "larva.h"
#include "licker.h"
#include "moth.h"
#include "person.h"
#include "roach.h"
#include "spider.h"
#include "state.h"
#include "super_tyrant.h"
#include "tentacle.h"
#include "train.h"
#include "tyrant.h"
#include "zombie.h"

// Which kind a type of sce_em_set's is. What is not in the list is a zombie, or from
// FIRST_PERSON_TYPE on one of the people.
static const struct { uint8_t type; const EnemyKind *kind; } kind_types[] = {
    { TYPE_DOG, &dog_kind },
    { TYPE_CROW, &crow_kind },
    { TYPE_LICKER, &licker_kind },
    { TYPE_LICKER2, &licker_kind },
    { TYPE_ALLIGATOR, &alligator_kind },
    { TYPE_SPIDER, &spider_kind },
    { TYPE_SPIDERLING, &spiderling_kind },
    { TYPE_G_EMBRYO, &embryo_kind },
    { TYPE_G_ADULT, &g_adult_kind },
    { TYPE_ROACH, &roach_kind },
    { TYPE_TYRANT, &tyrant_kind },
    { TYPE_SUPER_TYRANT, &sut_kind },
    { TYPE_CLAW_ARM, &claw_arm_kind },
    { TYPE_ARM, &arm_kind },
    { TYPE_IVY, &ivy_kind },
    { TYPE_IVY2, &ivy_kind },
    { TYPE_VINE, &vine_kind },
    { TYPE_MOTH, &moth_kind },
    { TYPE_LARVA, &larva_kind },
    { TYPE_G1, &g1_kind },
    { TYPE_G2, &g2_kind },
    { TYPE_GB, &gb_kind },
    { TYPE_GLAST, &glast_kind },
    { TYPE_LAST, &gm_kind },
    { TYPE_TENTACLE, &gt_kind },
    { 0x3e, &prop_kind },
    { 0x3f, &prop_kind },
};
#define KIND_TYPES (int)(sizeof(kind_types) / sizeof(kind_types[0]))

const EnemyKind *enemy_kind_of(int type)
{
    for (int k = 0; k < KIND_TYPES; k++)
        if (type == kind_types[k].type)
            return kind_types[k].kind;
    return type >= FIRST_PERSON_TYPE ? &person_kind : &zombie_kind;
}

static int listed_before(int line) // a kind with two types is called once
{
    for (int k = 0; k < line; k++)
        if (kind_types[k].kind == kind_types[line].kind)
            return 1;
    return 0;
}

void kinds_reset(void)
{
    for (int k = 0; k < KIND_TYPES; k++)
        if (kind_types[k].kind->reset && !listed_before(k))
            kind_types[k].kind->reset();
}

void kinds_begin(const EnemyTarget *p)
{
    for (int k = 0; k < KIND_TYPES; k++)
        if (kind_types[k].kind->begin && !listed_before(k))
            kind_types[k].kind->begin(p);
}
