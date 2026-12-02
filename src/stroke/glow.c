#include "glow.h"

void load_glow_effect(glow_filter_data_t *filter)
{
	struct stroke_base *b = &filter->base;
	const struct effect_param_binding params[] = {
		STROKE_BASE_PARAMS(b),
		EFFECT_PARAM("input_image", filter->param_glow_image),
		EFFECT_PARAM("glow_mask", filter->param_glow_mask),
		EFFECT_PARAM("glow_fill_source", filter->param_glow_fill_source),
		EFFECT_PARAM("glow_fill_color", filter->param_glow_fill_color),
		EFFECT_PARAM("intensity", filter->param_glow_intensity),
		EFFECT_PARAM("offset", filter->param_offset_texel),
		EFFECT_PARAM("fill_behind", filter->param_glow_fill_behind),
		EFFECT_PARAM("threshold", filter->param_threshold),
		EFFECT_PARAM("dither_size", filter->param_dither_size),
		EFFECT_PARAM("content_linear", filter->param_content_linear),
		EFFECT_PARAM("decode_output", filter->param_decode_output),
		EFFECT_PARAM("corner_mask", filter->param_corner_mask),
		EFFECT_PARAM("corner_use", filter->param_corner_use),
		EFFECT_PARAM("corner_inner", filter->param_corner_inner),
	};
	LOAD_EFFECT(&b->effect, b->is_filter ? "/shaders/stroke/glow.effect" : "/shaders/stroke/glow_source.effect",
		    params);
}

static void set_float(gs_eparam_t *param, float value)
{
	if (param) {
		gs_effect_set_float(param, value);
	}
}

void glow_output(void *data)
{
	glow_filter_data_t *filter = data;
	struct stroke_base *b = &filter->base;
	gs_texture_t *texture = stroke_base_result(b);
	if (!texture) {
		return;
	}

	// The output texture is the padded size; draw all of it. Inner glows
	// have no padding.
	const uint32_t width = gs_texture_get_width(texture);
	const uint32_t height = gs_texture_get_height(texture);
	struct vec2 v;
	vec2_set(&v, 1.0f, 1.0f);
	if (b->param_mul_val) {
		gs_effect_set_vec2(b->param_mul_val, &v);
	}
	vec2_zero(&v);
	if (b->param_add_val) {
		gs_effect_set_vec2(b->param_add_val, &v);
	}
	vec2_set(&v, (float)width, (float)height);
	if (filter->param_dither_size) {
		gs_effect_set_vec2(filter->param_dither_size, &v);
	}

	const bool color_fill = b->fill_type == FILL_TYPE_COLOR;
	const bool linear_srgb = gs_get_linear_srgb() || (color_fill && b->color.w < 1.0f);
	if (b->is_source) {
		set_float(filter->param_content_linear, (color_fill && linear_srgb) ? 1.0f : 0.0f);
		set_float(filter->param_decode_output, (!color_fill && linear_srgb) ? 1.0f : 0.0f);
	} else if (filter->param_glow_image) {
		gs_effect_set_texture(filter->param_glow_image, gs_texrender_get_texture(b->input_texrender));
	}
	stroke_base_draw_output(b, texture, width, height, linear_srgb);
}

// Corner bracket uniforms (see corners.h): their coverage, applied to the
// glow or to the shape mask that casts it.
static void bind_corners(glow_filter_data_t *data)
{
	const bool on = data->corner_mask && data->param_corner_mask;
	if (on)
		gs_effect_set_texture(data->param_corner_mask, data->corner_mask);
	gs_effect_set_float(data->param_corner_use, on ? (float)data->base.corners.glow : 0.0f);
	gs_effect_set_float(data->param_corner_inner, data->glow_position == GLOW_POSITION_INNER ? 1.0f : 0.0f);
}

