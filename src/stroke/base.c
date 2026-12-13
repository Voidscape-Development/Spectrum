#include "base.h"
#include "../common/fx-filter.h"

struct find_ctx {
	obs_source_t *source;
	bool found;
};

static void find_source(obs_source_t *parent, obs_source_t *child, void *param)
{
	UNUSED_PARAMETER(parent);
	struct find_ctx *ctx = param;
	ctx->found |= child == ctx->source;
}

// Whether source is root or drawn somewhere inside it.
static bool draws_source(obs_source_t *root, obs_source_t *source)
{
	struct find_ctx ctx = {source, root == source};
	if (root && !ctx.found) {
		obs_source_enum_full_tree(root, find_source, &ctx);
	}
	return ctx.found;
}

// A cached result goes stale when a source it draws changes its settings (an
// image relinked or swapped, text edited), which neither the size nor our own
// settings show. Video sources apply updates in their video_tick, on the
// graphics thread like stroke_base_tick, so the refs can be read safely here.
static void source_updated(void *data, calldata_t *cd)
{
	struct stroke_base *b = data;
	obs_source_t *source = calldata_ptr(cd, "source");
	if (!b->cache || !b->cache_valid || !(obs_source_get_output_flags(source) & OBS_SOURCE_VIDEO)) {
		return;
	}
	obs_source_t *input = b->is_filter ? obs_source_get_ref(obs_filter_get_parent(b->context))
					   : source_ref_get(&b->input_ref);
	obs_source_t *fill = source_ref_get(&b->fill_ref);
	if (draws_source(input, source) || draws_source(fill, source)) {
		b->cache_valid = false;
	}
	obs_source_release(input);
	obs_source_release(fill);
}

void stroke_base_init(struct stroke_base *b, obs_source_t *source, const struct stroke_keys *keys,
		      const struct stroke_ops *ops)
{
	b->context = source;
	b->keys = keys;
	b->ops = ops;
	b->is_source = obs_source_get_type(source) == OBS_SOURCE_TYPE_INPUT;
	b->is_filter = obs_source_get_type(source) == OBS_SOURCE_TYPE_FILTER;
	source_ref_init(&b->input_ref);
	source_ref_init(&b->fill_ref);
	gradient_init(&b->gradient, source, keys->gradient);
	signal_handler_connect(obs_get_signal_handler(), "source_update", source_updated, b);
}

void stroke_base_free(struct stroke_base *b)
{
	signal_handler_disconnect(obs_get_signal_handler(), "source_update", source_updated, b);
	obs_enter_graphics();
	gs_effect_destroy(b->effect);
	gs_texrender_destroy(b->input_texrender);
	gs_texrender_destroy(b->output_texrender);
	gs_texrender_destroy(b->source_texrender);
	gs_texrender_destroy(b->fill_texrender);
	corners_free(&b->corners);
	obs_leave_graphics();

	source_ref_free(&b->input_ref);
	source_ref_free(&b->fill_ref);
	gradient_free(&b->gradient);
}

void stroke_base_update(struct stroke_base *b, obs_data_t *settings)
{
	const struct stroke_keys *k = b->keys;
	b->fill_type = (enum fill_type)obs_data_get_int(settings, k->fill_type);
	vec4_from_rgba(&b->color, (uint32_t)obs_data_get_int(settings, k->fill_color));
	b->fill = obs_data_get_bool(settings, "fill");
	b->ignore_source_border = obs_data_get_bool(settings, "ignore_source_border");
	b->padding = (enum padding_type)obs_data_get_int(settings, k->padding);
	b->padding_amount = b->padding == PADDING_MANUAL ? (uint32_t)obs_data_get_int(settings, "padding_amount") : 0;
	b->overflow = b->padding != PADDING_NONE && obs_data_get_bool(settings, "padding_overflow");

	// Resolved on the graphics thread, in video_tick.
	if (b->is_source) {
		source_ref_set_name(&b->input_ref, obs_data_get_string(settings, k->source));
	}
	source_ref_set_name(&b->fill_ref, obs_data_get_string(settings, k->fill_source));
	gradient_update(&b->gradient, settings);

	b->cache = obs_data_get_bool(settings, "cache_result");
	b->cache_refresh = (float)obs_data_get_double(settings, "cache_refresh");
	b->cache_valid = false;
}

