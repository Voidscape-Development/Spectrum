#include "stroke.h"
#include <math.h>

static const struct stroke_keys keys = {
	.source = "stroke_source",
	.padding = "stroke_padding",
	.fill_type = "stroke_fill_type",
	.fill_color = "stroke_fill_color",
	.fill_source = "stroke_fill_source",
	.gradient = "stroke_gradient_",
};

static const char *stroke_filter_name(void *unused)
{
	UNUSED_PARAMETER(unused);
	return obs_module_text("StrokeFilter");
}

static void stroke_filter_update(void *data, obs_data_t *settings)
{
	stroke_filter_data_t *filter = data;
	struct stroke_base *b = &filter->base;
	stroke_base_update(b, settings);

	filter->stroke_size = (float)obs_data_get_double(settings, "stroke_size");
	filter->stroke_offset = (float)obs_data_get_double(settings, "stroke_offset");
	filter->stroke_position = (enum stroke_position)obs_data_get_int(settings, "stroke_position");
	filter->contour_spacing = (float)obs_data_get_double(settings, "contour_spacing");
	filter->contour_offset = (float)obs_data_get_double(settings, "contour_offset");
	filter->contour_falloff_start = (float)obs_data_get_double(settings, "contour_falloff_start");
	filter->contour_falloff_end = (float)obs_data_get_double(settings, "contour_falloff_end");
	filter->contour_spacing_power = (float)obs_data_get_double(settings, "contour_spacing_power");

	filter->dash_style = (enum stroke_dash_style)obs_data_get_int(settings, "stroke_dash_style");
	filter->dash_length = (float)obs_data_get_double(settings, "stroke_dash_length");
	filter->dash_gap = (float)obs_data_get_double(settings, "stroke_dash_gap");
	filter->dash_cap = (enum stroke_dash_cap)obs_data_get_int(settings, "stroke_dash_cap");
	filter->dash_offset = (float)obs_data_get_double(settings, "stroke_dash_offset");
	filter->dash_speed = (float)obs_data_get_double(settings, "stroke_dash_speed");
	corners_update(&b->corners, settings, filter->dash_style == STROKE_DASH_CORNERS);

	const bool inner = stroke_is_inner(filter);
	if (b->padding == PADDING_AUTO && filter->stroke_position == STROKE_POSITION_OUTER) {
		// Round up and leave a pixel for the anti-aliased outer edge.
		// Mitred corners of outlines can reach further.
		const bool mitres = b->corners.enabled && b->corners.sharp && b->corners.mode == CORNER_MODE_CONTOUR;
		b->padding_amount =
			(uint32_t)ceilf((filter->stroke_size + filter->stroke_offset) * (mitres ? 2.0f : 1.0f)) + 1;
	}
	// Inner strokes only pad to treat the source border as an edge.
	b->pad = inner ? !b->ignore_source_border : b->padding_amount;

	const double threshold =
		obs_data_get_double(settings, inner ? "jump_flood_threshold_inner" : "jump_flood_threshold_outer");
	filter->jump_flood_threshold = (float)fmin(fmax(threshold, 0.01), 99.99) / 100.0f;
	b->skip = filter->stroke_size <= 0.01;
}

static const struct stroke_ops ops = {
	.update = stroke_filter_update,
	.draw = stroke_draw,
	.output = stroke_output,
};

static void *stroke_filter_create(obs_data_t *settings, obs_source_t *source)
{
	stroke_filter_data_t *filter = bzalloc(sizeof(stroke_filter_data_t));
	stroke_base_init(&filter->base, source, &keys, &ops);
	load_jump_flood_sdf_effect(filter);
	obs_source_update(source, settings);
	return filter;
}

static void stroke_filter_destroy(void *data)
{
	stroke_filter_data_t *filter = data;
	obs_enter_graphics();
	gs_texrender_destroy(filter->buffer_a);
	gs_texrender_destroy(filter->buffer_b);
	gs_texrender_destroy(filter->arc_a);
	gs_texrender_destroy(filter->arc_b);
	obs_leave_graphics();
	stroke_base_free(&filter->base);
	bfree(filter);
}

static void stroke_filter_video_tick(void *data, float seconds)
{
	stroke_filter_data_t *filter = data;
	struct stroke_base *b = &filter->base;
	const bool keep = stroke_base_tick(b, seconds, stroke_is_inner(filter));

	// Marching ants. A cached result keeps its distance and arc fields and
	// only draws the stroke again (see stroke_output).
	if (stroke_has_dashes(filter) && filter->dash_speed != 0.0f) {
		filter->dash_time += seconds;
		if (keep)
			filter->redraw_stroke = true;
	}
	if (corners_tick(&b->corners, seconds) && keep)
		filter->redraw_stroke = true;
}

