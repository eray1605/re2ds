// re2ds - G embryos.
#pragma once

#include "state.h"

enum { EC_START, EC_WAIT, EC_WRITHE, EC_BREAK = 5, EC_OUT, EC_FALL = 8, EC_FALLING, EC_CRAWL = 11 };

extern const EnemyKind embryo_kind;

int embryo_waits(const Enemy *e);
int embryo_safe(const Enemy *e);
