#pragma once

#include <obs-module.h>

#ifdef __cplusplus
extern "C" {
#endif

struct color_adjustments_data;
typedef struct color_adjustments_data color_adjustments_data_t;

struct color_adjustments_data {
	// Adjustment Values
	bool adj_brightness;
	float min_brightness;
	float max_brightness;

	bool adj_contrast;
	float min_contrast;
	float max_contrast;

	bool adj_saturation;
	float min_saturation;
	float max_saturation;

	bool adj_hue_shift;
	float min_hue_shift;
	float max_hue_shift;
};

// The min/max brightness, contrast, saturation and hue shift uniforms of an
// effect, in that order.
#define COLOR_ADJ_PARAM_COUNT 8
typedef struct color_adj_params {
	gs_eparam_t *param[COLOR_ADJ_PARAM_COUNT];
} color_adj_params_t;

extern void color_adjustments_update(color_adjustments_data_t *data, obs_data_t *settings);
extern void color_adjustments_properties(obs_properties_t *props);
extern void color_adjustments_defaults(obs_data_t *settings);
extern void color_adjustments_load_params(color_adj_params_t *params, gs_effect_t *effect);
// Sets the adjustment uniforms, blending from `from` towards `to` by f. A
// NULL `to` blends towards no adjustment.
extern void color_adjustments_set_params(const color_adj_params_t *params, const color_adjustments_data_t *from,
					 const color_adjustments_data_t *to, float f);

#ifdef __cplusplus
}
#endif