// The shape to blur: the input's alpha against the threshold.
static void render_glow_alpha_mask(glow_filter_data_t *data)
{
	struct stroke_base *b = &data->base;
	gs_texture_t *input_texture = gs_texrender_get_texture(b->input_texrender);
	if (!b->effect || !input_texture) {
		return;
	}

	struct vec4 frame;
	vec4_set(&frame, (float)b->pad, (float)b->pad, (float)(b->width - b->pad), (float)(b->height - b->pad));
	data->corner_mask =
		corners_render_mask(&b->corners, input_texture, b->width, b->height, data->threshold, &frame);
	bind_corners(data);
	gs_effect_set_texture(b->param_image, input_texture);
	set_float(data->param_threshold, data->threshold);

	data->alpha_mask_texrender = create_or_reset_texrender(data->alpha_mask_texrender, GS_R16F);
	set_blending_parameters();
	if (gs_texrender_begin(data->alpha_mask_texrender, b->width, b->height)) {
		gs_ortho(0.0f, (float)b->width, 0.0f, (float)b->height, -100.0f, 100.0f);
		while (gs_effect_loop(b->effect, "ThresholdMask"))
			gs_draw_sprite(NULL, 0, b->width, b->height);
		gs_texrender_end(data->alpha_mask_texrender);
	}
	gs_blend_state_pop();
}

// Draws the glow from the blurred mask into output_texrender.
static void render_glow_filter(glow_filter_data_t *data)
{
	struct stroke_base *b = &data->base;
	gs_texture_t *blur_mask_texture = gs_texrender_get_texture(data->blur.alpha_blur_output);
	gs_texture_t *input_texture = gs_texrender_get_texture(b->input_texrender);
	if (!b->effect || !input_texture || !blur_mask_texture) {
		return;
	}

	gs_effect_set_texture(b->param_image, input_texture);
	gs_effect_set_texture(data->param_glow_mask, blur_mask_texture);
	if (data->param_offset_texel) {
		struct vec2 scaled_texel;
		vec2_set(&scaled_texel, data->offset_texel.x / b->width, data->offset_texel.y / b->height);
		gs_effect_set_vec2(data->param_offset_texel, &scaled_texel);
	}
	set_float(data->param_glow_intensity, data->intensity);
	set_float(data->param_glow_fill_behind, b->fill ? 1.0f : 0.0f);
	set_float(data->param_threshold, data->threshold);
	bind_corners(data);

	const bool linear_srgb = gs_get_linear_srgb() || b->color.w < 1.0f;
	const struct vec4 *color = b->is_source && linear_srgb ? &data->glow_color_srgb : &b->color;
	const bool fill_color =
		stroke_base_bind_fill(b, data->param_glow_fill_source, data->param_glow_fill_color, color);

	char technique[32];
	snprintf(technique, sizeof(technique), "%s%s",
		 data->glow_position == GLOW_POSITION_OUTER ? "FilterOuterGlow" : "FilterInnerGlow",
		 fill_color ? "Color" : "Source");

	b->output_texrender = create_or_reset_texrender(b->output_texrender, GS_RGBA16F);
	set_blending_parameters();
	if (gs_texrender_begin(b->output_texrender, b->width, b->height)) {
		gs_ortho(0.0f, (float)b->width, 0.0f, (float)b->height, -100.0f, 100.0f);
		while (gs_effect_loop(b->effect, technique))
			gs_draw_sprite(NULL, 0, b->width, b->height);
		gs_texrender_end(b->output_texrender);
	}
	gs_blend_state_pop();
}

void glow_draw(void *data)
{
	glow_filter_data_t *filter = data;
	struct stroke_base *b = &filter->base;

	// The shape mask, blurred, then colored.
	render_glow_alpha_mask(filter);
	if (filter->blur_type == BLUR_TYPE_TRIANGULAR) {
		alpha_blur(filter->glow_size, b->ignore_source_border, &filter->blur, filter->alpha_mask_texrender);
	} else {
		dual_kawase_blur((int)filter->glow_size, b->ignore_source_border, &filter->blur,
				 filter->alpha_mask_texrender);
	}
	render_glow_filter(filter);
}
