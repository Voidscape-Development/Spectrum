#include "box.h"

static void load_1d_box_effect(blur_filter_data_t *filter);
static void load_tiltshift_box_effect(blur_filter_data_t *filter);
static void load_radial_box_effect(blur_filter_data_t *filter);

void set_box_blur_types(obs_properties_t *props)
{
	obs_property_t *p = obs_properties_get(props, "blur_type");
	obs_property_list_clear(p);
	obs_property_list_add_int(p, obs_module_text(TYPE_AREA_LABEL), TYPE_AREA);
	obs_property_list_add_int(p, obs_module_text(TYPE_DIRECTIONAL_LABEL), TYPE_DIRECTIONAL);
	obs_property_list_add_int(p, obs_module_text(TYPE_ZOOM_LABEL), TYPE_ZOOM);
	// obs_property_list_add_int(p, obs_module_text(TYPE_MOTION_LABEL),
	// 			  TYPE_MOTION);
	obs_property_list_add_int(p, obs_module_text(TYPE_TILTSHIFT_LABEL), TYPE_TILTSHIFT);
}

void box_setup_callbacks(blur_filter_data_t *data)
{
	data->video_render = render_video_box;
	data->load_effect = load_effect_box;
	data->update = NULL;
}

void load_effect_box(blur_filter_data_t *filter)
{
	switch (filter->blur_type) {
	case TYPE_AREA:
	case TYPE_DIRECTIONAL:
		load_1d_box_effect(filter);
		break;
	case TYPE_ZOOM:
		load_radial_box_effect(filter);
		break;
	case TYPE_TILTSHIFT:
		load_tiltshift_box_effect(filter);
		break;
	}
}

static float get_box_blur_radius(blur_filter_data_t *data)
{
	float t, fade;
	blur_filter_data_t *to = blur_move_peer(data, true, &t, &fade);
	return to ? blur_lerpf(data->radius, to->radius, t) : data->radius * fade;
}

// Binds the parameters of the current box effect for one draw. OBS clears
// effect parameters after each draw, so this runs before every pass.
static void box_set_params(blur_filter_data_t *data, gs_texture_t *texture, float radius, const struct vec2 *texel_step)
{
	gs_effect_set_texture(data->param_image, texture);
	if (data->param_radius)
		gs_effect_set_float(data->param_radius, radius);
	if (data->param_texel_step)
		gs_effect_set_vec2(data->param_texel_step, texel_step);
	if (data->param_uv_size)
		gs_effect_set_vec2(data->param_uv_size, &data->uv_size);
	if (data->param_radial_center) {
		struct vec2 center = {.x = data->center_x, .y = data->center_y};
		gs_effect_set_vec2(data->param_radial_center, &center);
	}
	if (data->param_focus_center)
		gs_effect_set_float(data->param_focus_center, 1.0f - data->tilt_shift_center);
	if (data->param_focus_width)
		gs_effect_set_float(data->param_focus_width, data->tilt_shift_width / 2.0f);
	if (data->param_focus_angle)
		gs_effect_set_float(data->param_focus_angle, data->tilt_shift_angle * ((float)M_PI / 180.0f));
}

/*
 *  Box blur. Area and tilt-shift blurs are separable (a horizontal then a
 *  vertical 1D pass); directional blurs along `angle`; zoom blurs towards
 *  the zoom center, increasing with distance from it. Each of the
 *  `passes` repetitions blurs the previous result again.
 */
void render_video_box(blur_filter_data_t *data)
{
	gs_effect_t *effect = data->effect;
	gs_texture_t *texture = gs_texrender_get_texture(data->input_texrender);
	if (!effect || !data->param_image || !texture)
		return;

	const float radius = get_box_blur_radius(data);
	if (radius < MIN_BOX_BLUR_RADIUS) {
		blur_passthrough(data, texture);
		return;
	}

	texture = blend_composite(texture, data);

	const bool separable = data->blur_type == TYPE_AREA || data->blur_type == TYPE_TILTSHIFT;
	struct vec2 step = {.x = 1.0f / data->width, .y = 0.0f};
	if (data->blur_type == TYPE_DIRECTIONAL) {
		const float rads = -data->angle * ((float)M_PI / 180.0f);
		vec2_set(&step, cosf(rads) / data->width, sinf(rads) / data->height);
	}
	const struct vec2 vertical = {.x = 0.0f, .y = 1.0f / data->height};

	const int passes = data->passes < 1 ? 1 : data->passes;
	for (int i = 0; i < passes; i++) {
		if (separable) {
			box_set_params(data, texture, radius, &step);
			texture = blur_draw(data, effect, texture, &data->render2);
			box_set_params(data, texture, radius, &vertical);
		} else {
			// The previous pass's result is the input; draw elsewhere.
			gs_texrender_t *tmp = data->render2;
			data->render2 = data->output_texrender;
			data->output_texrender = tmp;
			box_set_params(data, texture, radius, &step);
		}
		texture = blur_draw(data, effect, texture, &data->output_texrender);
	}
}

static void load_1d_box_effect(blur_filter_data_t *filter)
{
	const struct effect_param_binding params[] = {
		EFFECT_PARAM("image", filter->param_image),
		EFFECT_PARAM("texel_step", filter->param_texel_step),
		EFFECT_PARAM("radius", filter->param_radius),
	};
	LOAD_EFFECT(&filter->effect, "/shaders/blur/box_1d.effect", params);
}

static void load_tiltshift_box_effect(blur_filter_data_t *filter)
{
	const struct effect_param_binding params[] = {
		EFFECT_PARAM("image", filter->param_image),
		EFFECT_PARAM("uv_size", filter->param_uv_size),
		EFFECT_PARAM("texel_step", filter->param_texel_step),
		EFFECT_PARAM("radius", filter->param_radius),
		EFFECT_PARAM("focus_center", filter->param_focus_center),
		EFFECT_PARAM("focus_width", filter->param_focus_width),
		EFFECT_PARAM("focus_angle", filter->param_focus_angle),
	};
	LOAD_EFFECT(&filter->effect, "/shaders/blur/box_tiltshift.effect", params);
}

static void load_radial_box_effect(blur_filter_data_t *filter)
{
	const struct effect_param_binding params[] = {
		EFFECT_PARAM("image", filter->param_image),
		EFFECT_PARAM("uv_size", filter->param_uv_size),
		EFFECT_PARAM("radius", filter->param_radius),
		EFFECT_PARAM("radial_center", filter->param_radial_center),
	};
	LOAD_EFFECT(&filter->effect, "/shaders/blur/box_radial.effect", params);
}
