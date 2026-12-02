#pragma once

#include <obs-module.h>
#include "base-filter.h"
#include "color-adjustments.h"

#define SUPER_INFO \
	"<a href=\"https://en.wikipedia.org/wiki/Superformula/\">Click here for more information on the Superformula parameters</a>"

#define SHAPE_RECTANGLE 1
#define SHAPE_RECTANGLE_LABEL "MaskFilter.Shape.Rectangle"
#define SHAPE_CIRCLE 2
#define SHAPE_CIRCLE_LABEL "MaskFilter.Shape.Circle"
#define SHAPE_ELLIPSE 3
#define SHAPE_ELLIPSE_LABEL "MaskFilter.Shape.Ellipse"
#define SHAPE_POLYGON 4
#define SHAPE_POLYGON_LABEL "MaskFilter.Shape.Polygon"
#define SHAPE_STAR 5
#define SHAPE_STAR_LABEL "MaskFilter.Shape.Star"
#define SHAPE_HEART 6
#define SHAPE_HEART_LABEL "MaskFilter.Shape.Heart"
#define SHAPE_SUPERFORMULA 7
#define SHAPE_SUPERFORMULA_LABEL "MaskFilter.Shape.Superformula"

#define SHAPE_SUPER_SQUIRCLE 1
#define SHAPE_SUPER_SQUIRCLE_LABEL "MaskFilter.Shape.Superformula.Mode.Squircle"
#define SHAPE_SUPER_SUPERELLIPSE 2
#define SHAPE_SUPER_SUPERELLIPSE_LABEL "MaskFilter.Shape.Superformula.Mode.Superellipse"
#define SHAPE_SUPER_SUPERFORMULA 3
#define SHAPE_SUPER_SUPERFORMULA_LABEL "MaskFilter.Shape.Superformula.Mode.Superformula"

#define MASK_SCALE_PERCENT 1
#define MASK_SCALE_PERCENT_LABEL "MaskFilter.ScaleType.Percent"
#define MASK_SCALE_WIDTH 2
#define MASK_SCALE_WIDTH_LABEL "MaskFilter.ScaleType.Width"
#define MASK_SCALE_HEIGHT 3
#define MASK_SCALE_HEIGHT_LABEL "MaskFilter.ScaleType.Height"

#define MASK_CORNER_UNIFORM 1
#define MASK_CORNER_UNIFORM_LABEL "MaskFilter.CornerType.Uniform"
#define MASK_CORNER_CUSTOM 2
#define MASK_CORNER_CUSTOM_LABEL "MaskFilter.CornerType.Custom"

#define MASK_CORNER_STYLE_ROUND 1
#define MASK_CORNER_STYLE_ROUND_LABEL "MaskFilter.CornerStyle.Round"
#define MASK_CORNER_STYLE_SQUIRCLE 2
#define MASK_CORNER_STYLE_SQUIRCLE_LABEL "MaskFilter.CornerStyle.Squircle"
#define MASK_CORNER_STYLE_SLANT 3
#define MASK_CORNER_STYLE_SLANT_LABEL "MaskFilter.CornerStyle.Slant"

#define MASK_SHAPE_FEATHER_NONE 1
#define MASK_SHAPE_FEATHER_NONE_LABEL "MaskFilter.Shape.Feather.None"
#define MASK_SHAPE_FEATHER_INNER 2
#define MASK_SHAPE_FEATHER_INNER_LABEL "MaskFilter.Shape.Feather.Inner"
#define MASK_SHAPE_FEATHER_MIDDLE 3
#define MASK_SHAPE_FEATHER_MIDDLE_LABEL "MaskFilter.Shape.Feather.Middle"
#define MASK_SHAPE_FEATHER_OUTER 4
#define MASK_SHAPE_FEATHER_OUTER_LABEL "MaskFilter.Shape.Feather.Outer"

// One shape's effect and its uniforms. Uniforms a shader doesn't declare stay
// NULL and are skipped.
struct shape_effect {
	gs_effect_t *effect;

