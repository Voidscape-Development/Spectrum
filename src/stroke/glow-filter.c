#include "glow.h"
#include <math.h>

static const struct stroke_keys keys = {
	.source = "glow_source",
	.padding = "glow_padding",
	.fill_type = "glow_fill_type",
	.fill_color = "glow_fill_color",
	.fill_source = "glow_fill_source",
	.gradient = "glow_gradient_",
};

static const char *glow_filter_name(void *unused)
{
	UNUSED_PARAMETER(unused);
	return obs_module_text("GlowFilter");
}

static const char *shadow_filter_name(void *unused)
{
	UNUSED_PARAMETER(unused);
	return obs_module_text("ShadowFilter");
}

static void glow_filter_update(void *data, obs_data_t *settings)
{
	glow_filter_data_t *filter = data;
	struct stroke_base *b = &filter->base;
	stroke_base_update(b, settings);

	filter->glow_size = (float)obs_data_get_double(settings, "glow_size");
	filter->intensity = (float)obs_data_get_double(settings, "glow_intensity") / 100.0f;
	filter->blur_type = (enum blur_type)obs_data_get_int(settings, "blur_type");
	vec4_from_rgba_srgb(&filter->glow_color_srgb, (uint32_t)obs_data_get_int(settings, keys.fill_color));
	filter->glow_position = (enum glow_position)obs_data_get_int(settings, "glow_position");
	corners_update(&b->corners, settings, obs_data_get_int(settings, "corner_glow") != CORNER_GLOW_OFF);

	const bool shadow = filter->filter_type == FILTER_TYPE_SHADOW;
	const bool outer = filter->glow_position == GLOW_POSITION_OUTER;
	const double offset = shadow ? obs_data_get_double(settings, "glow_offset_distance") : 0.0;
	if (b->padding == PADDING_AUTO && outer) {
		b->padding_amount = (uint32_t)(filter->glow_size * 3.5 + offset);
	}
	b->pad = outer ? b->padding_amount : 0;

	// The mask shader divides by the threshold.
	filter->threshold = fmaxf(
		(float)obs_data_get_double(settings, outer ? "threshold_outer" : "threshold_inner") / 100.0f, 0.0001f);

	const double angle = RAD(obs_data_get_double(settings, "glow_offset_angle"));
	filter->offset_texel.x = shadow ? (float)(offset * cos(angle)) : 0.0f;
	filter->offset_texel.y = shadow ? (float)(offset * sin(angle)) : 0.0f;

	b->skip = !shadow && filter->glow_size <= 0.01 && !b->fill;
}

static const struct stroke_ops ops = {
	.update = glow_filter_update,
	.draw = glow_draw,
	.output = glow_output,
};

static void *filter_create(obs_data_t *settings, obs_source_t *source, enum filter_type type)
{
	glow_filter_data_t *filter = bzalloc(sizeof(glow_filter_data_t));
	filter->filter_type = type;
	stroke_base_init(&filter->base, source, &keys, &ops);
	alpha_blur_load(&filter->blur);
	load_glow_effect(filter);
	obs_source_update(source, settings);
	return filter;
}

static void *glow_filter_create(obs_data_t *settings, obs_source_t *source)
{
	return filter_create(settings, source, FILTER_TYPE_GLOW);
}

static void *shadow_filter_create(obs_data_t *settings, obs_source_t *source)
{
	return filter_create(settings, source, FILTER_TYPE_SHADOW);
}

static void glow_filter_destroy(void *data)
{
	glow_filter_data_t *filter = data;
	obs_enter_graphics();
	gs_texrender_destroy(filter->alpha_mask_texrender);
	alpha_blur_destroy(&filter->blur);
	obs_leave_graphics();
	stroke_base_free(&filter->base);
	bfree(filter);
}

static void glow_filter_video_tick(void *data, float seconds)
{
	glow_filter_data_t *filter = data;
	stroke_base_tick(&filter->base, seconds, false);
	// Animated corners change the glow's shape: draw it all again.
	if (corners_tick(&filter->base.corners, seconds))
		filter->base.rendered = false;
}

static bool setting_glow_position_modified(void *data, obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	const enum glow_position position = (enum glow_position)obs_data_get_int(settings, "glow_position");
	if (position != GLOW_POSITION_INNER && position != GLOW_POSITION_OUTER) {
		return true;
	}
	const bool inner = position == GLOW_POSITION_INNER;
	setting_visibility("ignore_source_border", inner, props);
	// data: the source version, which can fill the shape.
	setting_visibility("fill", !inner && data, props);
	setting_visibility("threshold_inner", inner, props);
	setting_visibility("threshold_outer", !inner, props);
	stroke_base_padding_visibility(props, settings, &keys, !inner);
	return true;
}

static void add_slider(obs_properties_t *props, const char *name, const char *label, double min, double max,
		       double step, const char *suffix)
{
	obs_property_t *p = obs_properties_add_float_slider(props, name, obs_module_text(label), min, max, step);
	obs_property_float_set_suffix(p, suffix);
}

