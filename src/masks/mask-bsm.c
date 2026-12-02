#include "mask-bsm.h"
#include "obs-utils.h"

mask_bsm_data_t *mask_bsm_create()
{
	mask_bsm_data_t *data = bzalloc(sizeof(mask_bsm_data_t));

	data->bsm_mask_texrender = create_or_reset_texrender(NULL, GS_RGBA);
	data->bsm_buffer_texrender = create_or_reset_texrender(NULL, GS_RGBA);
	dstr_init_copy(&data->mask_source_name, "");

	gs_effect_t *effect = load_shader_effect(NULL, "/shaders/masks/boom-so-much-mask.effect");
	data->effect_bsm_mask = effect;
	if (effect) {
		data->param_bsm_image = gs_effect_get_param_by_name(effect, "image");
		data->param_bsm_buffer = gs_effect_get_param_by_name(effect, "buffer");
		data->param_bsm_current_input_mask = gs_effect_get_param_by_name(effect, "current_input_mask");
		data->param_bsm_adjustment_mask = gs_effect_get_param_by_name(effect, "adjustment_mask");
		data->param_bsm_alpha_reduction = gs_effect_get_param_by_name(effect, "alpha_reduction");
	}
	color_adjustments_load_params(&data->param_adj, effect);

	return data;
}

void mask_bsm_destroy(mask_bsm_data_t *data)
{
	obs_enter_graphics();
	gs_effect_destroy(data->effect_bsm_mask);
	gs_texrender_destroy(data->bsm_mask_texrender);
	gs_texrender_destroy(data->bsm_buffer_texrender);
	gs_texrender_destroy(data->mask_source_texrender);
	obs_leave_graphics();

	obs_weak_source_release(data->mask_source_source);
	dstr_free(&data->mask_source_name);
	bfree(data);
}

void mask_bsm_update(mask_bsm_data_t *data, obs_data_t *settings)
{
	const char *mask_source_name = obs_data_get_string(settings, "bsm_mask_source");
	dstr_copy(&data->mask_source_name, mask_source_name);
	mask_set_weak_source(&data->mask_source_source, mask_source_name);

	data->fade_time = (float)obs_data_get_double(settings, "bsm_time");
	data->freeze_frame = obs_data_get_bool(settings, "bsm_freeze");
}

void mask_bsm_defaults(obs_data_t *settings)
{
	obs_data_set_default_double(settings, "bsm_time", 5000.0);
	obs_data_set_default_bool(settings, "bsm_freeze", false);
}

void bsm_mask_top_properties(obs_properties_t *props)
{
	obs_property_t *mask_source = obs_properties_add_list(props, "bsm_mask_source",
							      obs_module_text("MaskFilter.SourceMask.Source"),
							      OBS_COMBO_TYPE_EDITABLE, OBS_COMBO_FORMAT_STRING);
	obs_property_list_add_string(mask_source, obs_module_text("MaskFilter.Common.None"), "");
	obs_enum_sources(add_source_to_list, mask_source);
	obs_enum_scenes(add_source_to_list, mask_source);

	obs_property_t *p = obs_properties_add_float(props, "bsm_time", obs_module_text("MaskFilter.BSMMask.Time"), 0.0,
						     100000.0, 1.0);

	obs_property_float_set_suffix(p, "ms");

	obs_properties_add_bool(props, "bsm_freeze", obs_module_text("MaskFilter.BSMMask.Freeze"));
}

void bsm_mask_tick(mask_bsm_data_t *data, float seconds)
{
	data->seconds = seconds;
}

// Renders the mask source into *texture. Returns false (passing the input
// through to the output) when there is none.
static bool get_mask_source_texture(mask_bsm_data_t *data, base_filter_data_t *base, gs_texture_t **texture)
{
	// Groups can take a few frames to register, so retry the lookup while
	// a mask source is selected but not yet found.
	if (!data->mask_source_source && !dstr_is_empty(&data->mask_source_name)) {
		mask_set_weak_source(&data->mask_source_source, data->mask_source_name.array);
	}

	obs_source_t *source = obs_weak_source_get_source(data->mask_source_source);
	if (!source) {
		gs_texrender_t *tmp = base->output_texrender;
		base->output_texrender = base->input_texrender;
		base->input_texrender = tmp;
		return false;
	}

	*texture = mask_render_source(&data->mask_source_texrender, source);
	obs_source_release(source);
	return true;
}