bool stroke_base_tick(struct stroke_base *b, float seconds, bool crop)
{
	source_ref_tick(&b->fill_ref, seconds);
	gradient_tick(&b->gradient, seconds);
	if (b->is_source) {
		source_ref_tick(&b->input_ref, seconds);
	}

	// Keep the sources we draw showing/active while we are, as a scene
	// would. A filter follows its parent, while it is enabled.
	obs_source_t *owner = b->is_filter ? obs_filter_get_parent(b->context) : b->context;
	const bool enabled = !b->is_filter || obs_source_enabled(b->context);
	source_ref_update_activation(&b->fill_ref, owner, enabled && b->fill_type == FILL_TYPE_SOURCE, seconds);
	if (b->is_source) {
		source_ref_update_activation(&b->input_ref, owner, true, seconds);
	}

	uint32_t width = 0;
	uint32_t height = 0;
	if (b->is_filter) {
		obs_source_t *target = obs_filter_get_target(b->context);
		if (!target) {
			return true;
		}
		width = obs_source_get_base_width(target);
		height = obs_source_get_base_height(target);
		b->source_width = width;
		b->source_height = height;
	} else {
		obs_source_t *input = source_ref_get(&b->input_ref);
		if (input) {
			width = obs_source_get_width(input);
			height = obs_source_get_height(input);
			obs_source_release(input);
		}
	}

	const bool grow = !crop && !b->overflow && width && height;
	b->output_width = grow ? width + 2 * b->pad : width;
	b->output_height = grow ? height + 2 * b->pad : height;

	// With caching, keep the last result while it is still valid.
	bool keep = b->cache && b->cache_valid && b->output_width == b->cache_w && b->output_height == b->cache_h &&
		    !gradient_is_animated(&b->gradient);
	if (keep && b->cache_refresh > 0.0f) {
		b->cache_timer += seconds;
		if (b->cache_timer >= b->cache_refresh) {
			b->cache_timer = 0.0f;
			keep = false;
		}
	}
	if (!keep) {
		b->rendered = false;
	}
	return keep;
}

