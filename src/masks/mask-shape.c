#include "mask-shape.h"
#include "obs-utils.h"

#include <stddef.h>

static bool recenter_button_clicked(obs_properties_t *props, obs_property_t *property, void *data);
static bool reset_size_button_clicked(obs_properties_t *props, obs_property_t *property, void *data);
static bool setting_feather_type_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings);
static bool setting_shape_type_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings);
static bool setting_shape_relative_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings);
static bool setting_corner_type_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings);
static bool setting_shape_corner_style_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings);
static bool setting_scale_type_modified(void *data, obs_properties_t *props, obs_property_t *p, obs_data_t *settings);
static bool setting_super_mode_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings);
static void update_super_formula(mask_shape_data_t *data, obs_data_t *settings);
static void shape_properties(obs_properties_t *props, obs_source_t *context, mask_shape_data_t *data);
static void rectangle_corner_radius_properties(obs_properties_t *props);
static obs_property_t *corner_style_list(obs_properties_t *props, const char *name, const char *label);
static void feather_properties(obs_properties_t *props);
static void scale_position_properties(obs_properties_t *props, obs_source_t *context, mask_shape_data_t *data);

static const char *const shape_effect_files[SHAPE_SUPERFORMULA + 1] = {
	[SHAPE_RECTANGLE] = "/shaders/masks/rectangular-mask.effect",
	[SHAPE_CIRCLE] = "/shaders/masks/circle-mask.effect",
	[SHAPE_ELLIPSE] = "/shaders/masks/ellipse-mask.effect",
	[SHAPE_POLYGON] = "/shaders/masks/polygon-mask.effect",
	[SHAPE_STAR] = "/shaders/masks/star-mask.effect",
	[SHAPE_HEART] = "/shaders/masks/heart-mask.effect",
	[SHAPE_SUPERFORMULA] = "/shaders/masks/superformula-mask.effect",
};

#define SHAPE_PARAM(name, field) {name, offsetof(struct shape_effect, field)}

static const struct {
	const char *name;
	size_t offset;
} shape_params[] = {
	SHAPE_PARAM("uv_size", uv_size),
	SHAPE_PARAM("mask_position", mask_position),
	SHAPE_PARAM("global_position", global_position),
	SHAPE_PARAM("global_scale", global_scale),
	SHAPE_PARAM("zoom", zoom),
	SHAPE_PARAM("alpha_zero", alpha_zero),
	SHAPE_PARAM("invert", invert),
	SHAPE_PARAM("feather_amount", feather_amount),
	SHAPE_PARAM("sin_rot", sin_rot),
	SHAPE_PARAM("sin_theta", sin_rot),
	SHAPE_PARAM("cos_rot", cos_rot),
	SHAPE_PARAM("cos_theta", cos_rot),
	SHAPE_PARAM("corner_radius", corner_radius),
	SHAPE_PARAM("corner_style", corner_style),
	SHAPE_PARAM("squircle_exponent", squircle_exponent),
	SHAPE_PARAM("width", width),
	SHAPE_PARAM("height", height),
	SHAPE_PARAM("aspect_ratio", aspect_ratio),
	SHAPE_PARAM("item_crop", item_crop),
	SHAPE_PARAM("feather_shift", feather_shift),
	SHAPE_PARAM("aa_scale", aa_scale),
	SHAPE_PARAM("radius", radius),
	SHAPE_PARAM("ellipse", ellipse),
	SHAPE_PARAM("num_sides", num_sides),
	SHAPE_PARAM("theta", theta),
	SHAPE_PARAM("theta_2", theta_2),
	SHAPE_PARAM("theta_s", theta_s),
	SHAPE_PARAM("an", an),
	SHAPE_PARAM("en", en),
	SHAPE_PARAM("acs", acs),
	SHAPE_PARAM("ecs", ecs),
	SHAPE_PARAM("size", size),
	SHAPE_PARAM("a", a),
	SHAPE_PARAM("b", b),
	SHAPE_PARAM("m", m),
	SHAPE_PARAM("n1", n1),
	SHAPE_PARAM("n2", n2),
	SHAPE_PARAM("n3", n3),
	SHAPE_PARAM("min_r", min_r),
};

static void load_shape_effect(struct shape_effect *se, const char *file)
{
	se->effect = load_shader_effect(NULL, file);
	color_adjustments_load_params(&se->adj, se->effect);
	if (!se->effect) {
		return;
	}
	for (size_t i = 0; i < OBS_COUNTOF(shape_params); i++) {
		gs_eparam_t **slot = (gs_eparam_t **)((char *)se + shape_params[i].offset);
		if (!*slot) {
			*slot = gs_effect_get_param_by_name(se->effect, shape_params[i].name);
		}
	}
}

mask_shape_data_t *mask_shape_create()
{
	mask_shape_data_t *data = bzalloc(sizeof(mask_shape_data_t));
	for (uint32_t type = SHAPE_RECTANGLE; type <= SHAPE_SUPERFORMULA; type++) {
		load_shape_effect(&data->effects[type], shape_effect_files[type]);
	}
	return data;
}

void mask_shape_destroy(mask_shape_data_t *data)
{
	obs_enter_graphics();
	for (uint32_t type = SHAPE_RECTANGLE; type <= SHAPE_SUPERFORMULA; type++) {
		gs_effect_destroy(data->effects[type].effect);
	}
	obs_leave_graphics();

	bfree(data);
}

static float mask_width(obs_data_t *settings)
{
	float num_sides = (float)obs_data_get_int(settings, "shape_num_sides");
	uint32_t mode = (uint32_t)obs_data_get_int(settings, "super_mode");

	switch ((uint32_t)obs_data_get_int(settings, "shape_type")) {
	case SHAPE_RECTANGLE:
		return (float)obs_data_get_double(settings, "rectangle_width");
	case SHAPE_CIRCLE:
		return (float)obs_data_get_double(settings, "circle_radius") * 2.0f;
	case SHAPE_ELLIPSE:
		return (float)obs_data_get_double(settings, "shape_ellipse_a") * 2.0f;
	case SHAPE_POLYGON:
		return (float)obs_data_get_double(settings, "circle_radius") * (float)cos(M_PI / num_sides) * 2.0f;
	case SHAPE_STAR:
		return (float)obs_data_get_double(settings, "shape_star_outer_radius") * 2.0f;
	case SHAPE_HEART:
		return (float)obs_data_get_double(settings, "heart_size");
	case SHAPE_SUPERFORMULA:
		return mode == SHAPE_SUPER_SQUIRCLE ? (float)obs_data_get_double(settings, "super_squircle_size")
						    : (float)obs_data_get_double(settings, "super_ellipse_width");
	}
	return 0.0f;
}

static float mask_height(obs_data_t *settings)
{
	float num_sides = (float)obs_data_get_int(settings, "shape_num_sides");
	uint32_t mode = (uint32_t)obs_data_get_int(settings, "shape_mode");

	switch ((uint32_t)obs_data_get_int(settings, "shape_type")) {
	case SHAPE_RECTANGLE:
		return (float)obs_data_get_double(settings, "rectangle_height");
	case SHAPE_CIRCLE:
		return (float)obs_data_get_double(settings, "circle_radius") * 2.0f;
	case SHAPE_ELLIPSE:
		return (float)obs_data_get_double(settings, "shape_ellipse_b") * 2.0f;
	case SHAPE_POLYGON:
		return (float)obs_data_get_double(settings, "circle_radius") * (float)cos(M_PI / num_sides) * 2.0f;
	case SHAPE_STAR:
		return (float)obs_data_get_double(settings, "shape_star_outer_radius") * 2.0f;
	case SHAPE_HEART:
		return (float)obs_data_get_double(settings, "heart_size");
	case SHAPE_SUPERFORMULA:
		return mode == SHAPE_SUPER_SQUIRCLE ? (float)obs_data_get_double(settings, "super_squircle_size")
						    : (float)obs_data_get_double(settings, "super_ellipse_height");
	}
	return 0.0f;
}

