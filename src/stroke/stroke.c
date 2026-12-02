#include "stroke.h"
#include <math.h>

void load_jump_flood_sdf_effect(stroke_filter_data_t *filter)
{
	struct stroke_base *b = &filter->base;
	const struct effect_param_binding params[] = {
		STROKE_BASE_PARAMS(b),
		EFFECT_PARAM("threshold", filter->param_threshold),
		EFFECT_PARAM("overlay", filter->param_overlay),
		EFFECT_PARAM("distance_field", filter->param_distance_field),
		EFFECT_PARAM("stroke_offset", filter->param_stroke_offset),
		EFFECT_PARAM("stroke_extent", filter->param_stroke_extent),
		EFFECT_PARAM("stroke_fill_color", filter->param_stroke_color),
		EFFECT_PARAM("stroke_fill_source", filter->param_fill_source),
		EFFECT_PARAM("contour_offset", filter->param_contour_offset),
		EFFECT_PARAM("contour_spacing", filter->param_contour_spacing),
		EFFECT_PARAM("contour_falloff_start", filter->param_contour_falloff_start),
		EFFECT_PARAM("contour_falloff_end", filter->param_contour_falloff_end),
		EFFECT_PARAM("contour_spacing_power", filter->param_contour_spacing_power),
		EFFECT_PARAM("infill", filter->param_infill),
		EFFECT_PARAM("dash_enabled", filter->param_dash_enabled),
		EFFECT_PARAM("arc_field", filter->param_arc_field),
		EFFECT_PARAM("arc_size", filter->param_arc_size),
		EFFECT_PARAM("dash_period", filter->param_dash_period),
		EFFECT_PARAM("dash_length", filter->param_dash_length),
		EFFECT_PARAM("dash_round", filter->param_dash_round),
		EFFECT_PARAM("dash_phase", filter->param_dash_phase),
	};
	LOAD_EFFECT(&b->effect,
		    b->is_source ? "/shaders/stroke/jump-flood-sdf-source.effect"
				 : "/shaders/stroke/jump-flood-sdf.effect",
		    params);
}

static void set_float(gs_eparam_t *param, float value)
{
	if (param) {
		gs_effect_set_float(param, value);
	}
}

static void set_uv_size(struct stroke_base *b)
{
	if (b->param_uv_size) {
		struct vec2 uv_size;
		vec2_set(&uv_size, (float)b->width, (float)b->height);
		gs_effect_set_vec2(b->param_uv_size, &uv_size);
	}
}

bool stroke_is_inner(const stroke_filter_data_t *data)
{
	return data->stroke_position == STROKE_POSITION_INNER || data->stroke_position == STROKE_POSITION_INNER_CONTOUR;
}

bool stroke_is_contour(const stroke_filter_data_t *data)
{
	return data->stroke_position == STROKE_POSITION_OUTER_CONTOUR ||
	       data->stroke_position == STROKE_POSITION_INNER_CONTOUR;
}

bool stroke_has_dashes(const stroke_filter_data_t *data)
{
	return data->dash_style == STROKE_DASH_DASHED || data->dash_style == STROKE_DASH_DOTTED;
}

// Finds the nearest edge of the source for every pixel within extent
// (data->distance_field).
static void render_jf_field(stroke_filter_data_t *data, float extent)
{
	struct stroke_base *b = &data->base;
	gs_texture_t *input = gs_texrender_get_texture(b->input_texrender);
	data->distance_field = b->effect && input
				       ? jf_field(b->effect, input, b->width, b->height, data->jump_flood_threshold,
						  extent, &data->buffer_a, &data->buffer_b)
				       : NULL;
}