	// Shared by (most) shapes
	gs_eparam_t *uv_size;
	gs_eparam_t *mask_position;
	gs_eparam_t *global_position;
	gs_eparam_t *global_scale;
	gs_eparam_t *zoom;
	gs_eparam_t *alpha_zero;
	gs_eparam_t *invert;
	gs_eparam_t *feather_amount;
	gs_eparam_t *sin_rot; // "sin_theta" in the rectangle and superformula shaders
	gs_eparam_t *cos_rot; // "cos_theta" in the rectangle and superformula shaders
	gs_eparam_t *corner_radius;
	gs_eparam_t *corner_style;
	gs_eparam_t *squircle_exponent;
	color_adj_params_t adj;

	// Rectangle
	gs_eparam_t *width;
	gs_eparam_t *height;
	gs_eparam_t *aspect_ratio;
	gs_eparam_t *item_crop;
	gs_eparam_t *feather_shift;
	gs_eparam_t *aa_scale;
	// Circle, polygon, star
	gs_eparam_t *radius;
	// Ellipse
	gs_eparam_t *ellipse;
	// Polygon
	gs_eparam_t *num_sides;
	gs_eparam_t *theta;
	gs_eparam_t *theta_2;
	gs_eparam_t *theta_s;
	// Star
	gs_eparam_t *an;
	gs_eparam_t *en;
	gs_eparam_t *acs;
	gs_eparam_t *ecs;
	// Heart
	gs_eparam_t *size;
	// Superformula
	gs_eparam_t *a;
	gs_eparam_t *b;
	gs_eparam_t *m;
	gs_eparam_t *n1;
	gs_eparam_t *n2;
	gs_eparam_t *n3;
	gs_eparam_t *min_r;
};

struct mask_shape_data;
typedef struct mask_shape_data mask_shape_data_t;

struct mask_shape_data {
	// Indexed by shape type (SHAPE_RECTANGLE ... SHAPE_SUPERFORMULA).
	struct shape_effect effects[SHAPE_SUPERFORMULA + 1];

	float fWidth;
	float fHeight;

	// General Shape Parameters
	uint32_t mask_shape_type;
	struct vec2 mask_center;
	struct vec2 global_position;
	float global_scale;
	bool shape_relative;
	bool frame_check;
	uint32_t scale_type;
	uint32_t last_scale_type;
	uint32_t corner_radius_type;
	float feather_amount;
	float feather_shift;
	float shape_corner_radius;
	float shape_corner_style;
	float shape_squircle_exponent;
	bool invert_mask;

	// Parameters for rectangle mask
	float rectangle_width;
	float rectangle_height;
	float zoom;
	struct vec4 rectangle_corner_radius;
	struct vec4 rectangle_corner_style;
	float rectangle_squircle_exponent;

	// Parameters for circle mask
	float radius;

	// Parameters for Hexagon mask
	float rotation;
	float num_sides;
	float theta;
	struct vec2 theta_s;

	// Parameters for ellipse mask
	struct vec2 ellipse;

	// Parameters for star mask
	float star_outer_radius;
	float star_corner_radius;
	float an;
	float en;
	struct vec2 acs;
	struct vec2 ecs;

	// Parameters for Heart mask
	float heart_size;

	// Parameters for Superfunction mask
	float a;
	float b;
	float m;
	float n1;
	float n2;
	float n3;
	float min_r;
};

extern mask_shape_data_t *mask_shape_create();
extern void mask_shape_destroy(mask_shape_data_t *data);
extern void mask_shape_update(mask_shape_data_t *data, base_filter_data_t *base, obs_data_t *settings);
extern void mask_shape_defaults(obs_data_t *settings);
extern bool mask_shape_set_source_size(obs_data_t *settings, uint32_t width, uint32_t height);
extern void shape_mask_top_properties(obs_properties_t *props);
extern void shape_mask_bot_properties(obs_properties_t *props, obs_source_t *context, mask_shape_data_t *data);
extern void render_shape_mask(mask_shape_data_t *data, base_filter_data_t *base, color_adjustments_data_t *color_adj,
			      mask_shape_data_t *data_to, color_adjustments_data_t *color_adj_to, float f);
extern bool set_shape_settings_visibility(void *data, obs_properties_t *props, obs_property_t *p, obs_data_t *settings);