void mask_shape_update(mask_shape_data_t *data, base_filter_data_t *base, obs_data_t *settings)
{
	obs_source_t *target = obs_filter_get_target(base->context);
	uint32_t iWidth = obs_source_get_base_width(target);
	uint32_t iHeight = obs_source_get_base_height(target);

	data->mask_shape_type = (uint32_t)obs_data_get_int(settings, "shape_type");

	data->fWidth = (float)iWidth;
	data->fHeight = (float)iHeight;

	data->shape_relative = obs_data_get_bool(settings, "shape_relative");
	data->frame_check = obs_data_get_bool(settings, "shape_frame_check");
	data->invert_mask = obs_data_get_bool(settings, "shape_invert");
	data->mask_center.x = (float)obs_data_get_double(settings, "shape_center_x");
	data->mask_center.y = (float)obs_data_get_double(settings, "shape_center_y");
	data->global_position.x = (float)obs_data_get_double(settings, "position_x");
	data->global_position.y = (float)obs_data_get_double(settings, "position_y");
	data->global_scale = base->mask_effect == MASK_EFFECT_ALPHA && data->shape_relative
				     ? (float)obs_data_get_double(settings, "position_scale")
				     : 100.0f;

	data->zoom = base->mask_effect == MASK_EFFECT_ALPHA ? (float)obs_data_get_double(settings, "source_zoom")
							    : 100.0f;
	data->scale_type = (uint32_t)obs_data_get_int(settings, "scale_type");

	if (data->shape_relative) {
		if (base->mask_effect == MASK_EFFECT_ALPHA && data->scale_type == MASK_SCALE_WIDTH) {
			uint32_t sfMode = (uint32_t)obs_data_get_int(settings, "super_mode");
			bool isSuperForumula = data->mask_shape_type == SHAPE_SUPERFORMULA &&
					       sfMode == SHAPE_SUPER_SUPERFORMULA;
			float width = isSuperForumula ? data->fWidth : mask_width(settings);
			data->global_scale = 100.0f * data->global_scale / width;
		} else if (base->mask_effect == MASK_EFFECT_ALPHA && data->scale_type == MASK_SCALE_HEIGHT) {
			uint32_t sfMode = (uint32_t)obs_data_get_int(settings, "super_mode");
			bool isSuperForumula = data->mask_shape_type == SHAPE_SUPERFORMULA &&
					       sfMode == SHAPE_SUPER_SUPERFORMULA;
			float height = isSuperForumula ? data->fHeight : mask_height(settings);
			data->global_scale = 100.0f * data->global_scale / height;
		}
	} else {
		data->global_scale = 100.0f;
	}

	// Corner radii scale with the shape so Width/Height (fit) scaling keeps them proportional.
	const float shape_scale = data->global_scale / 100.0f;
	data->corner_radius_type = (uint32_t)obs_data_get_int(settings, "rectangle_corner_type");
	if (data->corner_radius_type == MASK_CORNER_UNIFORM) {
		float r = (float)obs_data_get_double(settings, "rectangle_corner_radius");
		vec4_set(&data->rectangle_corner_radius, r, r, r, r);
	} else {
		vec4_set(&data->rectangle_corner_radius,
			 (float)obs_data_get_double(settings, "rectangle_corner_radius_br"),
			 (float)obs_data_get_double(settings, "rectangle_corner_radius_tr"),
			 (float)obs_data_get_double(settings, "rectangle_corner_radius_bl"),
			 (float)obs_data_get_double(settings, "rectangle_corner_radius_tl"));
	}
	vec4_mulf(&data->rectangle_corner_radius, &data->rectangle_corner_radius, shape_scale);
	if (data->corner_radius_type == MASK_CORNER_UNIFORM) {
		float style = (float)obs_data_get_int(settings, "rectangle_corner_style");
		vec4_set(&data->rectangle_corner_style, style, style, style, style);
	} else {
		vec4_set(&data->rectangle_corner_style, (float)obs_data_get_int(settings, "rectangle_corner_style_br"),
			 (float)obs_data_get_int(settings, "rectangle_corner_style_tr"),
			 (float)obs_data_get_int(settings, "rectangle_corner_style_bl"),
			 (float)obs_data_get_int(settings, "rectangle_corner_style_tl"));
	}
	data->rectangle_squircle_exponent = (float)obs_data_get_double(settings, "rectangle_squircle_exponent");
	data->shape_corner_style = (float)obs_data_get_int(settings, "shape_corner_style");
	data->shape_squircle_exponent = (float)obs_data_get_double(settings, "shape_squircle_exponent");

	const double rotation = obs_data_get_double(settings, "shape_rotation");
	data->rotation = (float)(rotation * M_PI / 180.0f);

	data->num_sides = (float)obs_data_get_int(settings, "shape_num_sides");
	data->theta = M_PI / data->num_sides;
	data->theta_s.x = (float)cos(data->theta);
	data->theta_s.y = (float)sin(data->theta);

	const float radius =
		data->mask_shape_type == SHAPE_CIRCLE
			? (float)obs_data_get_double(settings, "circle_radius")
			: (float)obs_data_get_double(settings, "circle_radius") * (float)cos(M_PI / data->num_sides);

	data->radius = radius * shape_scale;

	data->ellipse.x = (float)obs_data_get_double(settings, "shape_ellipse_a");
	data->ellipse.y = (float)obs_data_get_double(settings, "shape_ellipse_b");

	update_super_formula(data, settings);

	data->feather_amount = (uint32_t)obs_data_get_int(settings, "shape_feather_type") == MASK_SHAPE_FEATHER_NONE
				       ? 0.0f
				       : (float)obs_data_get_double(settings, "shape_feather_amount");

	switch ((uint32_t)obs_data_get_int(settings, "shape_feather_type")) {
	case MASK_SHAPE_FEATHER_INNER:
		data->feather_shift = (float)data->feather_amount;
		break;
	case MASK_SHAPE_FEATHER_MIDDLE:
		data->feather_shift = (float)data->feather_amount / 2.0f;
		break;
	case MASK_SHAPE_FEATHER_OUTER:
	case MASK_SHAPE_FEATHER_NONE:
		data->feather_shift = 0.0f;
	}
	// Clamp so corners can't exceed the (feather-shrunk) shape and invert it.
	data->shape_corner_radius = fminf((float)obs_data_get_double(settings, "shape_corner_radius") * shape_scale,
					  fmaxf(data->radius - data->feather_shift, 0.0f));
	const float radius_shift = data->mask_shape_type == SHAPE_POLYGON
					   ? (data->feather_shift + data->shape_corner_radius)
					   : data->feather_shift;
	data->radius -= radius_shift;

	data->rectangle_width =
		(float)obs_data_get_double(settings, "rectangle_width") / 2.0f * data->global_scale / 100.0f -
		data->feather_shift;
	data->rectangle_height =
		(float)obs_data_get_double(settings, "rectangle_height") / 2.0f * data->global_scale / 100.0f -
		data->feather_shift;

	data->ellipse.x = (float)obs_data_get_double(settings, "shape_ellipse_a") / 2.0f * data->global_scale / 100.0f -
			  data->feather_shift;
	data->ellipse.y = (float)obs_data_get_double(settings, "shape_ellipse_b") / 2.0f * data->global_scale / 100.0f -
			  data->feather_shift;

	float star_inner_radius = (float)obs_data_get_double(settings, "shape_star_inner_radius");
	float points = (float)obs_data_get_int(settings, "shape_star_num_points");
	float ratio = 1.0f - star_inner_radius / 100.0f;
	float m = 2.0f + ratio * (points - 2.0f);
	data->an = M_PI / points;
	data->en = M_PI / m;
	data->acs.x = (float)cos(data->an);
	data->acs.y = (float)sin(data->an);
	data->ecs.x = (float)cos(data->en);
	data->ecs.y = (float)sin(data->en);

	const float star_size =
		(float)obs_data_get_double(settings, "shape_star_outer_radius") * shape_scale - data->feather_shift;
	const float heart_size = (float)obs_data_get_double(settings, "heart_size") * shape_scale - data->feather_shift;
	data->star_corner_radius = fminf((float)obs_data_get_double(settings, "star_corner_radius") * shape_scale,
					 fmaxf(data->mask_shape_type == SHAPE_HEART ? heart_size : star_size, 0.0f));
	data->star_outer_radius = star_size - data->star_corner_radius;
	data->heart_size = heart_size - data->star_corner_radius;
}

