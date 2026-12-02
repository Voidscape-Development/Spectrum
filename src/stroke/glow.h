#pragma once

#include "glow-types.h"

void load_glow_effect(glow_filter_data_t *filter);
// struct stroke_ops callbacks.
void glow_draw(void *data);
void glow_output(void *data);
