#pragma once

#include <obs-module.h>
#include "defines.h"
#include <util/dstr.h>
#include "../common/obs-utils.h"
#include "../gradient/gradient.h"
#include "corners.h"

#define DEFAULT_COLOR 4294967295

#define STROKE_FILL_TYPE_COLOR_LABEL "StrokeFilter.ColorFill"
#define STROKE_FILL_TYPE_SOURCE_LABEL "StrokeFilter.SourceFill"
#define STROKE_FILL_TYPE_IMAGE_LABEL "StrokeFilter.ImageFill"
#define STROKE_FILL_TYPE_GRADIENT_LABEL "StrokeFilter.GradientFill"
#define STROKE_FILL_TYPE_GRADIENT_ACROSS_LABEL "StrokeFilter.GradientAcrossFill"
#define STROKE_GRADIENT_PREFIX "stroke_gradient_"

enum stroke_fill_type {
	STROKE_FILL_TYPE_COLOR = 1,
	STROKE_FILL_TYPE_SOURCE,
	STROKE_FILL_TYPE_IMAGE,
	STROKE_FILL_TYPE_GRADIENT,
	// The gradient runs across the stroke width (or contour falloff).
	STROKE_FILL_TYPE_GRADIENT_ACROSS,
};

#define STROKE_POSITION_OUTER_LABEL "StrokeFilter.StrokePositionOuter"
#define STROKE_POSITION_INNER_LABEL "StrokeFilter.StrokePositionInner"
#define STROKE_POSITION_OUTER_CONTOUR_LABEL \
	"StrokeFilter.StrokePositionOuterContour"
#define STROKE_POSITION_INNER_CONTOUR_LABEL \
	"StrokeFilter.StrokePositionInnerContour"

enum stroke_position {
	STROKE_POSITION_OUTER = 1,
	STROKE_POSITION_INNER,
	STROKE_POSITION_OUTER_CONTOUR,
	STROKE_POSITION_INNER_CONTOUR
};

#define STROKE_DASH_SOLID_LABEL "StrokeFilter.Dash.Solid"
#define STROKE_DASH_DASHED_LABEL "StrokeFilter.Dash.Dashed"
#define STROKE_DASH_DOTTED_LABEL "StrokeFilter.Dash.Dotted"
#define STROKE_DASH_CORNERS_LABEL "StrokeFilter.Dash.Corners"

enum stroke_dash_style {
	STROKE_DASH_SOLID = 0,
	STROKE_DASH_DASHED,
	STROKE_DASH_DOTTED,
	// Corner brackets only (see corners.h).
	STROKE_DASH_CORNERS,
};

enum stroke_dash_cap {
	STROKE_DASH_CAP_SQUARE = 0,
	STROKE_DASH_CAP_ROUND,
};

struct stroke_filter_data;
typedef struct stroke_filter_data stroke_filter_data_t;

struct stroke_filter_data {
	obs_source_t *context;

	// The source to stroke (source version only), and the fill source.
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
	gs_effect_t *effect_jump_flood_sdf;

	// Render pipeline
	bool input_rendered;
	gs_texrender_t *input_texrender;
	bool output_rendered;
	gs_texrender_t *output_texrender;
	// Frame Buffers
	// Jump flood ping-pong buffers (RG32F nearest edge point per pixel).
	gs_texrender_t *buffer_a;
	gs_texrender_t *buffer_b;
	// The finished distance field: one of the two buffers above, not owned.
	gs_texrender_t *distance_field;
	// Dashes: arc length along the contour (see jump-flood-common.effect).
	// Ping-pong state buffers and the finished field (RGBA32F, one texel
	// more than the source in each direction).
	gs_texrender_t *arc_a;
	gs_texrender_t *arc_b;
	gs_texrender_t *arc_field;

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
	// Set when a cached result's (animated) dashes must be drawn again.
	bool redraw_stroke;

	uint32_t width;
	uint32_t height;
	// Color space of the current frame (see filter_working_space).
	enum gs_color_space working_space;

	// Parameters
	float stroke_size;
	float stroke_offset;
	float stroke_distance;
	float contour_spacing;
	float contour_offset;
	float contour_falloff_start;
	float contour_falloff_end;
	float contour_spacing_power;

	// Dashes
	enum stroke_dash_style dash_style;
	float dash_length;
	float dash_gap;
	enum stroke_dash_cap dash_cap;
	float dash_offset;
	float dash_speed;
	double dash_time;
	struct corners corners;

	uint32_t pad_t;
	uint32_t pad_b;
	uint32_t pad_l;
	uint32_t pad_r;

	uint32_t padding_amount;
	// Draw the padding outside the source's bounds instead of growing the
	// source's reported size.
	bool overflow;

	uint32_t source_width;
	uint32_t source_height;

	uint32_t output_width;
	uint32_t output_height;

	bool ignore_source_border;
	bool fill;

	float jump_flood_threshold;

	struct vec4 stroke_color;

	enum stroke_fill_type fill_type;

	enum stroke_position stroke_position;

	struct vec2 mul_val;
	struct vec2 add_val;

	gs_eparam_t *param_jump_flood_threshold;
	gs_eparam_t *param_stroke_uv_size;
	gs_eparam_t *param_jump_flood_offset;
	gs_eparam_t *param_jump_flood_stroke_offset;
	gs_eparam_t *param_jump_flood_stroke_extent;
	gs_eparam_t *param_jump_flood_overlay;
	gs_eparam_t *param_jump_flood_stroke_color;
	gs_eparam_t *param_jump_flood_fill_source;
	gs_eparam_t *param_jump_flood_contour_offset;
	gs_eparam_t *param_jump_flood_contour_spacing;
	gs_eparam_t *param_jump_flood_contour_falloff_start;
	gs_eparam_t *param_jump_flood_contour_falloff_end;
	gs_eparam_t *param_jump_flood_contour_spacing_power;
	gs_eparam_t *param_distance_field;
	gs_eparam_t *param_infill;

	gs_eparam_t *param_mul_val;
	gs_eparam_t *param_add_val;

	// Callback Functions
	void (*video_render)(stroke_filter_data_t *filter);
	void (*load_effect)(stroke_filter_data_t *filter);
	void (*update)(stroke_filter_data_t *filter);
};
