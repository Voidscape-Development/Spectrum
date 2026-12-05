#pragma once

#include <obs-module.h>
#include <util/dstr.h>
#include "base-filter.h"
#include "color-adjustments.h"
#include "../common/obs-utils.h"

struct mask_bsm_data;
typedef struct mask_bsm_data mask_bsm_data_t;

struct mask_bsm_data {
	gs_texrender_t *bsm_mask_texrender;
	gs_texrender_t *bsm_buffer_texrender;
	gs_texrender_t *mask_source_texrender;
	gs_effect_t *effect_bsm_mask;

	struct source_ref mask_source;
	float fade_time;
	float seconds;
	float alpha_reduction;
	bool freeze_frame;

	// shader params
	gs_eparam_t *param_bsm_image;
	gs_eparam_t *param_bsm_buffer;
	gs_eparam_t *param_bsm_current_input_mask;
	gs_eparam_t *param_bsm_adjustment_mask;
	gs_eparam_t *param_bsm_alpha_reduction;
	color_adj_params_t param_adj;
};

extern mask_bsm_data_t *mask_bsm_create();
extern void mask_bsm_destroy(mask_bsm_data_t *data);
extern void mask_bsm_update(mask_bsm_data_t *data, obs_data_t *settings);
extern void mask_bsm_defaults(obs_data_t *settings);
extern void bsm_mask_tick(mask_bsm_data_t *data, obs_source_t *owner, float seconds);
extern void bsm_mask_top_properties(obs_properties_t *props);
extern void render_bsm_mask(mask_bsm_data_t *data, base_filter_data_t *base, color_adjustments_data_t *color_adj);