// Draws the source (or the filter's target) into input_texrender, with
// `pad` px of padding on each side.
static void render_input(struct stroke_base *b)
{
	gs_effect_t *effect = b->effect;
	b->input_texture_generated = false;
	if (!effect) {
		return;
	}

	gs_texture_t *texture = NULL;
	// Sources draw an SDR stroke/glow of their input, so work in SDR (OBS
	// tonemaps an HDR input when rendering it as SDR). Filters work in the
	// space they're drawn into (see filter_working_space), so HDR (float)
	// content isn't clamped to 8-bit SDR.
	enum gs_color_space space = GS_CS_SRGB;
	if (b->is_source) {
		obs_source_t *input = source_ref_get_safe(&b->input_ref, b->context);
		if (!input) {
			return;
		}
		b->source_width = obs_source_get_width(input);
		b->source_height = obs_source_get_height(input);
		texture = render_source_to_texture(input, &b->source_texrender);
		obs_source_release(input);
		// No size yet (e.g. still loading): nothing to draw.
		if (!texture || !b->source_width || !b->source_height) {
			return;
		}
	} else {
		const enum gs_color_space current_space = gs_get_color_space();
		space = filter_working_space(b->context, 1, &current_space);
	}
	b->working_space = space;
	const enum gs_color_format format = gs_get_format_from_space(space);
	b->input_texrender = create_or_reset_texrender(b->input_texrender, format);
	if (b->is_filter &&
	    !obs_source_process_filter_begin_with_color_space(b->context, format, space, OBS_NO_DIRECT_RENDERING)) {
		return;
	}

	b->width = b->source_width + 2 * b->pad;
	b->height = b->source_height + 2 * b->pad;
	struct vec2 mul_val, add_val;
	vec2_set(&mul_val, (float)b->width / (float)b->source_width, (float)b->height / (float)b->source_height);
	vec2_set(&add_val, -(float)b->pad / (float)b->source_width, -(float)b->pad / (float)b->source_height);
	if (b->param_mul_val) {
		gs_effect_set_vec2(b->param_mul_val, &mul_val);
	}
	if (b->param_add_val) {
		gs_effect_set_vec2(b->param_add_val, &add_val);
	}
	if (texture) {
		gs_effect_set_texture(b->param_image, texture);
	}

	if (gs_texrender_begin_with_color_space(b->input_texrender, b->width, b->height, space)) {
		set_blending_parameters();
		gs_ortho(0.0f, (float)b->width, 0.0f, (float)b->height, -100.0f, 100.0f);
		if (b->param_uv_size) {
			struct vec2 uv_size;
			vec2_set(&uv_size, (float)b->width, (float)b->height);
			gs_effect_set_vec2(b->param_uv_size, &uv_size);
		}
		set_encode_input(effect, space);
		if (texture) {
			while (gs_effect_loop(effect, "DrawCropPad"))
				gs_draw_sprite(texture, 0, b->width, b->height);
		} else {
			obs_source_process_filter_tech_end(b->context, effect, b->width, b->height, "DrawCropPad");
		}
		gs_texrender_end(b->input_texrender);
		gs_blend_state_pop();
		b->input_texture_generated = true;
	}
}

static void render(struct stroke_base *b)
{
	// Reuse this frame's result for further views (preview, projectors),
	// unless one wants a different color space.
	if (b->rendered && (b->is_source || b->working_space == gs_get_color_space())) {
		b->ops->output(b);
		return;
	}
	if (b->rendering || b->skip) {
		if (b->is_filter) {
			obs_source_skip_video_filter(b->context);
		}
		return;
	}

	b->rendering = true;
	render_input(b);
	if (b->input_texture_generated) {
		b->ops->draw(b);
		b->ops->output(b);
		b->rendered = true;
		b->cache_valid = true;
		b->cache_w = b->output_width;
		b->cache_h = b->output_height;
	} else if (b->is_filter) {
		obs_source_skip_video_filter(b->context);
	}
	b->rendering = false;
}

// During a Move Transition between two filters of the same kind, render with
// their settings interpolated, then restore this filter's own.
void stroke_base_video_render(void *data, gs_effect_t *effect)
{
	UNUSED_PARAMETER(effect);
	struct stroke_base *b = data;
	obs_source_t *to = NULL;
	const float t = fx_move_target(b->context, &to);
	if (!to) {
		render(b);
		return;
	}
	obs_data_t *own = obs_source_get_settings(b->context);
	obs_data_t *other = obs_source_get_settings(to);
	obs_data_t *mix = fx_lerp_settings(own, other, t);
	b->ops->update(b, mix);
	b->rendered = false;
	render(b);
	b->ops->update(b, own);
	obs_data_release(mix);
	obs_data_release(other);
	obs_data_release(own);
}

uint32_t stroke_base_width(void *data)
{
	return ((struct stroke_base *)data)->output_width;
}

uint32_t stroke_base_height(void *data)
{
	return ((struct stroke_base *)data)->output_height;
}

// A filter works in the space it is drawn into where it can (including HDR),
// so report that. Sources draw a color or SDR-rendered fill: SDR sRGB.
enum gs_color_space stroke_base_color_space(void *data, size_t count, const enum gs_color_space *preferred_spaces)
{
	struct stroke_base *b = data;
	return b->is_filter ? filter_working_space(b->context, count, preferred_spaces) : GS_CS_SRGB;
}

