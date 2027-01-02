// re2ds - the host tests' view of the enemies.
#include <nds.h>
#include <stdint.h>
#include <stdio.h>

#include "birkin_last.h"
#include "enemy.h"
#include "ivy_vines.h"
#include "kinds.h"
#include "shadow.h"
#include "state.h"
#include "tentacle.h"
#include "train.h"
#include "zombie_hit.h"

#ifndef ARM9
// host tests: positions and step per tick
void enemy_debug_print(int tick)
{
    for (int i = 0; i < MAX_ENEMIES; i++) {
        const Enemy *e = &enemies[i];
        if (e->active)
            printf("t%d e%d st %d/%d anim %d/%d key %d pos %d %d y %d surf %d dir %d hp %d bend %d verts %d shadow %dx%d %02x%02x%02x%s",
                   tick, i, e->state, e->sub, e->anim, anim_model(e)->anims[e->anim].count, e->key, (int)e->x, (int)e->z,
                   (int)e->y, e->surface, e->dir, e->hp, flinch_bend(e), types[e->type].vertices, shadows[i].w, shadows[i].h,
                   shadows[i].rgb[0], shadows[i].rgb[1], shadows[i].rgb[2], e->anim_set ? " (room set)" : "");
            if (e->state == GL_SECOND && is_glast(e))
                printf(" mode %d/%d flags %x level %d off %d", e->gl_mode, e->sub, e->gl_flags, e->gl_level, e->gl_off);
            if (e->active && is_last(e))
                printf(" head %d/%d w %d %d %d %d flags %x points %d busy %x box %d", gm.head, gm.hsub, gm.w[0], gm.w[1],
                       gm.w[2], gm.w[3], gm.flags, gm.points, gm.busy, gm.box);
            if (e->active && is_tentacle(e)) {
                const Tentacle *g = &gt[gt_id(e) & 3];
                int32_t tip[3];
                gt_point(e, g, 3, 0x5DC, tip);
                printf(" cmd %x/%d mode %d ext %d touch %d tip %d %d %d", g->cmd, g->sub, g->mode, g->sc[0], g->touch, (int)tip[0],
                       (int)tip[1], (int)tip[2]);
            }
            if (e->roll || e->tilt)
                printf(" roll %d tilt %d", e->roll, e->tilt);
            printf("\n");
            for (int k = 0; k < MAX_VINES && e->active; k++) {
                const IvyVine *v = &ivy_vines[k];
                if (v->body.active && v->owner == i)
                    printf("t%d e%d vine %d part %d side %d r%d mode %d/%d.%d anim %d key %d at %d %d %d yaw %d bend %d hit %d%s\n",
                           tick, i, v->num, v->part, v->mask, v->routine, v->mode, v->step, v->sub, v->body.anim, v->body.key,
                           (int)v->body.x, (int)v->body.y, (int)v->body.z, v->yaw, v->bend, v->body.iv_hit,
                           v->lasher == 1 ? " lasher" : "");
            }
    }
}

#endif
