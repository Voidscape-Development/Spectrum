#include "dual_kawase.h"

void set_dual_kawase_blur_types(obs_properties_t *props)
{
	obs_property_t *p = obs_properties_get(props, "blur_type");
	obs_property_list_clear(p);
	obs_property_list_add_int(p, obs_module_text(TYPE_AREA_LABEL), TYPE_AREA);
}

void dual_kawase_setup_callbacks(blur_filter_data_t *data)
{
	data->video_render = render_video_dual_kawase;
	data->load_effect = blur_load_effect_dual_kawase;
	data->update = NULL;
}

// Applies an in-progress Move transition (if any) to the pass count.
static float get_kawase_passes(blur_filter_data_t *data)
{
	float t, fade;
	blur_filter_data_t *to = blur_move_peer(data, false, &t, &fade);
	return to ? blur_lerpf(data->kawase_passes, to->kawase_passes, t) : data->kawase_passes * fade;
}

void render_video_dual_kawase(blur_filter_data_t *data)
{
	gs_texture_t *texture = gs_texrender_get_texture(data->input_texrender);
	if (!texture) {
		return;
	}

	const float kawase_passes = get_kawase_passes(data);
	if (kawase_passes <= 0.01f) {
		blur_passthrough(data, texture);
		return;
	}

	texture = blend_composite(texture, data);
	dual_kawase_blur_texture(data, texture, kawase_passes);
}

void blur_load_effect_dual_kawase(blur_filter_data_t *filter)
{
	// The kawase shaders' parameters are looked up by name at draw time.
	load_effect_with_params(&filter->effect_2, "/shaders/blur/dual_kawase_down_sample.effect", NULL, 0, NULL, NULL);
	load_effect_with_params(&filter->effect, "/shaders/blur/dual_kawase_up_sample.effect", NULL, 0, NULL, NULL);
}

// Draws `input` with `effect` into the next scratch texrender (rotating
// data->render2 into data->render) at w x h, and returns the result.
static gs_texture_t *kawase_draw(blur_filter_data_t *data, gs_effect_t *effect, gs_texture_t *input, uint32_t w,
				 uint32_t h)
{
	gs_texrender_t *tmp = data->render;
	data->render = data->render2;
	data->render2 = tmp;
	data->render = create_or_reset_texrender(data->render, data->color_format);

	if (gs_texrender_begin(data->render, w, h)) {
		gs_ortho(0.0f, (float)w, 0.0f, (float)h, -100.0f, 100.0f);
		while (gs_effect_loop(effect, "Draw"))
			gs_draw_sprite(input, 0, w, h);
		gs_texrender_end(data->render);
	}
	return gs_texrender_get_texture(data->render);
}

// Resamples `input` to 1/divisor of the filter size. Down samples step by
// the output texel size, up samples by the input's.
static gs_texture_t *resample(blur_filter_data_t *data, gs_texture_t *input, int divisor, bool up)
{
	gs_effect_t *effect = up ? data->effect : data->effect_2;
	const uint32_t w = data->width / divisor ? data->width / divisor : 1;
	const uint32_t h = data->height / divisor ? data->height / divisor : 1;

	gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), input);
	struct vec2 texel_step = {
		.x = 1.0f / (float)(up ? gs_texture_get_width(input) : w),
		.y = 1.0f / (float)(up ? gs_texture_get_height(input) : h),
	};
	gs_effect_set_vec2(gs_effect_get_param_by_name(effect, "texel_step"), &texel_step);

	return kawase_draw(data, effect, input, w, h);
}

static gs_texture_t *mix_textures(blur_filter_data_t *data, gs_texture_t *base, gs_texture_t *residual, float ratio)
{
	gs_effect_t *effect = data->mix_effect;
	gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image"), base);
	gs_effect_set_texture(gs_effect_get_param_by_name(effect, "image2"), residual);
	gs_effect_set_float(gs_effect_get_param_by_name(effect, "ratio"), ratio);
	return kawase_draw(data, effect, base, gs_texture_get_width(base), gs_texture_get_height(base));
}

void dual_kawase_blur_texture(blur_filter_data_t *data, gs_texture_t *texture, float kawase_passes)
{
	if (!data->effect || !data->effect_2 || !data->mix_effect || !texture) {
		return;
	}

	if (kawase_passes <= 0.01f) {
		blur_passthrough(data, texture);
		return;
	}

	set_blending_parameters();

	// TODO: Should we convert Kawase to be 1 based instead of 2.
	int last_pass = 0;
	// Down Sampling Loop
	for (int i = 2; i <= kawase_passes; i *= 2) {
		texture = resample(data, texture, i, false);
		last_pass = i;
	}

	float residual = last_pass > 0 ? kawase_passes - (float)last_pass : kawase_passes;
	last_pass = last_pass > 0 ? last_pass : 1;
	if (residual > 0.0f) {
		int next_pass = last_pass * 2;
		float ratio = residual / (float)(next_pass - last_pass);

		// `texture` is the base level we mix the extra step back into.
		// If it lives in our scratch pool, move it somewhere the next
		// down/up samples won't overwrite it. Otherwise it is the
		// caller's input, which we never write to.
		gs_texture_t *base = texture;
		if (data->render && texture == gs_texrender_get_texture(data->render)) {
			gs_texrender_t *tmp = data->kawase_base_texrender;
			data->kawase_base_texrender = data->render;
			data->render = tmp;
		}

		// Downsample one more step
		texture = resample(data, texture, next_pass, false);
		// Upsample one more step
		texture = resample(data, texture, last_pass, true);
		// Mix the end of the downsample loop with additional step.
		// Use the residual ratio for mixing.
		texture = mix_textures(data, base, texture, ratio);
	}
	// Upsample Loop
	for (int i = last_pass / 2; i >= 1; i /= 2) {
		texture = resample(data, texture, i, true);
	}

	gs_blend_state_pop();

	// The result is in data->render; hand it over as the output.
	gs_texrender_t *tmp = data->render;
	data->render = data->output_texrender;
	data->output_texrender = tmp;
}