bool stroke_base_bind_fill(struct stroke_base *b, gs_eparam_t *param_texture, gs_eparam_t *param_color,
			   const struct vec4 *color)
{
	gs_texture_t *texture = NULL;
	if (b->fill_type == FILL_TYPE_SOURCE) {
		obs_source_t *fill_source = source_ref_get_safe(&b->fill_ref, b->context);
		if (fill_source) {
			texture = render_source_to_texture(fill_source, &b->fill_texrender);
		}
		obs_source_release(fill_source);
	} else if (b->fill_type == FILL_TYPE_GRADIENT) {
		// Float, so the gradient is only quantised (and dithered) on
		// output.
		texture = gradient_render_fill(&b->gradient, b->width, b->height);
	}

	if (texture) {
		if (param_texture) {
			gs_effect_set_texture(param_texture, texture);
		}
	} else if (param_color) {
		struct vec4 clear_color;
		vec4_zero(&clear_color);
		gs_effect_set_vec4(param_color, b->fill_type == FILL_TYPE_COLOR ? color : &clear_color);
	}

	const bool gradient_shape = b->fill_type == FILL_TYPE_GRADIENT_ACROSS &&
				    gradient_bind_lut(&b->gradient, b->effect);
	if (b->param_fill_gradient) {
		gs_effect_set_float(b->param_fill_gradient, gradient_shape ? 1.0f : 0.0f);
	}
	return !texture;
}

gs_texture_t *stroke_base_result(struct stroke_base *b)
{
	gs_texture_t *texture = b->effect ? gs_texrender_get_texture(b->output_texrender) : NULL;
	if (!texture && b->is_filter) {
		obs_source_skip_video_filter(b->context);
	}
	return texture;
}

void stroke_base_draw_output(struct stroke_base *b, gs_texture_t *texture, uint32_t w, uint32_t h, bool linear_srgb)
{
	gs_effect_t *effect = b->effect;
	const enum gs_color_space space = b->working_space;
	if (b->is_filter && !obs_source_process_filter_begin_with_color_space(
				    b->context, gs_get_format_from_space(space), space, OBS_NO_DIRECT_RENDERING)) {
		return;
	}
	gs_effect_set_texture(b->param_output_image, texture);
	set_hdr_output(effect, b->is_source ? GS_CS_SRGB : space);

	gs_matrix_push();
	if (b->overflow) {
		gs_matrix_translate3f(-(float)b->pad, -(float)b->pad, 0.0f);
	}
	if (b->is_source) {
		const bool previous = gs_framebuffer_srgb_enabled();
		gs_enable_framebuffer_srgb(linear_srgb);
		while (gs_effect_loop(effect, "DrawOutput"))
			gs_draw_sprite(NULL, 0, w, h);
		gs_enable_framebuffer_srgb(previous);
	} else {
		obs_source_process_filter_tech_end(b->context, effect, w, h, "DrawOutput");
	}
	gs_matrix_pop();
}

void stroke_base_defaults(obs_data_t *settings, const struct stroke_keys *keys)
{
	// Pad automatically and draw the padding outside the source's bounds,
	// so a new outer stroke/glow isn't clipped at the source's edge and the
	// source doesn't move or resize.
	obs_data_set_default_int(settings, keys->padding, PADDING_AUTO);
	obs_data_set_default_bool(settings, "padding_overflow", true);
	corners_defaults(settings);
	gradient_defaults(settings, keys->gradient);
}

void stroke_base_padding_visibility(obs_properties_t *props, obs_data_t *settings, const struct stroke_keys *keys,
				    bool shown)
{
	const enum padding_type padding = (enum padding_type)obs_data_get_int(settings, keys->padding);
	setting_visibility(keys->padding, shown, props);
	setting_visibility("padding_amount", shown && padding == PADDING_MANUAL, props);
	setting_visibility("padding_overflow", shown && padding != PADDING_NONE, props);
}

