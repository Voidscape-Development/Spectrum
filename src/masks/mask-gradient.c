#include "mask-gradient.h"
#include "obs-utils.h"

mask_gradient_data_t *mask_gradient_create()
{
	mask_gradient_data_t *data = bzalloc(sizeof(mask_gradient_data_t));

	gs_effect_t *effect = load_shader_effect(NULL, "/shaders/masks/gradient-mask.effect");
	data->effect_gradient_mask = effect;
	if (effect) {
		data->param_gradient_uv_size = gs_effect_get_param_by_name(effect, "uv_size");
		data->param_gradient_width = gs_effect_get_param_by_name(effect, "width");
		data->param_gradient_position = gs_effect_get_param_by_name(effect, "position");
		data->param_gradient_rotation = gs_effect_get_param_by_name(effect, "rotation");
		data->param_gradient_invert = gs_effect_get_param_by_name(effect, "invert");
	}
	color_adjustments_load_params(&data->param_adj, effect);

	return data;
}

void mask_gradient_destroy(mask_gradient_data_t *data)
{
	obs_enter_graphics();
	gs_effect_destroy(data->effect_gradient_mask);
	obs_leave_graphics();

	bfree(data);
}

void mask_gradient_update(mask_gradient_data_t *data, obs_data_t *settings)
{
	data->gradient_position = (float)obs_data_get_double(settings, "mask_gradient_position");
	data->gradient_width = (float)obs_data_get_double(settings, "mask_gradient_width");
	data->gradient_rotation = (float)obs_data_get_double(settings, "mask_gradient_rotation");
	data->gradient_debug = obs_data_get_bool(settings, "mask_gradient_debug");
	data->gradient_invert = obs_data_get_bool(settings, "gradient_invert");
}

void mask_gradient_defaults(obs_data_t *settings)
{
	obs_data_set_default_bool(settings, "gradient_invert", false);
	obs_data_set_default_double(settings, "mask_gradient_position", -1.e9);
	obs_data_set_default_double(settings, "mask_gradient_width", 500.0);
	obs_data_set_default_double(settings, "mask_gradient_rotation", 0.0);
	obs_data_set_default_bool(settings, "mask_gradient_debug", false);
}

void gradient_mask_properties(obs_properties_t *props)
{
	obs_properties_t *mask_gradient_group = obs_properties_create();
	obs_property_t *p;

	p = obs_properties_add_float_slider(mask_gradient_group, "mask_gradient_width",
					    obs_module_text("MaskFilter.GradientMask.Width"), 0, 4000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	p = obs_properties_add_float_slider(mask_gradient_group, "mask_gradient_position",
					    obs_module_text("MaskFilter.GradientMask.Position"), -6000.0, 6000.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	p = obs_properties_add_float_slider(mask_gradient_group, "mask_gradient_rotation",
					    obs_module_text("MaskFilter.GradientMask.Rotation"), -360.0, 360.0, 0.1);
	obs_property_float_set_suffix(p, "deg");

	obs_properties_add_bool(mask_gradient_group, "gradient_invert",
				obs_module_text("MaskFilter.GradientMask.Invert"));

	obs_properties_add_bool(mask_gradient_group, "mask_gradient_debug",
				obs_module_text("MaskFilter.GradientMask.DebugLines"));

	obs_properties_add_group(props, "mask_gradient_group", obs_module_text("MaskFilter.GradientMask.Label"),
				 OBS_GROUP_NORMAL, mask_gradient_group);
}

void render_gradient_mask(mask_gradient_data_t *data, base_filter_data_t *base, color_adjustments_data_t *color_adj)
{
	if (!mask_filter_begin(base)) {
		return;
	}

	const bool alpha = base->mask_effect == MASK_EFFECT_ALPHA;
	const char *technique = data->gradient_debug ? (alpha ? "DebugAlpha" : "DebugAdjustments")
						     : (alpha ? "Alpha" : "Adjustments");

	gs_effect_set_float(data->param_gradient_width, data->gradient_width);
	gs_effect_set_bool(data->param_gradient_invert, data->gradient_invert);
	gs_effect_set_float(data->param_gradient_position, data->gradient_position - (float)base->width / 2.0f);
	gs_effect_set_float(data->param_gradient_rotation, data->gradient_rotation * M_PI / 180.0f);
	color_adjustments_set_params(&data->param_adj, color_adj, NULL, 0.0f);
	mask_set_uv_size(data->param_gradient_uv_size, base);

	mask_filter_end(base, data->effect_gradient_mask, technique);
}
