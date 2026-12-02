#include "alpha-blur.h"
#include "../../common/obs-utils.h"

void alpha_blur_load(alpha_blur_data_t *data)
{
	gs_effect_t *e = load_shader_effect(data->effect_alpha_blur, "/shaders/stroke/alpha_blur_1d.effect");
	data->effect_alpha_blur = e;
	data->param_blur_image = e ? gs_effect_get_param_by_name(e, "image") : NULL;
	data->param_blur_radius = e ? gs_effect_get_param_by_name(e, "radius") : NULL;
	data->param_blur_texel_step = e ? gs_effect_get_param_by_name(e, "texel_step") : NULL;

	e = load_shader_effect(data->effect_dual_kawase_downsample, "/shaders/stroke/dual_kawase_down_sample.effect");
	data->effect_dual_kawase_downsample = e;
	data->param_downsample_image = e ? gs_effect_get_param_by_name(e, "image") : NULL;
	data->param_downsample_texel_step = e ? gs_effect_get_param_by_name(e, "texel_step") : NULL;

	e = load_shader_effect(data->effect_dual_kawase_upsample, "/shaders/stroke/dual_kawase_up_sample.effect");
	data->effect_dual_kawase_upsample = e;
	data->param_upsample_image = e ? gs_effect_get_param_by_name(e, "image") : NULL;
	data->param_upsample_texel_step = e ? gs_effect_get_param_by_name(e, "texel_step") : NULL;

	e = load_shader_effect(data->effect_dual_kawase_mix, "/shaders/stroke/mix.effect");
	data->effect_dual_kawase_mix = e;
	data->param_mix_image = e ? gs_effect_get_param_by_name(e, "image") : NULL;
	data->param_mix_image2 = e ? gs_effect_get_param_by_name(e, "image2") : NULL;
	data->param_mix_ratio = e ? gs_effect_get_param_by_name(e, "ratio") : NULL;
}

void alpha_blur_destroy(alpha_blur_data_t *data)
{
	gs_texrender_destroy(data->alpha_blur_pass_1);
	gs_texrender_destroy(data->alpha_blur_output);
	gs_texrender_destroy(data->render);
	gs_texrender_destroy(data->render2);
	gs_texrender_destroy(data->spare);
	gs_effect_destroy(data->effect_alpha_blur);
	gs_effect_destroy(data->effect_dual_kawase_downsample);
	gs_effect_destroy(data->effect_dual_kawase_upsample);
	gs_effect_destroy(data->effect_dual_kawase_mix);
}

static void draw(gs_texrender_t *target, gs_effect_t *effect, const char *technique, gs_texture_t *texture, uint32_t w,
		 uint32_t h)
{
	if (gs_texrender_begin(target, w, h)) {
		gs_ortho(0.0f, (float)w, 0.0f, (float)h, -100.0f, 100.0f);
		while (gs_effect_loop(effect, technique))
			gs_draw_sprite(texture, 0, w, h);
		gs_texrender_end(target);
	}
}

/*
 *  Performs an area blur using the conical kernel.  Blur is
 *  equal in both x and y directions.
 */
void alpha_blur(float radius, bool ignore_border, alpha_blur_data_t *data, gs_texrender_t *input)
{
	gs_effect_t *effect = data->effect_alpha_blur;
	gs_texture_t *texture = gs_texrender_get_texture(input);
	if (!effect || !texture) {
		return;
	}

	const char *technique = ignore_border ? "IgnoreBorder" : "IncludeBorder";
	const uint32_t width = gs_texture_get_width(texture);
	const uint32_t height = gs_texture_get_height(texture);
	struct vec2 texel_step;
	set_blending_parameters();

	// 1. Horizontal pass.
	data->alpha_blur_pass_1 = create_or_reset_texrender(data->alpha_blur_pass_1, GS_R16F);
	gs_effect_set_texture(data->param_blur_image, texture);
	if (data->param_blur_radius) {
		gs_effect_set_float(data->param_blur_radius, radius);
	}
	vec2_set(&texel_step, 1.0f / width, 0.0f);
	if (data->param_blur_texel_step) {
		gs_effect_set_vec2(data->param_blur_texel_step, &texel_step);
	}
	draw(data->alpha_blur_pass_1, effect, technique, texture, width, height);

	// 2. Vertical pass, over the first.
	texture = gs_texrender_get_texture(data->alpha_blur_pass_1);
	data->alpha_blur_output = create_or_reset_texrender(data->alpha_blur_output, GS_R16F);
	gs_effect_set_texture(data->param_blur_image, texture);
	vec2_set(&texel_step, 0.0f, 1.0f / height);
	if (data->param_blur_texel_step) {
		gs_effect_set_vec2(data->param_blur_texel_step, &texel_step);
	}
	draw(data->alpha_blur_output, effect, technique, texture, width, height);
	gs_blend_state_pop();
}