static bool padding_modified(void *priv, obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	// The position callback (called first) hides the list where padding
	// doesn't apply.
	stroke_base_padding_visibility(props, settings, priv, obs_property_visible(p));
	return true;
}

void stroke_base_padding_properties(obs_properties_t *props, const struct stroke_keys *keys)
{
	obs_property_t *p = obs_properties_add_list(props, keys->padding, obs_module_text("StrokeFilter.Padding"),
						    OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.Padding.None"), PADDING_NONE);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.Padding.Auto"), PADDING_AUTO);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.Padding.Manual"), PADDING_MANUAL);
	obs_property_set_modified_callback2(p, padding_modified, (void *)keys);

	p = obs_properties_add_int_slider(props, "padding_amount", obs_module_text("StrokeFilter.Padding.Amount"), 0,
					  4000, 1);
	obs_property_int_set_suffix(p, "px");

	p = obs_properties_add_bool(props, "padding_overflow", obs_module_text("StrokeFilter.Padding.Overflow"));
	obs_property_set_long_description(p, obs_module_text("StrokeFilter.Padding.Overflow.Description"));
}

void stroke_base_source_property(obs_properties_t *props, const char *name, const char *label)
{
	obs_property_t *p = obs_properties_add_list(props, name, obs_module_text(label), OBS_COMBO_TYPE_EDITABLE,
						    OBS_COMBO_FORMAT_STRING);
	obs_enum_sources(add_source_to_list, p);
	obs_enum_scenes(add_source_to_list, p);
	obs_property_list_insert_string(p, 0, obs_module_text("StrokeCommon.None"), "");
}

static bool fill_type_modified(void *priv, obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	const struct stroke_keys *keys = priv;
	const enum fill_type fill_type = (enum fill_type)obs_data_get_int(settings, keys->fill_type);
	gradient_set_visible(props, keys->gradient,
			     fill_type == FILL_TYPE_GRADIENT || fill_type == FILL_TYPE_GRADIENT_ACROSS);
	if (fill_type == FILL_TYPE_GRADIENT) {
		gradient_refresh_visibility(props, keys->gradient, settings);
	} else if (fill_type == FILL_TYPE_GRADIENT_ACROSS) {
		gradient_hide_geometry(props, keys->gradient);
	}
	setting_visibility(keys->fill_color, fill_type == FILL_TYPE_COLOR, props);
	setting_visibility(keys->fill_source, fill_type == FILL_TYPE_SOURCE, props);
	return true;
}

void stroke_base_fill_properties(obs_properties_t *props, struct stroke_base *b, const struct stroke_keys *keys,
				 const char *gradient_shape_label)
{
	obs_property_t *p = obs_properties_add_list(props, keys->fill_type, obs_module_text("StrokeFilter.FillType"),
						    OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.ColorFill"), FILL_TYPE_COLOR);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.SourceFill"), FILL_TYPE_SOURCE);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.GradientFill"), FILL_TYPE_GRADIENT);
	obs_property_list_add_int(p, obs_module_text(gradient_shape_label), FILL_TYPE_GRADIENT_ACROSS);
	obs_property_set_modified_callback2(p, fill_type_modified, (void *)keys);

	obs_properties_add_color_alpha(props, keys->fill_color, obs_module_text("StrokeFilter.ColorFill"));
	stroke_base_source_property(props, keys->fill_source, "StrokeFilter.SourceFill");
	gradient_properties(props, keys->gradient, b ? &b->gradient : NULL);

	p = obs_properties_add_bool(props, "cache_result", obs_module_text("Cache.Result"));
	obs_property_set_long_description(p, obs_module_text("Cache.Result.Description"));
	p = obs_properties_add_float_slider(props, "cache_refresh", obs_module_text("Cache.Refresh"), 0.0, 60.0, 0.1);
	obs_property_float_set_suffix(p, "s");
}
