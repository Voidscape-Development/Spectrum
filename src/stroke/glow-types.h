#pragma once

#include "base.h"
#include "blur/alpha-blur.h"

// Default glow color: white in ABGR
#define DEFAULT_COLOR_GLOW 0xFFFFFFFF
// Default shadow color: dark gray in ABGR
#define DEFAULT_COLOR_SHADOW 0xFF111111

enum glow_position {
	GLOW_POSITION_OUTER = 1,
	GLOW_POSITION_INNER,
};

enum blur_type {
	BLUR_TYPE_TRIANGULAR = 1,
	BLUR_TYPE_DUAL_KAWASE,
};

enum filter_type {
	FILTER_TYPE_GLOW = 1,
	FILTER_TYPE_SHADOW,
};

struct glow_filter_data;
typedef struct glow_filter_data glow_filter_data_t;

struct glow_filter_data {
	struct stroke_base base; // first (see base.h)
	enum filter_type filter_type;
	alpha_blur_data_t blur;
	gs_texrender_t *alpha_mask_texrender;

	// Parameters
	float glow_size;
	float intensity;
	enum blur_type blur_type;
	struct vec2 offset_texel;
	float threshold;
	struct vec4 glow_color_srgb;
	enum glow_position glow_position;

	// This frame's coverage of the corner brackets (or NULL).
	gs_texture_t *corner_mask;

	gs_eparam_t *param_glow_image;
	gs_eparam_t *param_glow_mask;
	gs_eparam_t *param_glow_fill_source;
	gs_eparam_t *param_glow_fill_color;
	gs_eparam_t *param_glow_intensity;
	gs_eparam_t *param_glow_fill_behind;
	gs_eparam_t *param_offset_texel;
	gs_eparam_t *param_threshold;
	gs_eparam_t *param_dither_size;
	gs_eparam_t *param_content_linear;
	gs_eparam_t *param_decode_output;
	gs_eparam_t *param_corner_mask;
	gs_eparam_t *param_corner_use;
	gs_eparam_t *param_corner_inner;
};