static void update_super_formula(mask_shape_data_t *data, obs_data_t *settings)
{
	int super_mode = (int)obs_data_get_int(settings, "super_mode");

	switch (super_mode) {
	case SHAPE_SUPER_SQUIRCLE:
		data->a = 0.5f * (float)obs_data_get_double(settings, "super_squircle_size") / data->fHeight;
		data->b = 0.5f * (float)obs_data_get_double(settings, "super_squircle_size") / data->fHeight;
		data->m = 4.0f;
		data->n1 = (float)obs_data_get_double(settings, "super_squircle_curvature");
		data->n2 = (float)obs_data_get_double(settings, "super_squircle_curvature");
		data->n3 = (float)obs_data_get_double(settings, "super_squircle_curvature");
		break;
	case SHAPE_SUPER_SUPERELLIPSE:
		data->a = 0.5f * (float)obs_data_get_double(settings, "super_ellipse_width") / data->fHeight;
		data->b = 0.5f * (float)obs_data_get_double(settings, "super_ellipse_height") / data->fHeight;
		data->m = 4.0f;
		data->n1 = (float)obs_data_get_double(settings, "super_ellipse_curvature");
		data->n2 = (float)obs_data_get_double(settings, "super_ellipse_curvature");
		data->n3 = (float)obs_data_get_double(settings, "super_ellipse_curvature");
		break;
	case SHAPE_SUPER_SUPERFORMULA:
		data->a = 0.5f * (float)obs_data_get_double(settings, "super_width");
		data->b = 0.5f * (float)obs_data_get_double(settings, "super_height");
		data->m = (float)obs_data_get_double(settings, "super_m");
		data->n1 = (float)obs_data_get_double(settings, "super_n1");
		data->n2 = (float)obs_data_get_double(settings, "super_n2");
		data->n3 = (float)obs_data_get_double(settings, "super_n3");
		break;
	}

	if (data->mask_shape_type == SHAPE_SUPERFORMULA) {
		float min_r = 1.e9f;
		for (float phi = 0.0f; phi < 6.2831853f; phi += 0.0062831853f) {
			float r = 1.0f / powf(powf(fabsf(cosf(data->m * phi / 4.0f)) / data->a, data->n2) +
						      powf(fabsf(sinf(data->m * phi / 4.0f)) / data->b, data->n3),
					      1.0f / data->n1);
			min_r = r < min_r ? r : min_r;
		}
		min_r *= 0.95f;
		data->min_r = min_r;
	}
}

void mask_shape_defaults(obs_data_t *settings)
{
	obs_data_set_default_int(settings, "shape_type", SHAPE_RECTANGLE);
	obs_data_set_default_bool(settings, "shape_frame_check", false);
	obs_data_set_default_double(settings, "shape_center_x", -1.e9);
	obs_data_set_default_double(settings, "shape_center_y", -1.e9);
	obs_data_set_default_double(settings, "shape_rotation", 0.0);
	obs_data_set_default_double(settings, "rectangle_width", 800.0);
	obs_data_set_default_double(settings, "rectangle_height", 600.0);
	obs_data_set_default_double(settings, "position_x", -1.e9);
	obs_data_set_default_double(settings, "position_y", -1.e9);
	obs_data_set_default_double(settings, "position_scale", 100.0);
	obs_data_set_default_double(settings, "mask_source_filter_multiplier", 1.0);
	obs_data_set_default_double(settings, "source_zoom", 100.0);
	obs_data_set_default_bool(settings, "shape_relative", false);
	obs_data_set_default_int(settings, "shape_num_sides", 6);
	obs_data_set_default_double(settings, "shape_corner_radius", 0.0);
	obs_data_set_default_double(settings, "shape_ellipse_a", 800.0);
	obs_data_set_default_double(settings, "shape_ellipse_b", 600.0);
	obs_data_set_default_int(settings, "shape_star_num_points", 5);
	obs_data_set_default_double(settings, "shape_star_outer_radius", 400.0);
	obs_data_set_default_double(settings, "shape_star_inner_radius", 50.0);
	obs_data_set_default_double(settings, "star_corner_radius", 0.0);
	obs_data_set_default_double(settings, "heart_size", 800.0);
	obs_data_set_default_double(settings, "circle_radius", 400.0);
	obs_data_set_default_int(settings, "scale_type", MASK_SCALE_PERCENT);
	obs_data_set_default_int(settings, "super_mode", SHAPE_SUPER_SQUIRCLE);
	obs_data_set_default_double(settings, "super_squircle_size", 800.0);
	obs_data_set_default_double(settings, "super_squircle_curvature", 3.0);
	obs_data_set_default_double(settings, "super_ellipse_width", 800.0);
	obs_data_set_default_double(settings, "super_ellipse_height", 600.0);
	obs_data_set_default_double(settings, "super_ellipse_curvature", 4.0);
	obs_data_set_default_double(settings, "super_width", 0.5);
	obs_data_set_default_double(settings, "super_height", 1.9);
	obs_data_set_default_double(settings, "super_m", 16.0);
	obs_data_set_default_double(settings, "super_n1", 0.5);
	obs_data_set_default_double(settings, "super_n2", 0.5);
	obs_data_set_default_double(settings, "super_n3", 16.0);
	obs_data_set_default_int(settings, "rectangle_corner_style", MASK_CORNER_STYLE_ROUND);
	obs_data_set_default_int(settings, "rectangle_corner_style_tl", MASK_CORNER_STYLE_ROUND);
	obs_data_set_default_int(settings, "rectangle_corner_style_tr", MASK_CORNER_STYLE_ROUND);
	obs_data_set_default_int(settings, "rectangle_corner_style_bl", MASK_CORNER_STYLE_ROUND);
	obs_data_set_default_int(settings, "rectangle_corner_style_br", MASK_CORNER_STYLE_ROUND);
	obs_data_set_default_double(settings, "rectangle_squircle_exponent", 4.0);
	obs_data_set_default_int(settings, "shape_corner_style", MASK_CORNER_STYLE_ROUND);
	obs_data_set_default_double(settings, "shape_squircle_exponent", 4.0);
}

// Sets the size settings of a shape type so it fills a width x height
// source. With only_unset, settings the user has already set are left alone.
static void set_shape_size(obs_data_t *settings, uint32_t shape_type, uint32_t super_mode, double width, double height,
			   bool only_unset)
{
	struct {
		const char *name;
		double value;
	} sizes[2] = {{NULL, 0.0}, {NULL, 0.0}};
	double min_dim = width < height ? width : height;

	switch (shape_type) {
	case SHAPE_RECTANGLE:
		sizes[0].name = "rectangle_width";
		sizes[0].value = width;
		sizes[1].name = "rectangle_height";
		sizes[1].value = height;
		break;
	case SHAPE_CIRCLE:
	case SHAPE_POLYGON:
		sizes[0].name = "circle_radius";
		sizes[0].value = min_dim / 2.0;
		break;
	case SHAPE_ELLIPSE:
		sizes[0].name = "shape_ellipse_a";
		sizes[0].value = width;
		sizes[1].name = "shape_ellipse_b";
		sizes[1].value = height;
		break;
	case SHAPE_STAR:
		sizes[0].name = "shape_star_outer_radius";
		sizes[0].value = min_dim / 2.0;
		break;
	case SHAPE_HEART:
		sizes[0].name = "heart_size";
		sizes[0].value = min_dim;
		break;
	case SHAPE_SUPERFORMULA:
		if (super_mode == SHAPE_SUPER_SQUIRCLE) {
			sizes[0].name = "super_squircle_size";
			sizes[0].value = min_dim;
		} else if (super_mode == SHAPE_SUPER_SUPERELLIPSE) {
			sizes[0].name = "super_ellipse_width";
			sizes[0].value = width;
			sizes[1].name = "super_ellipse_height";
			sizes[1].value = height;
		}
		break;
	}

	for (size_t i = 0; i < 2; i++) {
		if (sizes[i].name && !(only_unset && obs_data_has_user_value(settings, sizes[i].name))) {
			obs_data_set_double(settings, sizes[i].name, sizes[i].value);
		}
	}
}

