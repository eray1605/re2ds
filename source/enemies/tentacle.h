// re2ds - the last Birkin in the train: his tentacles.
#pragma once

#include <stdint.h>

#include "pose.h"
#include "state.h"
#include "train.h"

extern const EnemyKind gt_kind;

void gt_parts(const Enemy *e, const Tentacle *g, GmMtx *base, GmMtx rel[4]);
void gt_point(const Enemy *e, const Tentacle *g, int part, int along, int32_t out[3]);
int gt_id(const Enemy *e);
void gt_send(int id, int word);
void gt_send_all(int word);
int gt_free(uint8_t list[4]);