// Measures the arc length along every outline of the input, for dashes and
// contour corners (see jump-flood-common.effect), into data->arc_field (NULL
// when unused), then finds the corners.
static void render_jf_arc(stroke_filter_data_t *data)
{
	struct stroke_base *b = &data->base;
	gs_texture_t *input = gs_texrender_get_texture(b->input_texrender);
	const bool corners = b->corners.enabled && b->corners.mode == CORNER_MODE_CONTOUR;
	data->arc_field = b->effect && input && (stroke_has_dashes(data) || corners)
				  ? jf_arc(b->effect, input, b->width, b->height, data->jump_flood_threshold,
					   &data->arc_a, &data->arc_b)
				  : NULL;
	corners_render(&b->corners, b->effect, input, gs_texrender_get_texture(data->arc_field), b->width, b->height,
		       data->jump_flood_threshold);
}

// Dash uniforms for the stroke passes.
static void set_dash_params(stroke_filter_data_t *data)
{
	struct stroke_base *b = &data->base;
	gs_texture_t *field = gs_texrender_get_texture(data->arc_field);
	const bool enabled = stroke_has_dashes(data) && field;
	set_float(data->param_dash_enabled, enabled ? 1.0f : 0.0f);
	if (!enabled)
		return;

	float length;
	bool round;
	if (data->dash_style == STROKE_DASH_DOTTED) {
		// Dots as wide as the stroke, `gap` apart.
		length = fmaxf(data->stroke_size, 1.0f);
		round = true;
	} else {
		length = fmaxf(data->dash_length, 1.0f);
		round = data->dash_cap == STROKE_DASH_CAP_ROUND;
	}
	const float period = length + fmaxf(data->dash_gap, 0.0f);
	// Offset and marching ants, as a fraction of a period.
	const double shift = ((double)data->dash_offset + (double)data->dash_speed * data->dash_time) / (double)period;

	gs_effect_set_texture(data->param_arc_field, field);
	struct vec2 size;
	vec2_set(&size, (float)(b->width + 1), (float)(b->height + 1));
	gs_effect_set_vec2(data->param_arc_size, &size);
	gs_effect_set_float(data->param_dash_period, period);
	gs_effect_set_float(data->param_dash_length, length);
	gs_effect_set_float(data->param_dash_round, round ? 1.0f : 0.0f);
	gs_effect_set_float(data->param_dash_phase, (float)(shift - floor(shift)));
}

// Draws the stroke from the distance field into output_texrender.
static void render_jf_distance(stroke_filter_data_t *data)
{
	struct stroke_base *b = &data->base;
	gs_effect_t *effect = b->effect;
	gs_texture_t *overlay_texture = gs_texrender_get_texture(b->input_texrender);
	gs_texture_t *field_texture = gs_texrender_get_texture(data->distance_field);
	if (!effect || !overlay_texture || !field_texture) {
		return;
	}

	// Float output so contour falloff gradients can be dithered on output
	// instead of being quantised (banded) here.
	b->output_texrender = create_or_reset_texrender(b->output_texrender, GS_RGBA16F);

	if (data->param_distance_field) {
		gs_effect_set_texture(data->param_distance_field, field_texture);
	}
	if (data->param_overlay) {
		gs_effect_set_texture(data->param_overlay, overlay_texture);
	}
	set_float(data->param_threshold, data->jump_flood_threshold);
	set_float(data->param_stroke_offset, data->stroke_offset);
	if (data->param_contour_offset) {
		float offset_pct = fmodf(-data->contour_offset, 100.0f) / 100.01f;
		offset_pct = offset_pct >= 0.0f ? offset_pct : 1.0f + offset_pct;
		gs_effect_set_float(data->param_contour_offset,
				    offset_pct * (data->contour_spacing + data->stroke_size));
	}
	set_float(data->param_contour_spacing, data->contour_spacing);
	set_float(data->param_stroke_extent,
		  stroke_is_contour(data) ? data->stroke_size : data->stroke_offset + data->stroke_size);
	set_float(data->param_contour_falloff_start, data->contour_falloff_start);
	set_float(data->param_contour_falloff_end, data->contour_falloff_end);
	set_float(data->param_contour_spacing_power, data->contour_spacing_power);
	set_float(data->param_infill, b->fill ? 1.0f : 0.0f);

	const bool fill_color = stroke_base_bind_fill(b, data->param_fill_source, data->param_stroke_color, &b->color);

	set_dash_params(data);
	struct vec4 frame;
	vec4_set(&frame, (float)b->pad, (float)b->pad, (float)(b->width - b->pad), (float)(b->height - b->pad));
	corners_bind(&b->corners, effect, gs_texrender_get_texture(data->arc_field), b->width, b->height, &frame);
	set_uv_size(b);

	char technique[32];
	snprintf(technique, sizeof(technique), "Draw%s%s%s", stroke_is_contour(data) ? "Contour" : "Stroke",
		 stroke_is_inner(data) ? "Inner" : "", fill_color ? "Color" : "Source");

	set_blending_parameters();
	if (gs_texrender_begin(b->output_texrender, b->width, b->height)) {
		gs_ortho(0.0f, (float)b->width, 0.0f, (float)b->height, -100.0f, 100.0f);
		while (gs_effect_loop(effect, technique))
			gs_draw_sprite(field_texture, 0, b->width, b->height);
		gs_texrender_end(b->output_texrender);
	}
	gs_blend_state_pop();
}