static bool setting_stroke_position_modified(void *data, obs_properties_t *props, obs_property_t *p,
					     obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	const enum stroke_position position = (enum stroke_position)obs_data_get_int(settings, "stroke_position");
	if (position < STROKE_POSITION_OUTER || position > STROKE_POSITION_INNER_CONTOUR) {
		return true;
	}
	const bool inner = position == STROKE_POSITION_INNER || position == STROKE_POSITION_INNER_CONTOUR;
	const bool contour = position == STROKE_POSITION_OUTER_CONTOUR || position == STROKE_POSITION_INNER_CONTOUR;
	static const char *const contour_props[] = {"contour_spacing", "contour_offset", "contour_spacing_power",
						    "contour_falloff_start", "contour_falloff_end"};
	for (size_t i = 0; i < OBS_COUNTOF(contour_props); i++)
		setting_visibility(contour_props[i], contour, props);
	setting_visibility("ignore_source_border", inner, props);
	setting_visibility("jump_flood_threshold_inner", inner, props);
	setting_visibility("jump_flood_threshold_outer", !inner, props);
	setting_visibility("stroke_offset", !contour, props);
	// data: the source version, which can fill the shape.
	setting_visibility("fill", position == STROKE_POSITION_OUTER && data, props);
	stroke_base_padding_visibility(props, settings, &keys, !inner);
	return true;
}

static bool setting_dash_style_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	enum stroke_dash_style style = (enum stroke_dash_style)obs_data_get_int(settings, "stroke_dash_style");
	setting_visibility("stroke_dash_length", style == STROKE_DASH_DASHED, props);
	setting_visibility("stroke_dash_cap", style == STROKE_DASH_DASHED, props);
	const bool dashes = style == STROKE_DASH_DASHED || style == STROKE_DASH_DOTTED;
	setting_visibility("stroke_dash_gap", dashes, props);
	setting_visibility("stroke_dash_offset", dashes, props);
	setting_visibility("stroke_dash_speed", dashes, props);
	corners_refresh(props, settings, style == STROKE_DASH_CORNERS);
	return true;
}

static void add_slider(obs_properties_t *props, const char *name, const char *label, double min, double max,
		       double step, const char *suffix)
{
	obs_property_t *p = obs_properties_add_float_slider(props, name, obs_module_text(label), min, max, step);
	if (suffix) {
		obs_property_float_set_suffix(p, suffix);
	}
}

static obs_properties_t *properties(void *data, bool is_source)
{
	obs_properties_t *props = obs_properties_create();
	obs_properties_set_param(props, data, NULL);

	if (is_source) {
		stroke_base_source_property(props, keys.source, "StrokeSource.Source");
	}

	obs_property_t *p = obs_properties_add_list(props, "stroke_position",
						    obs_module_text("StrokeFilter.StrokePosition"), OBS_COMBO_TYPE_LIST,
						    OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.StrokePositionOuter"), STROKE_POSITION_OUTER);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.StrokePositionInner"), STROKE_POSITION_INNER);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.StrokePositionOuterContour"),
				  STROKE_POSITION_OUTER_CONTOUR);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.StrokePositionInnerContour"),
				  STROKE_POSITION_INNER_CONTOUR);
	obs_property_set_modified_callback2(p, setting_stroke_position_modified, (void *)is_source);

	obs_properties_add_bool(props, "ignore_source_border", obs_module_text("StrokeCommon.IgnoreSourceBorder"));
	obs_properties_add_bool(props, "fill", obs_module_text("StrokeFilter.FillSource"));
	stroke_base_padding_properties(props, &keys);

	add_slider(props, "jump_flood_threshold_inner", "StrokeFilter.MaskThreshold", 0.0, 100.0, 0.01, "%");
	add_slider(props, "jump_flood_threshold_outer", "StrokeFilter.MaskThreshold", 0.0, 100.0, 0.01, "%");
	add_slider(props, "stroke_size", "StrokeFilter.StrokeSize", 0.0, 2000.0, 1.0, "px");
	add_slider(props, "stroke_offset", "StrokeFilter.StrokeOffset", 0.0, 2000.0, 1.0, "px");
	add_slider(props, "contour_spacing", "StrokeFilter.ContourSpacing", 0.0, 2000.0, 1.0, "px");
	add_slider(props, "contour_spacing_power", "StrokeFilter.ContourSpacingPower", 0.01, 2.0, 0.01, NULL);
	add_slider(props, "contour_offset", "StrokeFilter.ContourOffset", -500.0, 500.0, 0.01, "%");
	add_slider(props, "contour_falloff_start", "StrokeFilter.ContourFalloffStart", 0.0, 2000.0, 1.0, "px");
	add_slider(props, "contour_falloff_end", "StrokeFilter.ContourFalloffEnd", 0.0, 2000.0, 1.0, "px");

	p = obs_properties_add_list(props, "stroke_dash_style", obs_module_text("StrokeFilter.Dash.Style"),
				    OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.Dash.Solid"), STROKE_DASH_SOLID);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.Dash.Dashed"), STROKE_DASH_DASHED);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.Dash.Dotted"), STROKE_DASH_DOTTED);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.Dash.Corners"), STROKE_DASH_CORNERS);
	obs_property_set_long_description(p, obs_module_text("StrokeFilter.Dash.Style.Description"));
	obs_property_set_modified_callback(p, setting_dash_style_modified);

	add_slider(props, "stroke_dash_length", "StrokeFilter.Dash.Length", 1.0, 2000.0, 1.0, "px");
	add_slider(props, "stroke_dash_gap", "StrokeFilter.Dash.Gap", 0.0, 2000.0, 1.0, "px");
	p = obs_properties_add_list(props, "stroke_dash_cap", obs_module_text("StrokeFilter.Dash.Cap"),
				    OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.Dash.Cap.Square"), STROKE_DASH_CAP_SQUARE);
	obs_property_list_add_int(p, obs_module_text("StrokeFilter.Dash.Cap.Round"), STROKE_DASH_CAP_ROUND);
	add_slider(props, "stroke_dash_offset", "StrokeFilter.Dash.Offset", -1000.0, 1000.0, 0.1, "px");
	add_slider(props, "stroke_dash_speed", "StrokeFilter.Dash.Speed", -1000.0, 1000.0, 0.1, "px/s");
	corners_properties(props, false);

	stroke_base_fill_properties(props, data, &keys, "StrokeFilter.GradientAcrossFill");
	return props;
}

