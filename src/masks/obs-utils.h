#pragma once
#include "../common/obs-utils.h"

#include <graphics/vec4.h>

void label_indent(char *label, const char *label_text);
extern float (*move_get_transition_filter)(obs_source_t *filter_from, obs_source_t **filter_to);
// Crop (left, top, right, bottom in source pixels) the source's scene item applies. Render thread.
bool mask_get_item_crop(obs_source_t *source, struct vec4 *crop);
