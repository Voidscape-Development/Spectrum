#pragma once

#include <obs-module.h>
#include "blur/alpha-blur.h"
#include "defines.h"
#include <util/dstr.h>
#include "../common/obs-utils.h"
#include "../gradient/gradient.h"
#include "corners.h"

// Default glow color: white in ABGR
#define DEFAULT_COLOR_GLOW 0xFFFFFFFF
// Default shadow color: dark gray in ABGR
#define DEFAULT_COLOR_SHADOW 0xFF111111

#define GLOW_FILL_TYPE_COLOR_LABEL "StrokeFilter.ColorFill"
#define GLOW_FILL_TYPE_SOURCE_LABEL "StrokeFilter.SourceFill"
#define GLOW_FILL_TYPE_IMAGE_LABEL "StrokeFilter.ImageFill"
#define GLOW_FILL_TYPE_GRADIENT_LABEL "StrokeFilter.GradientFill"
#define GLOW_FILL_TYPE_GRADIENT_STRENGTH_LABEL "GlowFilter.GradientStrengthFill"
#define GLOW_GRADIENT_PREFIX "glow_gradient_"

enum glow_fill_type {
	GLOW_FILL_TYPE_COLOR = 1,
	GLOW_FILL_TYPE_SOURCE,
	GLOW_FILL_TYPE_IMAGE,
	GLOW_FILL_TYPE_GRADIENT,
	// The gradient colors the glow by its strength.
	GLOW_FILL_TYPE_GRADIENT_STRENGTH,
};

#define GLOW_POSITION_OUTER_LABEL "GlowFilter.PositionOuter"
#define SHADOW_POSITION_OUTER_LABEL "ShadowFilter.PositionOuter"
#define GLOW_POSITION_INNER_LABEL "GlowFilter.PositionInner"
#define SHADOW_POSITION_INNER_LABEL "ShadowFilter.PositionInner"

enum glow_position {
	GLOW_POSITION_OUTER = 1,
	GLOW_POSITION_INNER,
};

#define BLUR_TYPE_TRIANGULAR_LABEL "GlowShadowFilter.BlurType.Triangular"
#define BLUR_TYPE_DUAL_KAWASE_LABEL "GlowShadowFilter.BlurType.DualKawase"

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
	enum filter_type filter_type;
	obs_source_t *context;
	alpha_blur_data_t *alpha_blur_data;

	// The source to glow (source version only), and the fill source.
	struct source_ref input_ref;
	struct source_ref fill_ref;
	// Cached render targets for the two sources above.
	gs_texrender_t *source_texrender;
	gs_texrender_t *fill_texrender;
	// Gradient fill.
	gradient_t gradient;

	bool is_filter;
	bool is_source;

	// Effects
	gs_effect_t *effect_glow;

	// Render pipeline
	bool input_rendered;
	gs_texrender_t *input_texrender;
	bool output_rendered;
	gs_texrender_t *output_texrender;
	gs_texrender_t *alpha_mask_texrender;
	// Frame Buffers

	bool input_texture_generated;
	bool rendering;
	bool reload;
	bool rendered;
	// Result caching for static inputs: keep the last result until the
	// settings or size change (or every cache_refresh seconds).
	bool cache;
	float cache_refresh;
	float cache_timer;
	bool cache_valid;
	uint32_t cache_w, cache_h;

	uint32_t width;
	uint32_t height;
	// Color space of the current frame (see filter_working_space).
	enum gs_color_space working_space;
	uint32_t source_width;
	uint32_t source_height;

	// Parameters
	float glow_size;
	float intensity;
	bool ignore_source_border;
	bool fill;
	enum blur_type blur_type;
	struct vec2 offset_texel;
	float threshold;

	uint32_t pad_t;
	uint32_t pad_b;
	uint32_t pad_l;
	uint32_t pad_r;

	uint32_t padding_amount;
	// Draw the padding outside the source's bounds instead of growing the
	// source's reported size.
	bool overflow;

	uint32_t output_width;
	uint32_t output_height;

	struct vec2 mul_val;
	struct vec2 add_val;

	struct vec4 glow_color;
	struct vec4 glow_color_srgb;
	enum glow_fill_type fill_type;

	enum glow_position glow_position;

	// Corner brackets, and this frame's coverage of them (or NULL).
	struct corners corners;
	gs_texture_t *corner_mask;

	gs_eparam_t *param_glow_image;
	gs_eparam_t *param_glow_mask;
	gs_eparam_t *param_glow_fill_source;
	gs_eparam_t *param_glow_fill_color;
	gs_eparam_t *param_glow_intensity;
	gs_eparam_t *param_glow_fill_behind;
	gs_eparam_t *param_offset_texel;

	gs_eparam_t *param_mul_val;
	gs_eparam_t *param_add_val;

	gs_eparam_t *param_threshold;
};