static void setup_bsm_params(mask_bsm_data_t *data, gs_texture_t *image_texture, gs_texture_t *cur_mask_texture,
			     gs_texture_t *buffer_texture, bool reduce_alpha)
{
	if (reduce_alpha && data->param_bsm_alpha_reduction) {
		float alpha_reduction = 0.0f;
		if (data->fade_time > 0.0001f) {
			data->alpha_reduction += data->seconds / (data->fade_time / 1000.0f);
			if (data->alpha_reduction > 0.004) {
				alpha_reduction = data->alpha_reduction;
				data->alpha_reduction = 0.0f;
			}
		}
		gs_effect_set_float(data->param_bsm_alpha_reduction, alpha_reduction);
	}

	if (data->param_bsm_image) {
		gs_effect_set_texture(data->param_bsm_image, image_texture);
	}

	if (data->param_bsm_current_input_mask) {
		gs_effect_set_texture(data->param_bsm_current_input_mask, cur_mask_texture);
	}

	if (data->param_bsm_buffer) {
		gs_effect_set_texture(data->param_bsm_buffer, buffer_texture);
	}
}

static void draw_bsm_pass(mask_bsm_data_t *data, base_filter_data_t *base, gs_texrender_t *dest, gs_texture_t *texture,
			  const char *technique)
{
	set_blending_parameters();
	if (gs_texrender_begin(dest, base->width, base->height)) {
		gs_ortho(0.0f, (float)base->width, 0.0f, (float)base->height, -100.0f, 100.0f);
		while (gs_effect_loop(data->effect_bsm_mask, technique))
			gs_draw_sprite(texture, 0, base->width, base->height);
		gs_texrender_end(dest);
	}
	gs_blend_state_pop();
}

static void render_bsm_alpha_mask(mask_bsm_data_t *data, base_filter_data_t *base)
{
	gs_texture_t *texture = gs_texrender_get_texture(base->input_texrender);
	if (!data->effect_bsm_mask || !texture) {
		return;
	}

	gs_texrender_t *tmp = data->bsm_buffer_texrender;
	data->bsm_buffer_texrender = base->output_texrender;
	base->output_texrender = create_or_reset_texrender(tmp, GS_RGBA);

	gs_texture_t *source_texture;
	if (!get_mask_source_texture(data, base, &source_texture)) {
		return;
	}
	gs_texture_t *buffer_texture = gs_texrender_get_texture(data->bsm_buffer_texrender);

	setup_bsm_params(data, texture, source_texture, buffer_texture, true);
	draw_bsm_pass(data, base, base->output_texrender, texture, data->freeze_frame ? "AlphaFreeze" : "Alpha");
}

static void render_bsm_adjustment_mask(mask_bsm_data_t *data, base_filter_data_t *base,
				       color_adjustments_data_t *color_adj)
{
	gs_texture_t *texture = gs_texrender_get_texture(base->input_texrender);
	if (!data->effect_bsm_mask || !texture) {
		return;
	}
	gs_texrender_t *tmp = data->bsm_buffer_texrender;
	data->bsm_buffer_texrender = data->bsm_mask_texrender;
	data->bsm_mask_texrender = create_or_reset_texrender(tmp, GS_RGBA);

	base->output_texrender = create_or_reset_texrender(base->output_texrender, GS_RGBA);

	gs_texture_t *source_texture;
	if (!get_mask_source_texture(data, base, &source_texture)) {
		return;
	}
	gs_texture_t *buffer_texture = gs_texrender_get_texture(data->bsm_buffer_texrender);

	// 1. Render mask
	setup_bsm_params(data, texture, source_texture, buffer_texture, true);
	draw_bsm_pass(data, base, data->bsm_mask_texrender, texture, "Mask");

	// 2. Render output
	if (data->param_bsm_adjustment_mask) {
		gs_effect_set_texture(data->param_bsm_adjustment_mask,
				      gs_texrender_get_texture(data->bsm_mask_texrender));
	}
	color_adjustments_set_params(&data->param_adj, color_adj, NULL, 0.0f);
	setup_bsm_params(data, texture, source_texture, buffer_texture, false);
	draw_bsm_pass(data, base, base->output_texrender, texture, "Adjustments");
}

void render_bsm_mask(mask_bsm_data_t *data, base_filter_data_t *base, color_adjustments_data_t *color_adj)
{
	if (base->mask_effect == MASK_EFFECT_ADJUSTMENT) {
		render_bsm_adjustment_mask(data, base, color_adj);
	} else {
		render_bsm_alpha_mask(data, base);
	}
}
