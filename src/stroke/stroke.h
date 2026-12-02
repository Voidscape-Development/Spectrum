#pragma once

#include "stroke-types.h"

void load_jump_flood_sdf_effect(stroke_filter_data_t *filter);
bool stroke_is_inner(const stroke_filter_data_t *data);
bool stroke_is_contour(const stroke_filter_data_t *data);
bool stroke_has_dashes(const stroke_filter_data_t *data);
// struct stroke_ops callbacks.
void stroke_draw(void *data);
void stroke_output(void *data);