static obs_properties_t *stroke_filter_properties(void *data)
{
	return properties(data, false);
}

static obs_properties_t *stroke_source_properties(void *data)
{
	return properties(data, true);
}

static void stroke_filter_defaults(obs_data_t *settings)
{
	obs_data_set_default_double(settings, "stroke_size", 4.0);
	obs_data_set_default_double(settings, "stroke_offset", 0.0);
	obs_data_set_default_int(settings, "stroke_fill_type", FILL_TYPE_COLOR);
	obs_data_set_default_string(settings, "stroke_fill_source", "");
	obs_data_set_default_int(settings, "stroke_fill_color", DEFAULT_COLOR);
	obs_data_set_default_int(settings, "stroke_position", STROKE_POSITION_OUTER);
	obs_data_set_default_bool(settings, "ignore_source_border", true);
	obs_data_set_default_bool(settings, "fill", true);
	obs_data_set_default_double(settings, "contour_spacing", 10.0);
	obs_data_set_default_double(settings, "contour_offset", 0.0);
	obs_data_set_default_double(settings, "contour_spacing_power", 1.0);
	obs_data_set_default_double(settings, "jump_flood_threshold_outer", 100.0);
	obs_data_set_default_double(settings, "jump_flood_threshold_inner", 0.0);
	obs_data_set_default_double(settings, "contour_falloff_start", 0.0);
	obs_data_set_default_double(settings, "contour_falloff_end", 2000.0);
	obs_data_set_default_int(settings, "stroke_dash_style", STROKE_DASH_SOLID);
	obs_data_set_default_double(settings, "stroke_dash_length", 20.0);
	obs_data_set_default_double(settings, "stroke_dash_gap", 10.0);
	obs_data_set_default_int(settings, "stroke_dash_cap", STROKE_DASH_CAP_ROUND);
	obs_data_set_default_double(settings, "stroke_dash_offset", 0.0);
	obs_data_set_default_double(settings, "stroke_dash_speed", 0.0);
	stroke_base_defaults(settings, &keys);
}

#define STROKE_INFO                                                                                  \
	.get_name = stroke_filter_name, .create = stroke_filter_create, .destroy = stroke_filter_destroy, \
	.update = stroke_filter_update, .video_tick = stroke_filter_video_tick,                           \
	.get_defaults = stroke_filter_defaults, STROKE_BASE_CALLBACKS

struct obs_source_info spectrum_stroke_source = {
	.id = "spectrum_stroke_source",
	.type = OBS_SOURCE_TYPE_INPUT,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_CUSTOM_DRAW | OBS_SOURCE_SRGB,
	.get_properties = stroke_source_properties,
	.icon_type = OBS_ICON_TYPE_COLOR,
	STROKE_INFO,
};

struct obs_source_info spectrum_stroke_filter = {
	.id = "spectrum_stroke_filter",
	.type = OBS_SOURCE_TYPE_FILTER,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB | OBS_SOURCE_CUSTOM_DRAW,
	.get_properties = stroke_filter_properties,
	STROKE_INFO,
};