void stroke_draw(void *data)
{
	stroke_filter_data_t *filter = data;
	struct stroke_base *b = &filter->base;

	// Find the nearest edge of the source for every pixel. Contours can
	// extend across the whole source; strokes only out to their extent.
	const float extent = stroke_is_contour(filter) ? fmaxf((float)b->width, (float)b->height)
						       : filter->stroke_offset + filter->stroke_size;
	render_jf_field(filter, extent);
	// Arc length along the outlines, for dashes and corners.
	render_jf_arc(filter);
	render_jf_distance(filter);
	filter->redraw_stroke = false;
}

void stroke_output(void *data)
{
	stroke_filter_data_t *filter = data;
	struct stroke_base *b = &filter->base;

	// A cached result with marching dashes: keep the distance and arc
	// fields, but draw the stroke again.
	if (filter->redraw_stroke && !b->rendering) {
		filter->redraw_stroke = false;
		b->rendering = true;
		render_jf_distance(filter);
		b->rendering = false;
	}

	gs_texture_t *texture = stroke_base_result(b);
	if (!texture) {
		return;
	}

	// Crop the padding back off for inner strokes (which only pad to treat
	// the source border as an edge). Must not modify b->width/height, as
	// this is also called for repeat renders within the same frame.
	uint32_t width = b->width;
	uint32_t height = b->height;
	struct vec2 mul_val, add_val;
	vec2_set(&mul_val, 1.0f, 1.0f);
	vec2_zero(&add_val);
	if (stroke_is_inner(filter) && width > 2 * b->pad && height > 2 * b->pad) {
		width -= 2 * b->pad;
		height -= 2 * b->pad;
		vec2_set(&mul_val, (float)width / (float)b->width, (float)height / (float)b->height);
		vec2_set(&add_val, (float)b->pad / (float)b->width, (float)b->pad / (float)b->height);
	}
	if (b->param_mul_val) {
		gs_effect_set_vec2(b->param_mul_val, &mul_val);
	}
	if (b->param_add_val) {
		gs_effect_set_vec2(b->param_add_val, &add_val);
	}
	set_uv_size(b);

	// The input, used to leave untouched pixels undithered. (Effect
	// parameters are cleared after every technique, so set it again.)
	gs_texture_t *input_texture = gs_texrender_get_texture(b->input_texrender);
	if (b->is_filter && filter->param_overlay && input_texture) {
		gs_effect_set_texture(filter->param_overlay, input_texture);
	}

	const bool linear_srgb = b->fill_type == FILL_TYPE_COLOR ? gs_get_linear_srgb() || b->color.w < 1.0f
								 : gs_framebuffer_srgb_enabled();
	stroke_base_draw_output(b, texture, width, height, linear_srgb);
}