// Sizes every shape to fill the source unless the user already set its
// size. Returns true once the source size is known.
bool mask_shape_set_source_size(obs_data_t *settings, uint32_t width, uint32_t height)
{
	if (width == 0 || height == 0) {
		return false;
	}
	const uint32_t shape_types[] = {SHAPE_RECTANGLE, SHAPE_CIRCLE, SHAPE_ELLIPSE, SHAPE_STAR, SHAPE_HEART};
	for (size_t i = 0; i < OBS_COUNTOF(shape_types); i++) {
		set_shape_size(settings, shape_types[i], 0, (double)width, (double)height, true);
	}
	set_shape_size(settings, SHAPE_SUPERFORMULA, SHAPE_SUPER_SQUIRCLE, (double)width, (double)height, true);
	set_shape_size(settings, SHAPE_SUPERFORMULA, SHAPE_SUPER_SUPERELLIPSE, (double)width, (double)height, true);
	return true;
}

void shape_mask_top_properties(obs_properties_t *props)
{
	obs_property_t *shape_type_list = obs_properties_add_list(
		props, "shape_type", obs_module_text("MaskFilter.Shape"), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);

	obs_property_list_add_int(shape_type_list, obs_module_text(SHAPE_RECTANGLE_LABEL), SHAPE_RECTANGLE);
	obs_property_list_add_int(shape_type_list, obs_module_text(SHAPE_CIRCLE_LABEL), SHAPE_CIRCLE);
	obs_property_list_add_int(shape_type_list, obs_module_text(SHAPE_ELLIPSE_LABEL), SHAPE_ELLIPSE);
	obs_property_list_add_int(shape_type_list, obs_module_text(SHAPE_POLYGON_LABEL), SHAPE_POLYGON);
	obs_property_list_add_int(shape_type_list, obs_module_text(SHAPE_STAR_LABEL), SHAPE_STAR);
	obs_property_list_add_int(shape_type_list, obs_module_text(SHAPE_HEART_LABEL), SHAPE_HEART);
	obs_property_list_add_int(shape_type_list, obs_module_text(SHAPE_SUPERFORMULA_LABEL), SHAPE_SUPERFORMULA);

	obs_property_set_modified_callback(shape_type_list, setting_shape_type_modified);

	obs_properties_add_bool(props, "shape_frame_check", obs_module_text("MaskFilter.Shape.FrameCheck"));
}

void shape_mask_bot_properties(obs_properties_t *props, obs_source_t *context, mask_shape_data_t *data)
{
	shape_properties(props, context, data);
	obs_property_t *shape_relative =
		obs_properties_add_bool(props, "shape_relative", obs_module_text("MaskFilter.Shape.Relative"));

	obs_property_set_modified_callback(shape_relative, setting_shape_relative_modified);
	scale_position_properties(props, context, data);
}

