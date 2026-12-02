#pragma once
#include "../common/obs-utils.h"
#include "base-filter.h"

#include <graphics/vec4.h>

void label_indent(char *label, const char *label_text);
extern float (*move_get_transition_filter)(obs_source_t *filter_from, obs_source_t **filter_to);
// Crop (left, top, right, bottom in source pixels) the source's scene item applies. Render thread.
bool mask_get_item_crop(obs_source_t *source, struct vec4 *crop);

// Updates base's size from the filter target and begins the filter pass.
// Returns false when nothing should be drawn (HDR sources are passed through).
bool mask_filter_begin(base_filter_data_t *base);
// Draws the filter pass begun by mask_filter_begin with alpha blending.
void mask_filter_end(base_filter_data_t *base, gs_effect_t *effect, const char *technique);
// Sets a float2 uniform (if the effect has it) to base's size.
void mask_set_uv_size(gs_eparam_t *param, const base_filter_data_t *base);
// Points *weak at the source called `name` (NULL if there is none), releasing
// the previous reference.
void mask_set_weak_source(obs_weak_source_t **weak, const char *name);
// Renders `source` in its own color space into *render, which is (re)created
// as needed and kept for the next frame. Returns the texture, or NULL.
gs_texture_t *mask_render_source(gs_texrender_t **render, obs_source_t *source);
