#pragma once

#include "base.h"

#define DEFAULT_COLOR 4294967295

enum stroke_position {
	STROKE_POSITION_OUTER = 1,
	STROKE_POSITION_INNER,
	STROKE_POSITION_OUTER_CONTOUR,
	STROKE_POSITION_INNER_CONTOUR
};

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
	struct stroke_base base; // first (see base.h)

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

	// Set when a cached result's (animated) dashes must be drawn again.
	bool redraw_stroke;

	// Parameters
	float stroke_size;
	float stroke_offset;
	float contour_spacing;
	float contour_offset;
	float contour_falloff_start;
	float contour_falloff_end;
	float contour_spacing_power;
	float jump_flood_threshold;
	enum stroke_position stroke_position;

	// Dashes
	enum stroke_dash_style dash_style;
	float dash_length;
	float dash_gap;
	enum stroke_dash_cap dash_cap;
	float dash_offset;
	float dash_speed;
	double dash_time;

	gs_eparam_t *param_threshold;
	gs_eparam_t *param_overlay;
	gs_eparam_t *param_distance_field;
	gs_eparam_t *param_stroke_offset;
	gs_eparam_t *param_stroke_extent;
	gs_eparam_t *param_stroke_color;
	gs_eparam_t *param_fill_source;
	gs_eparam_t *param_contour_offset;
	gs_eparam_t *param_contour_spacing;
	gs_eparam_t *param_contour_falloff_start;
	gs_eparam_t *param_contour_falloff_end;
	gs_eparam_t *param_contour_spacing_power;
	gs_eparam_t *param_infill;
	gs_eparam_t *param_dash_enabled;
	gs_eparam_t *param_arc_field;
	gs_eparam_t *param_arc_size;
	gs_eparam_t *param_dash_period;
	gs_eparam_t *param_dash_length;
	gs_eparam_t *param_dash_round;
	gs_eparam_t *param_dash_phase;
};