static void shape_properties(obs_properties_t *props, obs_source_t *context, mask_shape_data_t *data)
{
	UNUSED_PARAMETER(data);
	obs_properties_t *source_rect_mask_group = obs_properties_create();
	obs_property_t *p;

	obs_properties_t *mask_geometry_group = obs_properties_create();
	char label[255];

	label_indent(label, obs_module_text("MaskFilter.Shape.Invert"));
	obs_properties_add_bool(mask_geometry_group, "shape_invert", label);

	label_indent(label, obs_module_text("MaskFilter.Shape.Center.X"));
	p = obs_properties_add_float_slider(mask_geometry_group, "shape_center_x", label, -2000.0, 6000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Center.Y"));
	p = obs_properties_add_float_slider(mask_geometry_group, "shape_center_y", label, -2000.0, 6000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.RecenterButton"));
	p = obs_properties_add_button2(mask_geometry_group, "recenter_mask_button", label, recenter_button_clicked,
				       context);

	label_indent(label, obs_module_text("MaskFilter.Shape.ResetSizeButton"));
	p = obs_properties_add_button2(mask_geometry_group, "reset_size_button", label, reset_size_button_clicked,
				       context);

	label_indent(label, obs_module_text("MaskFilter.Shape.Rotation"));
	p = obs_properties_add_float_slider(mask_geometry_group, "shape_rotation", label, -360.0, 360.0, 1.0);
	obs_property_float_set_suffix(p, "deg");

	label_indent(label, obs_module_text("MaskFilter.Shape.NumSides"));
	p = obs_properties_add_int_slider(mask_geometry_group, "shape_num_sides", label, 3, 100, 1);

	label_indent(label, obs_module_text("MaskFilter.Shape.Rectangle.Width"));
	p = obs_properties_add_float_slider(mask_geometry_group, "rectangle_width", label, -2000.0, 6000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Rectangle.Height"));
	p = obs_properties_add_float_slider(mask_geometry_group, "rectangle_height", label, -2000.0, 6000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Circle.Radius"));
	p = obs_properties_add_float_slider(mask_geometry_group, "circle_radius", label, 0.0, 6000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Ellipse.Width"));
	p = obs_properties_add_float_slider(mask_geometry_group, "shape_ellipse_a", label, 0.0, 6000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Ellipse.Height"));
	p = obs_properties_add_float_slider(mask_geometry_group, "shape_ellipse_b", label, 0.0, 6000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Star.NumPoints"));
	p = obs_properties_add_int_slider(mask_geometry_group, "shape_star_num_points", label, 3, 100, 1);

	label_indent(label, obs_module_text("MaskFilter.Shape.Star.OuterRadius"));
	p = obs_properties_add_float_slider(mask_geometry_group, "shape_star_outer_radius", label, 0.0, 2500.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Star.InnerRadius"));
	p = obs_properties_add_float_slider(mask_geometry_group, "shape_star_inner_radius", label, 0.0, 100.0, 0.1);
	obs_property_float_set_suffix(p, "%");

	label_indent(label, obs_module_text("MaskFilter.Shape.CornerRadius"));
	p = obs_properties_add_float_slider(mask_geometry_group, "shape_corner_radius", label, 0.0, 1000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.CornerRadius"));
	p = obs_properties_add_float_slider(mask_geometry_group, "star_corner_radius", label, 0.0, 1000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.CornerStyle"));
	p = corner_style_list(mask_geometry_group, "shape_corner_style", label);
	obs_property_set_modified_callback(p, setting_shape_corner_style_modified);

	label_indent(label, obs_module_text("MaskFilter.CornerStyle.Smoothness"));
	p = obs_properties_add_float_slider(mask_geometry_group, "shape_squircle_exponent", label, 1.0, 20.0, 0.1);

	label_indent(label, obs_module_text("MaskFilter.Shape.Heart.Size"));
	p = obs_properties_add_float_slider(mask_geometry_group, "heart_size", label, 0.0, 6000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Superformula.Mode"));
	p = obs_properties_add_list(mask_geometry_group, "super_mode", label, OBS_COMBO_TYPE_LIST,
				    OBS_COMBO_FORMAT_INT);

	obs_property_list_add_int(p, obs_module_text(SHAPE_SUPER_SQUIRCLE_LABEL), SHAPE_SUPER_SQUIRCLE);
	obs_property_list_add_int(p, obs_module_text(SHAPE_SUPER_SUPERELLIPSE_LABEL), SHAPE_SUPER_SUPERELLIPSE);
	obs_property_list_add_int(p, obs_module_text(SHAPE_SUPER_SUPERFORMULA_LABEL), SHAPE_SUPER_SUPERFORMULA);

	obs_property_set_modified_callback(p, setting_super_mode_modified);

	obs_properties_add_text(mask_geometry_group, "super_info", SUPER_INFO, OBS_TEXT_INFO);

	// Squircle
	label_indent(label, obs_module_text("MaskFilter.Shape.Superformula.SquircleSize"));
	p = obs_properties_add_float_slider(mask_geometry_group, "super_squircle_size", label, 0.0, 15000.0, 1.0);

	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Superformula.Curvature"));
	p = obs_properties_add_float_slider(mask_geometry_group, "super_squircle_curvature", label, 0.0, 50.0, 0.001);

	label_indent(label, obs_module_text("MaskFilter.Shape.Superformula.EllipseWidth"));
	p = obs_properties_add_float_slider(mask_geometry_group, "super_ellipse_width", label, 0.0, 15000.0, 1.0);

	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Superformula.EllipseHeight"));
	p = obs_properties_add_float_slider(mask_geometry_group, "super_ellipse_height", label, 0.0, 15000.0, 1.0);

	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Superformula.Curvature"));
	p = obs_properties_add_float_slider(mask_geometry_group, "super_ellipse_curvature", label, 0.0, 50.0, 0.001);

	label_indent(label, obs_module_text("MaskFilter.Shape.Superformula.Width"));
	p = obs_properties_add_float_slider(mask_geometry_group, "super_width", label, 0.0, 5.0, 0.001);

	label_indent(label, obs_module_text("MaskFilter.Shape.Superformula.Height"));
	p = obs_properties_add_float_slider(mask_geometry_group, "super_height", label, 0.0, 5.0, 0.001);

	label_indent(label, obs_module_text("MaskFilter.Shape.Superformula.m"));
	p = obs_properties_add_float_slider(mask_geometry_group, "super_m", label, 0.0, 50.0, 0.01);

	label_indent(label, obs_module_text("MaskFilter.Shape.Superformula.n1"));
	p = obs_properties_add_float_slider(mask_geometry_group, "super_n1", label, 0.0, 50.0, 0.01);

	label_indent(label, obs_module_text("MaskFilter.Shape.Superformula.n2"));
	p = obs_properties_add_float_slider(mask_geometry_group, "super_n2", label, 0.0, 50.0, 0.01);

	label_indent(label, obs_module_text("MaskFilter.Shape.Superformula.n3"));
	p = obs_properties_add_float_slider(mask_geometry_group, "super_n3", label, 0.0, 50.0, 0.01);

	label_indent(label, obs_module_text("MaskFilter.Shape.SourceZoom"));
	p = obs_properties_add_float_slider(mask_geometry_group, "source_zoom", label, 1.0, 5000.0, 1.0);
	obs_property_float_set_suffix(p, "%");

	obs_properties_add_group(source_rect_mask_group, "mask_geometry_group",
				 obs_module_text("MaskFilter.Shape.MaskGeometry"), OBS_GROUP_NORMAL,
				 mask_geometry_group);

	rectangle_corner_radius_properties(source_rect_mask_group);
	feather_properties(source_rect_mask_group);

	obs_properties_add_group(props, "rectangle_source_group",
				 obs_module_text("MaskFilter.Shape.Rectangle.SourceGroup"), OBS_GROUP_NORMAL,
				 source_rect_mask_group);
}

static void feather_properties(obs_properties_t *props)
{
	obs_property_t *p;
	obs_properties_t *shape_feather_group = obs_properties_create();

	char label[255];
	label_indent(label, obs_module_text("MaskFilter.Shape.Feather.Type"));
	obs_property_t *feather_type = obs_properties_add_list(shape_feather_group, "shape_feather_type", label,
							       OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);

	obs_property_list_add_int(feather_type, obs_module_text(MASK_SHAPE_FEATHER_NONE_LABEL),
				  MASK_SHAPE_FEATHER_NONE);
	obs_property_list_add_int(feather_type, obs_module_text(MASK_SHAPE_FEATHER_INNER_LABEL),
				  MASK_SHAPE_FEATHER_INNER);
	obs_property_list_add_int(feather_type, obs_module_text(MASK_SHAPE_FEATHER_MIDDLE_LABEL),
				  MASK_SHAPE_FEATHER_MIDDLE);
	obs_property_list_add_int(feather_type, obs_module_text(MASK_SHAPE_FEATHER_OUTER_LABEL),
				  MASK_SHAPE_FEATHER_OUTER);

	obs_property_set_modified_callback(feather_type, setting_feather_type_modified);

	label_indent(label, obs_module_text("MaskFilter.Shape.Feather.Amount"));
	p = obs_properties_add_float_slider(shape_feather_group, "shape_feather_amount", label, 0.0, 500.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	obs_properties_add_group(props, "shape_feather_group", obs_module_text("MaskFilter.Shape.Feather.Group"),
				 OBS_GROUP_NORMAL, shape_feather_group);
}

static void rectangle_corner_radius_properties(obs_properties_t *props)
{
	obs_property_t *p;
	obs_properties_t *corner_radius_group = obs_properties_create();

	char label[255];
	label_indent(label, obs_module_text("MaskFilter.Shape.Rectangle.CornerRadius"));
	obs_property_t *corner_type_list = obs_properties_add_list(corner_radius_group, "rectangle_corner_type", label,
								   OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);

	obs_property_list_add_int(corner_type_list, obs_module_text(MASK_CORNER_UNIFORM_LABEL), MASK_CORNER_UNIFORM);
	obs_property_list_add_int(corner_type_list, obs_module_text(MASK_CORNER_CUSTOM_LABEL), MASK_CORNER_CUSTOM);

	obs_property_set_modified_callback(corner_type_list, setting_corner_type_modified);

	label_indent(label, obs_module_text(""));
	p = obs_properties_add_float_slider(corner_radius_group, "rectangle_corner_radius", label, 0.0, 1000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.CornerStyle"));
	p = corner_style_list(corner_radius_group, "rectangle_corner_style", label);
	obs_property_set_modified_callback(p, setting_corner_type_modified);

	label_indent(label, obs_module_text("MaskFilter.Shape.Rectangle.CornerRadius.TopLeft"));
	p = obs_properties_add_float_slider(corner_radius_group, "rectangle_corner_radius_tl", label, 0.0, 1000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Rectangle.CornerStyle.TopLeft"));
	p = corner_style_list(corner_radius_group, "rectangle_corner_style_tl", label);
	obs_property_set_modified_callback(p, setting_corner_type_modified);

	label_indent(label, obs_module_text("MaskFilter.Shape.Rectangle.CornerRadius.TopRight"));
	p = obs_properties_add_float_slider(corner_radius_group, "rectangle_corner_radius_tr", label, 0.0, 1000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Rectangle.CornerStyle.TopRight"));
	p = corner_style_list(corner_radius_group, "rectangle_corner_style_tr", label);
	obs_property_set_modified_callback(p, setting_corner_type_modified);

	label_indent(label, obs_module_text("MaskFilter.Shape.Rectangle.CornerRadius.BottomLeft"));
	p = obs_properties_add_float_slider(corner_radius_group, "rectangle_corner_radius_bl", label, 0.0, 1000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Rectangle.CornerStyle.BottomLeft"));
	p = corner_style_list(corner_radius_group, "rectangle_corner_style_bl", label);
	obs_property_set_modified_callback(p, setting_corner_type_modified);

	label_indent(label, obs_module_text("MaskFilter.Shape.Rectangle.CornerRadius.BottomRight"));
	p = obs_properties_add_float_slider(corner_radius_group, "rectangle_corner_radius_br", label, 0.0, 1000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	label_indent(label, obs_module_text("MaskFilter.Shape.Rectangle.CornerStyle.BottomRight"));
	p = corner_style_list(corner_radius_group, "rectangle_corner_style_br", label);
	obs_property_set_modified_callback(p, setting_corner_type_modified);

	label_indent(label, obs_module_text("MaskFilter.CornerStyle.Smoothness"));
	p = obs_properties_add_float_slider(corner_radius_group, "rectangle_squircle_exponent", label, 1.0, 20.0, 0.1);

	obs_properties_add_group(props, "rectangle_rounded_corners_group",
				 obs_module_text("MaskFilter.Shape.Rectangle.CornerRadius.CustomGroup"),
				 OBS_GROUP_NORMAL, corner_radius_group);
}

static obs_property_t *corner_style_list(obs_properties_t *props, const char *name, const char *label)
{
	obs_property_t *p = obs_properties_add_list(props, name, label, OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(p, obs_module_text(MASK_CORNER_STYLE_ROUND_LABEL), MASK_CORNER_STYLE_ROUND);
	obs_property_list_add_int(p, obs_module_text(MASK_CORNER_STYLE_SQUIRCLE_LABEL), MASK_CORNER_STYLE_SQUIRCLE);
	obs_property_list_add_int(p, obs_module_text(MASK_CORNER_STYLE_SLANT_LABEL), MASK_CORNER_STYLE_SLANT);
	return p;
}

static void scale_position_properties(obs_properties_t *props, obs_source_t *context, mask_shape_data_t *data)
{
	obs_property_t *p;
	obs_properties_t *scale_position_group = obs_properties_create();

	p = obs_properties_add_float_slider(scale_position_group, "position_x",
					    obs_module_text("MaskFilter.Shape.Position.X"), -2000.0, 6000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	p = obs_properties_add_float_slider(scale_position_group, "position_y",
					    obs_module_text("MaskFilter.Shape.Position.Y"), -2000.0, 6000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	obs_property_t *scale_type_list = obs_properties_add_list(scale_position_group, "scale_type",
								  obs_module_text("MaskFilter.ScaleType"),
								  OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);

	obs_property_list_add_int(scale_type_list, obs_module_text(MASK_SCALE_PERCENT_LABEL), MASK_SCALE_PERCENT);
	obs_property_list_add_int(scale_type_list, obs_module_text(MASK_SCALE_WIDTH_LABEL), MASK_SCALE_WIDTH);
	obs_property_list_add_int(scale_type_list, obs_module_text(MASK_SCALE_HEIGHT_LABEL), MASK_SCALE_HEIGHT);

	obs_property_set_modified_callback2(scale_type_list, setting_scale_type_modified, data);
	uint32_t type = MASK_SCALE_PERCENT;
	if (context) {
		obs_data_t *settings = obs_source_get_settings(context);
		type = (uint32_t)obs_data_get_int(settings, "scale_type");
		obs_data_release(settings);
	}

	float scale_max = type == MASK_SCALE_PERCENT ? 10000.0f : 1920.0f;

	p = obs_properties_add_float_slider(scale_position_group, "position_scale",
					    obs_module_text("MaskFilter.Shape.Position.Scale"), 1.0, scale_max, 0.1);

	obs_property_float_set_suffix(p, type == MASK_SCALE_PERCENT ? "%" : "px");

	obs_properties_add_group(props, "scale_position_group", obs_module_text("MaskFilter.Shape.ScalePosition"),
				 OBS_GROUP_NORMAL, scale_position_group);
}

bool set_shape_settings_visibility(void *data, obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	setting_feather_type_modified(props, p, settings);
	setting_shape_type_modified(props, p, settings);
	setting_shape_relative_modified(props, p, settings);
	setting_corner_type_modified(props, p, settings);
	setting_scale_type_modified(data, props, p, settings);
	return true;
}

static bool recenter_button_clicked(obs_properties_t *props, obs_property_t *property, void *data)
{
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(property);
	obs_source_t *source = (obs_source_t *)data;
	obs_data_t *settings = obs_source_get_settings(source);
	double width = (double)obs_source_get_width(source);
	double height = (double)obs_source_get_height(source);
	obs_data_set_double(settings, "shape_center_x", width / 2.0);
	obs_data_set_double(settings, "shape_center_y", height / 2.0);
	obs_source_update(source, settings);
	obs_data_release(settings);
	return true;
}

static bool reset_size_button_clicked(obs_properties_t *props, obs_property_t *property, void *data)
{
	UNUSED_PARAMETER(props);
	UNUSED_PARAMETER(property);
	obs_source_t *source = (obs_source_t *)data;
	obs_data_t *settings = obs_source_get_settings(source);
	double width = (double)obs_source_get_width(source);
	double height = (double)obs_source_get_height(source);
	if (width > 0.0 && height > 0.0) {
		set_shape_size(settings, (uint32_t)obs_data_get_int(settings, "shape_type"),
			       (uint32_t)obs_data_get_int(settings, "super_mode"), width, height, false);
		obs_source_update(source, settings);
	}
	obs_data_release(settings);
	return true;
}

static bool setting_feather_type_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	if ((uint32_t)obs_data_get_int(settings, "mask_type") != MASK_TYPE_SHAPE) {
		return false;
	}
	int feather_type = (int)obs_data_get_int(settings, "shape_feather_type");
	switch (feather_type) {
	case MASK_SHAPE_FEATHER_NONE:
		setting_visibility("shape_feather_amount", false, props);
		break;
	case MASK_SHAPE_FEATHER_INNER:
	case MASK_SHAPE_FEATHER_MIDDLE:
	case MASK_SHAPE_FEATHER_OUTER:
		setting_visibility("shape_feather_amount", true, props);
		break;
	}

	return true;
}

#define SHAPE_BIT(type) (1u << (type))
#define ALL_SHAPES                                                                                       \
	(SHAPE_BIT(SHAPE_RECTANGLE) | SHAPE_BIT(SHAPE_CIRCLE) | SHAPE_BIT(SHAPE_ELLIPSE) |               \
	 SHAPE_BIT(SHAPE_POLYGON) | SHAPE_BIT(SHAPE_STAR) | SHAPE_BIT(SHAPE_HEART) |                      \
	 SHAPE_BIT(SHAPE_SUPERFORMULA))

// The geometry properties each shape type shows.
static const struct {
	const char *name;
	uint32_t shapes;
} shape_type_props[] = {
	{"rectangle_width", SHAPE_BIT(SHAPE_RECTANGLE)},
	{"rectangle_height", SHAPE_BIT(SHAPE_RECTANGLE)},
	{"rectangle_rounded_corners_group", SHAPE_BIT(SHAPE_RECTANGLE)},
	{"circle_radius", SHAPE_BIT(SHAPE_CIRCLE) | SHAPE_BIT(SHAPE_POLYGON)},
	{"shape_ellipse_a", SHAPE_BIT(SHAPE_ELLIPSE)},
	{"shape_ellipse_b", SHAPE_BIT(SHAPE_ELLIPSE)},
	{"shape_num_sides", SHAPE_BIT(SHAPE_POLYGON)},
	{"shape_corner_radius", SHAPE_BIT(SHAPE_POLYGON)},
	{"shape_star_num_points", SHAPE_BIT(SHAPE_STAR)},
	{"shape_star_outer_radius", SHAPE_BIT(SHAPE_STAR)},
	{"shape_star_inner_radius", SHAPE_BIT(SHAPE_STAR)},
	{"star_corner_radius", SHAPE_BIT(SHAPE_STAR) | SHAPE_BIT(SHAPE_HEART)},
	{"heart_size", SHAPE_BIT(SHAPE_HEART)},
	{"shape_rotation", ALL_SHAPES & ~SHAPE_BIT(SHAPE_CIRCLE)},
	{"shape_feather_group", ALL_SHAPES & ~SHAPE_BIT(SHAPE_SUPERFORMULA)},
	{"super_mode", SHAPE_BIT(SHAPE_SUPERFORMULA)},
};

static bool setting_shape_type_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	if ((uint32_t)obs_data_get_int(settings, "mask_type") != MASK_TYPE_SHAPE) {
		return false;
	}
	const uint32_t shape_type = (uint32_t)obs_data_get_int(settings, "shape_type");
	const uint32_t shape_bit = shape_type <= SHAPE_SUPERFORMULA ? SHAPE_BIT(shape_type) : 0;
	const bool alpha = obs_data_get_int(settings, "mask_effect") == MASK_EFFECT_ALPHA;
	const bool relative = obs_data_get_bool(settings, "shape_relative");

	for (size_t i = 0; i < OBS_COUNTOF(shape_type_props); i++) {
		setting_visibility(shape_type_props[i].name, (shape_type_props[i].shapes & shape_bit) != 0, props);
	}
	setting_super_mode_modified(props, p, settings);

	setting_visibility("source_zoom", alpha, props);
	obs_property_t *group = obs_properties_get(props, "rectangle_source_group");
	const char *group_name = alpha && relative ? obs_module_text("MaskFilter.Shape.Rectangle.SourceGroup")
				 : alpha           ? obs_module_text("MaskFilter.Shape.Rectangle.MaskGeometryGroup")
						   : obs_module_text("MaskFilter.Shape.Rectangle.GeometryGroup");
	obs_property_set_description(group, group_name);
	setting_visibility("shape_relative", alpha, props);
	setting_shape_corner_style_modified(props, p, settings);
	return true;
}

// The superformula properties each super mode shows.
static const struct {
	const char *name;
	int64_t mode;
} super_mode_props[] = {
	{"super_squircle_size", SHAPE_SUPER_SQUIRCLE},
	{"super_squircle_curvature", SHAPE_SUPER_SQUIRCLE},
	{"super_ellipse_width", SHAPE_SUPER_SUPERELLIPSE},
	{"super_ellipse_height", SHAPE_SUPER_SUPERELLIPSE},
	{"super_ellipse_curvature", SHAPE_SUPER_SUPERELLIPSE},
	{"super_info", SHAPE_SUPER_SUPERFORMULA},
	{"super_width", SHAPE_SUPER_SUPERFORMULA},
	{"super_height", SHAPE_SUPER_SUPERFORMULA},
	{"super_m", SHAPE_SUPER_SUPERFORMULA},
	{"super_n1", SHAPE_SUPER_SUPERFORMULA},
	{"super_n2", SHAPE_SUPER_SUPERFORMULA},
	{"super_n3", SHAPE_SUPER_SUPERFORMULA},
};

// Shows the selected super mode's properties, only while the shape is a
// superformula: OBS runs this callback on every properties refresh.
static bool setting_super_mode_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	if ((uint32_t)obs_data_get_int(settings, "mask_type") != MASK_TYPE_SHAPE) {
		return false;
	}
	const int64_t mode = obs_data_get_int(settings, "shape_type") == SHAPE_SUPERFORMULA
				     ? obs_data_get_int(settings, "super_mode")
				     : 0;
	for (size_t i = 0; i < OBS_COUNTOF(super_mode_props); i++) {
		setting_visibility(super_mode_props[i].name, super_mode_props[i].mode == mode, props);
	}
	return true;
}

static bool setting_shape_relative_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	uint32_t mask_type = (uint32_t)obs_data_get_int(settings, "mask_type");
	if (mask_type != MASK_TYPE_SHAPE) {
		return false;
	}
	bool relative = obs_data_get_bool(settings, "shape_relative");
	uint32_t mask_effect = (uint32_t)obs_data_get_int(settings, "mask_effect");
	if (relative && mask_effect == MASK_EFFECT_ALPHA) {
		setting_visibility("scale_position_group", true, props);
	} else {
		setting_visibility("scale_position_group", false, props);
	}
	setting_shape_type_modified(props, p, settings);
	return true;
}

static bool setting_corner_type_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	if ((uint32_t)obs_data_get_int(settings, "mask_type") != MASK_TYPE_SHAPE) {
		return false;
	}
	int corner_type = (int)obs_data_get_int(settings, "rectangle_corner_type");
	const char *custom_styles[] = {"rectangle_corner_style_tl", "rectangle_corner_style_tr",
				       "rectangle_corner_style_bl", "rectangle_corner_style_br"};
	bool squircle = false;
	switch (corner_type) {
	case MASK_CORNER_UNIFORM:
		setting_visibility("rectangle_corner_radius", true, props);
		setting_visibility("rectangle_corner_radius_tl", false, props);
		setting_visibility("rectangle_corner_radius_tr", false, props);
		setting_visibility("rectangle_corner_radius_bl", false, props);
		setting_visibility("rectangle_corner_radius_br", false, props);
		setting_visibility("rectangle_corner_style", true, props);
		for (size_t i = 0; i < OBS_COUNTOF(custom_styles); i++) {
			setting_visibility(custom_styles[i], false, props);
		}
		squircle = obs_data_get_int(settings, "rectangle_corner_style") == MASK_CORNER_STYLE_SQUIRCLE;
		break;
	case MASK_CORNER_CUSTOM:
		setting_visibility("rectangle_corner_radius", false, props);
		setting_visibility("rectangle_corner_radius_tl", true, props);
		setting_visibility("rectangle_corner_radius_tr", true, props);
		setting_visibility("rectangle_corner_radius_bl", true, props);
		setting_visibility("rectangle_corner_radius_br", true, props);
		setting_visibility("rectangle_corner_style", false, props);
		for (size_t i = 0; i < OBS_COUNTOF(custom_styles); i++) {
			setting_visibility(custom_styles[i], true, props);
			squircle = squircle ||
				   obs_data_get_int(settings, custom_styles[i]) == MASK_CORNER_STYLE_SQUIRCLE;
		}
		break;
	default:
		return false;
	}
	setting_visibility("rectangle_squircle_exponent", squircle, props);
	return true;
}

static bool setting_shape_corner_style_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	if ((uint32_t)obs_data_get_int(settings, "mask_type") != MASK_TYPE_SHAPE) {
		return false;
	}
	uint32_t shape_type = (uint32_t)obs_data_get_int(settings, "shape_type");
	bool has_corners = shape_type == SHAPE_POLYGON || shape_type == SHAPE_STAR || shape_type == SHAPE_HEART;
	bool squircle = obs_data_get_int(settings, "shape_corner_style") == MASK_CORNER_STYLE_SQUIRCLE;
	setting_visibility("shape_corner_style", has_corners, props);
	setting_visibility("shape_squircle_exponent", has_corners && squircle, props);
	return true;
}

static bool setting_scale_type_modified(void *data, obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	if ((uint32_t)obs_data_get_int(settings, "mask_type") != MASK_TYPE_SHAPE) {
		return false;
	}
	mask_shape_data_t *filter = data;
	uint32_t type = (uint32_t)obs_data_get_int(settings, "scale_type");
	uint32_t last_type = filter->last_scale_type;

	if (last_type == 0 || type == last_type) {
		filter->last_scale_type = type;
		return false;
	}

	// Same sizes as mask_shape_update() scales by.
	uint32_t sfMode = (uint32_t)obs_data_get_int(settings, "super_mode");
	bool isSuperForumula = filter->mask_shape_type == SHAPE_SUPERFORMULA && sfMode == SHAPE_SUPER_SUPERFORMULA;
	float width = isSuperForumula ? filter->fWidth : mask_width(settings);
	float height = isSuperForumula ? filter->fHeight : mask_height(settings);
	float scale = (float)obs_data_get_double(settings, "position_scale");
	float pct = last_type == MASK_SCALE_WIDTH    ? scale / width
		    : last_type == MASK_SCALE_HEIGHT ? scale / height
						     : scale / 100.0f;

	obs_property_t *scale_p = obs_properties_get(props, "position_scale");
	if (type == MASK_SCALE_WIDTH) {
		obs_property_float_set_limits(scale_p, 0.0, 100.0 * (double)width, 1.0);
		obs_data_set_double(settings, "position_scale", (double)width * pct);
		obs_property_float_set_suffix(scale_p, "px");
	} else if (type == MASK_SCALE_HEIGHT) {
		obs_property_float_set_limits(scale_p, 0.0, 100.0 * (double)height, 1.0);
		obs_data_set_double(settings, "position_scale", height * pct);
		obs_property_float_set_suffix(scale_p, "px");
	} else {
		obs_property_float_set_limits(scale_p, 0.0, 10000.0, 0.1);
		obs_data_set_double(settings, "position_scale", pct * 100.0f);
		obs_property_float_set_suffix(scale_p, "%");
	}
	filter->last_scale_type = type;
	return true;
}

static inline float lerpf(float a, float b, float f)
{
	return a * (1.0f - f) + b * f;
}

static void set_float(gs_eparam_t *param, float value)
{
	if (param) {
		gs_effect_set_float(param, value);
	}
}

static void set_vec2(gs_eparam_t *param, const struct vec2 *value)
{
	if (param) {
		gs_effect_set_vec2(param, value);
	}
}

// Rectangle geometry during a Move transition: blends towards data_to, or
// without one, opens the mask up to the whole frame.
static void set_rectangle_transition_params(const struct shape_effect *se, const mask_shape_data_t *data,
					    const mask_shape_data_t *to, const base_filter_data_t *base, float f)
{
	const struct vec2 zero = {0};
	const struct vec2 frame_center = {.x = base->width / 2.0f, .y = base->height / 2.0f};

	const float scale = lerpf(data->shape_relative ? data->global_scale / 100.0f : 1.0f,
				  to ? (to->shape_relative ? to->global_scale / 100.0f : 1.0f) : 1.0f, f);
	gs_effect_set_float(se->zoom, lerpf(data->zoom / 100.0f, to ? to->zoom / 100.f : 1.0f, f));

	const struct vec2 center_to = to ? to->mask_center : frame_center;
	struct vec2 center;
	vec2_set(&center, lerpf(data->mask_center.x, center_to.x, f), lerpf(data->mask_center.y, center_to.y, f));
	gs_effect_set_vec2(se->mask_position, &center);

	gs_effect_set_float(se->width, lerpf(data->rectangle_width, to ? to->rectangle_width : (float)base->width, f));
	gs_effect_set_float(se->height,
			    lerpf(data->rectangle_height, to ? to->rectangle_height : (float)base->height, f));
	gs_effect_set_float(se->alpha_zero,
			    lerpf(data->frame_check ? 0.3f : 0.0f, to && to->frame_check ? 0.3f : 0.0f, f));
	gs_effect_set_float(se->sin_rot, lerpf(sinf(data->rotation), to ? sinf(to->rotation) : 0.0f, f));
	gs_effect_set_float(se->cos_rot, lerpf(cosf(data->rotation), to ? cosf(to->rotation) : 1.0f, f));
	gs_effect_set_float(se->feather_amount, lerpf(data->feather_amount, to ? to->feather_amount : 0.0f, f));
	gs_effect_set_float(se->feather_shift, lerpf(data->feather_shift, to ? to->feather_shift : 0.0f, f));

	const struct vec2 *pos_from = data->shape_relative ? &data->global_position : &data->mask_center;
	const struct vec2 *pos_to = to ? (to->shape_relative ? &to->global_position : &to->mask_center)
				       : (data->shape_relative ? &zero : &frame_center);
	struct vec2 position;
	vec2_set(&position, lerpf(pos_from->x, pos_to->x, f), lerpf(pos_from->y, pos_to->y, f));
	gs_effect_set_vec2(se->global_position, &position);
	gs_effect_set_float(se->global_scale, scale);

	struct vec4 radius;
	for (size_t i = 0; i < 4; i++) {
		radius.ptr[i] =
			lerpf(data->rectangle_corner_radius.ptr[i], to ? to->rectangle_corner_radius.ptr[i] : 0.0f, f);
	}
	gs_effect_set_vec4(se->corner_radius, &radius);
	gs_effect_set_vec4(se->corner_style,
			   to && f >= 0.5f ? &to->rectangle_corner_style : &data->rectangle_corner_style);
	gs_effect_set_float(se->squircle_exponent,
			    to ? lerpf(data->rectangle_squircle_exponent, to->rectangle_squircle_exponent, f)
			       : data->rectangle_squircle_exponent);
}

void render_shape_mask(mask_shape_data_t *data, base_filter_data_t *base, color_adjustments_data_t *color_adj,
		       mask_shape_data_t *data_to, color_adjustments_data_t *color_adj_to, float f)
{
	uint32_t type = data->mask_shape_type;
	if (type < SHAPE_RECTANGLE || type > SHAPE_SUPERFORMULA) {
		return;
	}
	if (data_to &&
	    (data->mask_shape_type != data_to->mask_shape_type || data->invert_mask != data_to->invert_mask)) {
		if (f > 0.5f) {
			f = (f - 0.5f) * 2.0f;
		} else {
			f *= 2.0f;
		}
		data_to = NULL;
	}

	// A circular ellipse is drawn as a circle.
	float radius = data->radius;
	if (type == SHAPE_ELLIPSE && fabs(data->ellipse.x - data->ellipse.y) <= 0.01) {
		type = SHAPE_CIRCLE;
		radius = data->ellipse.x;
	}

	if (type == SHAPE_SUPERFORMULA && (data->fWidth < 1.e-6f || data->fHeight < 1.e-6f)) {
		obs_source_t *target = obs_filter_get_target(base->context);
		obs_data_t *settings = obs_source_get_settings(base->context);
		data->fWidth = (float)obs_source_get_base_width(target);
		data->fHeight = (float)obs_source_get_base_height(target);
		update_super_formula(data, settings);
		obs_data_release(settings);
	}

	// Round the corners the scene item's crop / Crop to Bounding Box leaves visible; far off when uncropped.
	// Read before the filter starts rendering, while the item's render transform is still current.
	struct vec4 item_crop;
	if (type == SHAPE_RECTANGLE && (base->mask_effect != MASK_EFFECT_ALPHA ||
					!mask_get_item_crop(obs_filter_get_parent(base->context), &item_crop)))
		vec4_set(&item_crop, -1.e5f, -1.e5f, -1.e5f, -1.e5f);

	if (!mask_filter_begin(base)) {
		return;
	}

	const struct shape_effect *se = &data->effects[type];
	const char *technique = base->mask_effect != MASK_EFFECT_ALPHA ? "Adjustments"
				: data->frame_check                    ? "AlphaFrameCheck"
								       : "Alpha";

	set_float(se->invert, data->invert_mask ? 1.0f : 0.0f);
	if (type == SHAPE_RECTANGLE && f != 0.0f) {
		set_rectangle_transition_params(se, data, data_to, base, f);
		color_adjustments_set_params(&se->adj, color_adj, color_adj_to, f);
	} else {
		set_float(se->zoom, data->zoom / 100.0f);
		set_vec2(se->mask_position, &data->mask_center);
		set_vec2(se->global_position, data->shape_relative ? &data->global_position : &data->mask_center);
		set_float(se->global_scale, data->shape_relative ? data->global_scale / 100.0f : 1.0f);
		set_float(se->sin_rot, (float)sin(data->rotation));
		set_float(se->cos_rot, (float)cos(data->rotation));
		set_float(se->alpha_zero, data->frame_check ? 0.3f : 0.0f);
		set_float(se->feather_amount, data->feather_amount);
		color_adjustments_set_params(&se->adj, color_adj, NULL, 0.0f);
	}

	switch (type) {
	case SHAPE_RECTANGLE: {
		if (f == 0.0f) {
			gs_effect_set_float(se->width, data->rectangle_width);
			gs_effect_set_float(se->height, data->rectangle_height);
			gs_effect_set_float(se->feather_shift, data->feather_shift);
			gs_effect_set_vec4(se->corner_radius, &data->rectangle_corner_radius);
			gs_effect_set_vec4(se->corner_style, &data->rectangle_corner_style);
			gs_effect_set_float(se->squircle_exponent, data->rectangle_squircle_exponent);
		}
		gs_effect_set_vec4(se->item_crop, &item_crop);
		const float min_side = (float)fmin((double)base->width, (double)base->height);
		struct vec2 box_ar = {.x = (float)base->width / min_side, .y = (float)base->height / min_side};
		gs_effect_set_vec2(se->aspect_ratio, &box_ar);
		gs_effect_set_float(se->aa_scale, 5.0f / (float)base->height);
		break;
	}
	case SHAPE_CIRCLE:
		set_float(se->radius, radius);
		break;
	case SHAPE_ELLIPSE:
		set_vec2(se->ellipse, &data->ellipse);
		break;
	case SHAPE_POLYGON:
		set_float(se->theta, data->theta);
		set_float(se->theta_2, 2.0f * data->theta);
		set_vec2(se->theta_s, &data->theta_s);
		set_float(se->corner_radius, data->shape_corner_radius);
		set_float(se->corner_style, data->shape_corner_style);
		set_float(se->squircle_exponent, data->shape_squircle_exponent);
		set_float(se->radius, data->radius);
		set_float(se->num_sides, data->num_sides);
		break;
	case SHAPE_STAR:
		set_float(se->corner_radius, data->star_corner_radius);
		set_float(se->corner_style, data->shape_corner_style);
		set_float(se->squircle_exponent, data->shape_squircle_exponent);
		set_float(se->an, data->an);
		set_float(se->en, data->en);
		set_vec2(se->acs, &data->acs);
		set_vec2(se->ecs, &data->ecs);
		set_float(se->radius, data->star_outer_radius);
		break;
	case SHAPE_HEART:
		set_float(se->size, data->heart_size);
		set_float(se->corner_radius, data->star_corner_radius);
		set_float(se->corner_style, data->shape_corner_style);
		set_float(se->squircle_exponent, data->shape_squircle_exponent);
		break;
	case SHAPE_SUPERFORMULA:
		set_float(se->a, data->a);
		set_float(se->b, data->b);
		set_float(se->m, data->m);
		set_float(se->n1, data->n1);
		set_float(se->n2, data->n2);
		set_float(se->n3, data->n3);
		set_float(se->min_r, data->min_r);
		break;
	}
	mask_set_uv_size(se->uv_size, base);

	mask_filter_end(base, se->effect, technique);
}