static obs_properties_t *properties(void *data, bool is_source, enum filter_type filter_type)
{
	const bool shadow = filter_type == FILTER_TYPE_SHADOW;
	obs_properties_t *props = obs_properties_create();
	obs_properties_set_param(props, data, NULL);

	if (is_source) {
		stroke_base_source_property(props, keys.source, "StrokeSource.Source");
	}

	obs_property_t *p = obs_properties_add_list(props, "glow_position",
						    obs_module_text("GlowShadowFilter.Position"), OBS_COMBO_TYPE_LIST,
						    OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(p,
				  obs_module_text(shadow ? "ShadowFilter.PositionOuter" : "GlowFilter.PositionOuter"),
				  GLOW_POSITION_OUTER);
	obs_property_list_add_int(p,
				  obs_module_text(shadow ? "ShadowFilter.PositionInner" : "GlowFilter.PositionInner"),
				  GLOW_POSITION_INNER);
	obs_property_set_modified_callback2(p, setting_glow_position_modified, (void *)is_source);

	obs_properties_add_bool(props, "ignore_source_border", obs_module_text("StrokeCommon.IgnoreSourceBorder"));
	if (is_source) {
		obs_properties_add_bool(props, "fill", obs_module_text("GlowShadowFilter.FillSource"));
	}
	stroke_base_padding_properties(props, &keys);

	p = obs_properties_add_list(props, "blur_type", obs_module_text("GlowShadowFilter.BlurType"),
				    OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(p, obs_module_text("GlowShadowFilter.BlurType.Triangular"), BLUR_TYPE_TRIANGULAR);
	obs_property_list_add_int(p, obs_module_text("GlowShadowFilter.BlurType.DualKawase"), BLUR_TYPE_DUAL_KAWASE);

	add_slider(props, "threshold_inner", "StrokeFilter.MaskThreshold", 0.0, 100.0, 0.01, "%");
	add_slider(props, "threshold_outer", "StrokeFilter.MaskThreshold", 0.0, 100.0, 0.01, "%");
	add_slider(props, "glow_size", "GlowShadowFilter.Size", 0.0, 100.0, 1.0, "px");
	add_slider(props, "glow_intensity", "GlowShadowFilter.Intensity", 0.0, 400.0, 0.1, "%");
	if (shadow) {
		add_slider(props, "glow_offset_angle", "ShadowFilter.OffsetAngle", -180.0, 180.0, 0.1, "°");
		add_slider(props, "glow_offset_distance", "ShadowFilter.OffsetDistance", 0, 50, 1.0, "px");
	}
	corners_properties(props, true);

	stroke_base_fill_properties(props, data, &keys, "GlowFilter.GradientStrengthFill");
	return props;
}

static obs_properties_t *glow_filter_properties(void *data)
{
	return properties(data, false, FILTER_TYPE_GLOW);
}

static obs_properties_t *glow_source_properties(void *data)
{
	return properties(data, true, FILTER_TYPE_GLOW);
}

static obs_properties_t *shadow_filter_properties(void *data)
{
	return properties(data, false, FILTER_TYPE_SHADOW);
}

static obs_properties_t *shadow_source_properties(void *data)
{
	return properties(data, true, FILTER_TYPE_SHADOW);
}

static void defaults(obs_data_t *settings, uint32_t color)
{
	obs_data_set_default_double(settings, "glow_size", 4.0);
	obs_data_set_default_double(settings, "glow_intensity", 100.0);
	obs_data_set_default_int(settings, "glow_fill_type", FILL_TYPE_COLOR);
	obs_data_set_default_int(settings, "glow_fill_color", color);
	obs_data_set_default_int(settings, "glow_position", GLOW_POSITION_OUTER);
	obs_data_set_default_double(settings, "threshold_outer", 100.0);
	obs_data_set_default_double(settings, "threshold_inner", 0.0);
	stroke_base_defaults(settings, &keys);
}

static void glow_filter_defaults(obs_data_t *settings)
{
	defaults(settings, DEFAULT_COLOR_GLOW);
	obs_data_set_default_double(settings, "glow_offset_angle", 0.0);
	obs_data_set_default_double(settings, "glow_offset_distance", 0.0);
}

static void shadow_filter_defaults(obs_data_t *settings)
{
	defaults(settings, DEFAULT_COLOR_SHADOW);
	obs_data_set_default_int(settings, "blur_type", BLUR_TYPE_TRIANGULAR);
	obs_data_set_default_double(settings, "glow_offset_angle", 45.0);
	obs_data_set_default_double(settings, "glow_offset_distance", 10.0);
	obs_data_set_default_bool(settings, "ignore_source_border", true);
}

#define GLOW_INFO                                                                                  \
	.destroy = glow_filter_destroy, .update = glow_filter_update, .video_tick = glow_filter_video_tick, \
	STROKE_BASE_CALLBACKS
#define GLOW_FILTER_INFO .type = OBS_SOURCE_TYPE_FILTER, .output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB, GLOW_INFO
#define GLOW_SOURCE_INFO                                                                                 \
	.type = OBS_SOURCE_TYPE_INPUT, .output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB, \
	.icon_type = OBS_ICON_TYPE_COLOR, GLOW_INFO

struct obs_source_info spectrum_glow_filter = {
	.id = "spectrum_glow_filter",
	.get_name = glow_filter_name,
	.create = glow_filter_create,
	.get_properties = glow_filter_properties,
	.get_defaults = glow_filter_defaults,
	GLOW_FILTER_INFO,
};

struct obs_source_info spectrum_glow_source = {
	.id = "spectrum_glow_source",
	.get_name = glow_filter_name,
	.create = glow_filter_create,
	.get_properties = glow_source_properties,
	.get_defaults = glow_filter_defaults,
	GLOW_SOURCE_INFO,
};

struct obs_source_info spectrum_shadow_filter = {
	.id = "spectrum_shadow_filter",
	.get_name = shadow_filter_name,
	.create = shadow_filter_create,
	.get_properties = shadow_filter_properties,
	.get_defaults = shadow_filter_defaults,
	GLOW_FILTER_INFO,
};

struct obs_source_info spectrum_shadow_source = {
	.id = "spectrum_shadow_source",
	.get_name = shadow_filter_name,
	.create = shadow_filter_create,
	.get_properties = shadow_source_properties,
	.get_defaults = shadow_filter_defaults,
	GLOW_SOURCE_INFO,
};
