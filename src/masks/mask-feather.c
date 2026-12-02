#include "mask-feather.h"
#include "obs-utils.h"
#include "masks-filter.h"

mask_feather_data_t *mask_feather_create()
{
	mask_feather_data_t *data = bzalloc(sizeof(mask_feather_data_t));

	gs_effect_t *effect = load_shader_effect(NULL, "/shaders/masks/feather-mask.effect");
	data->effect_feather_mask = effect;
	if (effect) {
		data->param_feather_distance_field = gs_effect_get_param_by_name(effect, "distance_field");
		data->param_feather_size = gs_effect_get_param_by_name(effect, "feather_size");
		data->param_feather_uv_size = gs_effect_get_param_by_name(effect, "uv_size");
	}

	effect = load_shader_effect(NULL, "/shaders/masks/jump-flood.effect");
	data->effect_jump_flood_sdf = effect;
	if (effect) {
		data->param_jf_image = gs_effect_get_param_by_name(effect, "image");
		data->param_jf_uv_size = gs_effect_get_param_by_name(effect, "uv_size");
		data->param_jf_offset = gs_effect_get_param_by_name(effect, "offset");
	}

	return data;
}

void mask_feather_destroy(mask_feather_data_t *data)
{
	obs_enter_graphics();
	gs_effect_destroy(data->effect_feather_mask);
	gs_effect_destroy(data->effect_jump_flood_sdf);
	gs_texrender_destroy(data->buffer_a);
	gs_texrender_destroy(data->buffer_b);
	obs_leave_graphics();

	bfree(data);
}

void mask_feather_update(mask_feather_data_t *data, obs_data_t *settings)
{
	data->featherSize = (float)obs_data_get_double(settings, "mask_feather_size");
}

void feather_mask_properties(obs_properties_t *props)
{
	obs_properties_t *mask_feather_group = obs_properties_create();
	obs_property_t *p;

	p = obs_properties_add_float_slider(mask_feather_group, "mask_feather_size",
					    obs_module_text("MaskFilter.FeatherMask.Size"), 0, 50.0, 1.0);
	obs_property_float_set_suffix(p, "px");

	obs_properties_add_group(props, "mask_feather_group", obs_module_text("MaskFilter.FeatherMask.Label"),
				 OBS_GROUP_NORMAL, mask_feather_group);
}

// Draws `input` through a jump flood technique into *dest.
static void render_jf_pass(mask_feather_data_t *data, base_filter_data_t *base, gs_texrender_t **dest,
			   gs_texture_t *input, const char *technique)
{
	*dest = create_or_reset_texrender(*dest, GS_RG32F);
	gs_effect_set_texture(data->param_jf_image, input);
	mask_set_uv_size(data->param_jf_uv_size, base);

	set_blending_parameters();
	if (gs_texrender_begin(*dest, base->width, base->height)) {
		gs_ortho(0.0f, (float)base->width, 0.0f, (float)base->height, -100.0f, 100.0f);
		while (gs_effect_loop(data->effect_jump_flood_sdf, technique))
			gs_draw_sprite(input, 0, base->width, base->height);
		gs_texrender_end(*dest);
	}
	gs_blend_state_pop();
}

// Builds the inner distance field of the input alpha in buffer_a.
static void render_distance_field(mask_feather_data_t *data, base_filter_data_t *base, gs_texture_t *input)
{
	render_jf_pass(data, base, &data->buffer_a, input, "DrawThresholdInner");

	int max_extent = (int)fmaxf(data->featherSize, 2.0f) + 1;
	int pass = 1;
	while (pass < max_extent) {
		pass *= 2;
	}

	for (; pass > 0; pass /= 2) {
		gs_texture_t *texture = gs_texrender_get_texture(data->buffer_a);
		if (!texture) {
			return;
		}
		if (data->param_jf_offset) {
			gs_effect_set_float(data->param_jf_offset, (float)pass);
		}
		render_jf_pass(data, base, &data->buffer_b, texture, "DrawJumpFloodStep");

		gs_texrender_t *tmp = data->buffer_a;
		data->buffer_a = data->buffer_b;
		data->buffer_b = tmp;
	}
}

void render_feather_mask(mask_feather_data_t *data, base_filter_data_t *base)
{
	get_input_source(base);

	gs_texture_t *texture = gs_texrender_get_texture(base->input_texrender);
	if (!data->effect_feather_mask || !data->effect_jump_flood_sdf || !texture) {
		return;
	}

	render_distance_field(data, base, texture);
	gs_texture_t *distance_field = gs_texrender_get_texture(data->buffer_a);

	if (!mask_filter_begin(base)) {
		return;
	}
	gs_effect_set_float(data->param_feather_size, data->featherSize);
	gs_effect_set_texture(data->param_feather_distance_field, distance_field);
	mask_set_uv_size(data->param_feather_uv_size, base);
	mask_filter_end(base, data->effect_feather_mask, "Draw");
}