// Size of a downsampled level. Rounds up and never reaches 0: a zero-sized
// level fails to render, which left large blurs on small sources (e.g. text)
// with an empty mask.
static uint32_t level_size(uint32_t size, int divisor)
{
	uint32_t s = (size + (uint32_t)divisor - 1) / (uint32_t)divisor;
	return s > 0 ? s : 1;
}

// Swaps the ping-pong targets and returns the one to draw into.
static gs_texrender_t *next_target(alpha_blur_data_t *data)
{
	gs_texrender_t *tmp = data->render;
	data->render = data->render2;
	data->render2 = tmp;
	data->render = create_or_reset_texrender(data->render, GS_R16F);
	return data->render;
}

// Draws input at 1/divisor of width x height. The texel step is one texel of
// the smaller of the two.
static gs_texture_t *sample(alpha_blur_data_t *data, bool up, gs_texture_t *input, int divisor, uint32_t width,
			    uint32_t height, const char *technique)
{
	gs_texrender_t *target = next_target(data);
	const uint32_t w = level_size(width, divisor);
	const uint32_t h = level_size(height, divisor);
	struct vec2 texel_step;
	if (up) {
		vec2_set(&texel_step, 1.0f / (float)gs_texture_get_width(input),
			 1.0f / (float)gs_texture_get_height(input));
		gs_effect_set_texture(data->param_upsample_image, input);
		gs_effect_set_vec2(data->param_upsample_texel_step, &texel_step);
	} else {
		vec2_set(&texel_step, 1.0f / (float)w, 1.0f / (float)h);
		gs_effect_set_texture(data->param_downsample_image, input);
		gs_effect_set_vec2(data->param_downsample_texel_step, &texel_step);
	}
	draw(target, up ? data->effect_dual_kawase_upsample : data->effect_dual_kawase_downsample, technique, input, w,
	     h);
	return gs_texrender_get_texture(target);
}

static gs_texture_t *mix_textures(alpha_blur_data_t *data, gs_texture_t *base, gs_texture_t *residual, float ratio)
{
	gs_texrender_t *target = next_target(data);
	if (data->param_mix_image) {
		gs_effect_set_texture(data->param_mix_image, base);
	}
	if (data->param_mix_image2) {
		gs_effect_set_texture(data->param_mix_image2, residual);
	}
	if (data->param_mix_ratio) {
		gs_effect_set_float(data->param_mix_ratio, ratio);
	}
	draw(target, data->effect_dual_kawase_mix, "Draw", base, gs_texture_get_width(base),
	     gs_texture_get_height(base));
	return gs_texrender_get_texture(target);
}

void dual_kawase_blur(int radius, bool ignore_border, alpha_blur_data_t *data, gs_texrender_t *input)
{
	gs_texture_t *texture = gs_texrender_get_texture(input);
	if (!texture) {
		return;
	}
	if (radius <= 1) {
		data->alpha_blur_output = create_or_reset_texrender(data->alpha_blur_output, GS_R16F);
		texrender_set_texture(texture, data->alpha_blur_output);
		return;
	}
	if (!data->effect_dual_kawase_downsample || !data->effect_dual_kawase_upsample) {
		return;
	}
	// Unless the source border is ignored, treat everything outside the
	// source as transparent, as the triangular blur does.
	const char *technique = ignore_border ? "Draw" : "DrawBorder";
	const uint32_t width = gs_texture_get_width(texture);
	const uint32_t height = gs_texture_get_height(texture);
	set_blending_parameters();

	int last_pass = 1;
	// Down Sampling Loop
	for (int i = 2; i <= radius; i *= 2) {
		texture = sample(data, false, texture, i, width, height, technique);
		last_pass = i;
	}
	int residual = radius - last_pass;
	if (residual > 0) {
		int next_pass = last_pass * 2;
		float ratio = (float)residual / (float)(next_pass - last_pass);

		// Downsample one more step, then back up, keeping the end of the
		// downsample loop (in render2) aside for the mix.
		texture = sample(data, false, texture, next_pass, width, height, technique);
		gs_texrender_t *base = data->render2;
		data->render2 = data->spare;
		texture = sample(data, true, texture, last_pass, width, height, technique);
		// Mix the end of the downsample loop with the additional step,
		// by the residual ratio.
		texture = mix_textures(data, gs_texrender_get_texture(base), texture, ratio);
		data->spare = base;
	}
	// Upsample Loop
	for (int i = last_pass / 2; i >= 1; i /= 2) {
		texture = sample(data, true, texture, i, width, height, technique);
	}
	gs_blend_state_pop();

	// The last pass is full size: take its target as the output instead of
	// copying it.
	gs_texrender_t *tmp = data->alpha_blur_output;
	data->alpha_blur_output = data->render;
	data->render = tmp;
}
