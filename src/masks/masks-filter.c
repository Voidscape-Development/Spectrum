#include "masks-filter.h"
#include "masks.h"
#include "obs-utils.h"

static bool setting_mask_type_modified(void *data, obs_properties_t *props, obs_property_t *p, obs_data_t *settings);

static const char *mask_filter_name(void *unused)
{
	UNUSED_PARAMETER(unused);
	return obs_module_text("MaskFilter");
}

static void *mask_filter_create(obs_data_t *settings, obs_source_t *source)
{
	mask_filter_data_t *filter = bzalloc(sizeof(mask_filter_data_t));

	filter->source_data = mask_source_create(settings);
	filter->shape_data = mask_shape_create();
	filter->gradient_data = mask_gradient_create();
	filter->bsm_data = mask_bsm_create();
	filter->chroma_key_data = mask_chroma_key_create();
	filter->feather_data = mask_feather_create();

	filter->base = bzalloc(sizeof(base_filter_data_t));
	filter->base->context = source;
	filter->base->input_texrender = create_or_reset_texrender(NULL, GS_RGBA);
	filter->base->output_texrender = create_or_reset_texrender(NULL, GS_RGBA);
	filter->base->output_effect = load_shader_effect(NULL, "/shaders/masks/render_output.effect");
	if (filter->base->output_effect) {
		filter->base->param_output_image =
			gs_effect_get_param_by_name(filter->base->output_effect, "output_image");
	}

	filter->svg_data = mask_svg_create(settings, filter->base);

	filter->color_adj_data = bzalloc(sizeof(color_adjustments_data_t));

	obs_source_update(source, settings);

	return filter;
}

static void mask_filter_destroy(void *data)
{
	mask_filter_data_t *filter = data;

	mask_source_destroy(filter->source_data);
	mask_shape_destroy(filter->shape_data);
	mask_gradient_destroy(filter->gradient_data);
	mask_chroma_key_destroy(filter->chroma_key_data);
	mask_bsm_destroy(filter->bsm_data);
	mask_feather_destroy(filter->feather_data);
	mask_svg_destroy(filter->svg_data);

	obs_enter_graphics();
	gs_texrender_destroy(filter->base->input_texrender);
	gs_texrender_destroy(filter->base->output_texrender);
	gs_effect_destroy(filter->base->output_effect);
	obs_leave_graphics();

	bfree(filter->base);
	bfree(filter->color_adj_data);
	bfree(filter);
}

static uint32_t mask_filter_width(void *data)
{
	mask_filter_data_t *filter = data;
	return filter->base->width;
}

static uint32_t mask_filter_height(void *data)
{
	mask_filter_data_t *filter = data;
	return filter->base->height;
}

static void mask_filter_update(void *data, obs_data_t *settings)
{
	mask_filter_data_t *filter = data;
	if (filter->base->width > 0 && (float)obs_data_get_double(settings, "shape_center_x") < -1.e8) {
		double width = (double)obs_source_get_width(filter->base->context);
		double height = (double)obs_source_get_height(filter->base->context);
		obs_data_set_double(settings, "shape_center_x", width / 2.0);
		obs_data_set_double(settings, "position_x", width / 2.0);
		obs_data_set_double(settings, "shape_center_y", height / 2.0);
		obs_data_set_double(settings, "position_y", height / 2.0);
	}
	if (filter->base->width > 0 && (float)obs_data_get_double(settings, "mask_gradient_position") < -1.e8) {
		double width = (double)obs_source_get_width(filter->base->context);
		obs_data_set_double(settings, "mask_gradient_position", width / 2.0);
	}
	if (!filter->source_size_set &&
	    mask_shape_set_source_size(settings, filter->base->width, filter->base->height)) {
		filter->source_size_set = true;
		obs_source_update_properties(filter->base->context);
	}
	filter->base->mask_effect = (uint32_t)obs_data_get_int(settings, "mask_effect");
	filter->base->mask_type = (uint32_t)obs_data_get_int(settings, "mask_type");

	color_adjustments_update(filter->color_adj_data, settings);

	mask_shape_update(filter->shape_data, filter->base, settings);
	mask_source_update(filter->source_data, settings);
	mask_gradient_update(filter->gradient_data, settings);
	mask_bsm_update(filter->bsm_data, settings);
	mask_chroma_key_update(filter->chroma_key_data, settings);
	mask_feather_update(filter->feather_data, settings);
	mask_svg_update(filter->svg_data, filter->base, settings);
}

// Only the BSM mask (and unknown types) render through the input/output
// texrenders; every other type draws straight through the filter.
static bool mask_filter_multi_pass(mask_filter_data_t *filter)
{
	const uint32_t type = filter->base->mask_type;
	return type == MASK_TYPE_BSM || type < MASK_TYPE_SHAPE || type > MASK_TYPE_SVG;
}

static void draw_output(mask_filter_data_t *filter)
{
	const enum gs_color_space preferred_spaces[] = {
		GS_CS_SRGB,
		GS_CS_SRGB_16F,
		GS_CS_709_EXTENDED,
	};

	const enum gs_color_space source_space = obs_source_get_color_space(
		obs_filter_get_target(filter->base->context), OBS_COUNTOF(preferred_spaces), preferred_spaces);

	const enum gs_color_format format = gs_get_format_from_space(source_space);

	if (!obs_source_process_filter_begin_with_color_space(filter->base->context, format, source_space,
							      OBS_NO_DIRECT_RENDERING)) {
		return;
	}

	gs_texture_t *texture = gs_texrender_get_texture(filter->base->output_texrender);
	if (filter->base->param_output_image) {
		gs_effect_set_texture(filter->base->param_output_image, texture);
	}

	obs_source_process_filter_end(filter->base->context, filter->base->output_effect, filter->base->width,
				      filter->base->height);
}

static void render_mask(mask_filter_data_t *filter)
{
	float f = 0.0f;
	obs_source_t *filter_to_source = NULL;
	if (move_get_transition_filter)
		f = move_get_transition_filter(filter->base->context, &filter_to_source);
	mask_filter_data_t *filter_to = obs_obj_get_data(filter_to_source);
	if (filter_to && (filter->base->mask_effect != filter_to->base->mask_effect ||
			  filter_to->base->mask_type != filter->base->mask_type)) {
		if (f > 0.5f) {
			f = (f - 0.5f) * 2.0f;
		} else {
			f *= 2.0f;
		}
		filter_to = NULL;
	}

	switch (filter->base->mask_type) {
	case MASK_TYPE_SHAPE:
		render_shape_mask(filter->shape_data, filter->base, filter->color_adj_data,
				  filter_to ? filter_to->shape_data : NULL,
				  filter_to ? filter_to->color_adj_data : NULL, f);
		break;
	case MASK_TYPE_SOURCE:
		render_source_mask(filter->source_data, filter->base, filter->color_adj_data);
		break;
	case MASK_TYPE_IMAGE:
		render_image_mask(filter->source_data, filter->base, filter->color_adj_data);
		break;
	case MASK_TYPE_GRADIENT:
		render_gradient_mask(filter->gradient_data, filter->base, filter->color_adj_data);
		break;
	case MASK_TYPE_BSM:
		render_bsm_mask(filter->bsm_data, filter->base, filter->color_adj_data);
		break;
	case MASK_TYPE_CHROMA_KEY:
		render_chroma_key_mask(filter->chroma_key_data, filter->base);
		break;
	case MASK_TYPE_FEATHER:
		render_feather_mask(filter->feather_data, filter->base);
		break;
	case MASK_TYPE_SVG:
		render_mask_svg(filter->svg_data, filter->base, filter->color_adj_data);
		break;
	}
}

static void mask_filter_video_render(void *data, gs_effect_t *effect)
{
	UNUSED_PARAMETER(effect);
	mask_filter_data_t *filter = data;

	if (!mask_filter_multi_pass(filter)) {
		render_mask(filter);
		return;
	}

	if (!filter->base->rendered) {
		get_input_source(filter->base);
		if (!filter->base->input_texture_generated) {
			obs_source_skip_video_filter(filter->base->context);
			return;
		}
		render_mask(filter);
		filter->base->rendered = true;
	}
	draw_output(filter);
}

static obs_properties_t *mask_filter_properties(void *data)
{
	mask_filter_data_t *filter = data;

	obs_properties_t *props = obs_properties_create();
	obs_properties_set_param(props, filter, NULL);

	obs_property_t *mask_effect_list = obs_properties_add_list(
		props, "mask_effect", obs_module_text("MaskFilter.Effect"), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(mask_effect_list, obs_module_text(MASK_EFFECT_ALPHA_LABEL), MASK_EFFECT_ALPHA);
	obs_property_list_add_int(mask_effect_list, obs_module_text(MASK_EFFECT_ADJUSTMENT_LABEL),
				  MASK_EFFECT_ADJUSTMENT);

	obs_property_set_modified_callback2(mask_effect_list, setting_mask_type_modified, data);

	obs_property_t *mask_type_list = obs_properties_add_list(props, "mask_type", obs_module_text("MaskFilter.Type"),
								 OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);

	obs_property_list_add_int(mask_type_list, obs_module_text(MASK_TYPE_SHAPE_LABEL), MASK_TYPE_SHAPE);
	obs_property_list_add_int(mask_type_list, obs_module_text(MASK_TYPE_SOURCE_LABEL), MASK_TYPE_SOURCE);
	obs_property_list_add_int(mask_type_list, obs_module_text(MASK_TYPE_IMAGE_LABEL), MASK_TYPE_IMAGE);
	obs_property_list_add_int(mask_type_list, obs_module_text(MASK_TYPE_GRADIENT_LABEL), MASK_TYPE_GRADIENT);
	obs_property_list_add_int(mask_type_list, obs_module_text(MASK_TYPE_BSM_LABEL), MASK_TYPE_BSM);
	obs_property_list_add_int(mask_type_list, obs_module_text(MASK_TYPE_CHROMA_KEY_LABEL), MASK_TYPE_CHROMA_KEY);
	obs_property_list_add_int(mask_type_list, obs_module_text(MASK_TYPE_FEATHER_LABEL), MASK_TYPE_FEATHER);
	obs_property_list_add_int(mask_type_list, obs_module_text(MASK_TYPE_SVG_LABEL), MASK_TYPE_SVG);

	obs_property_set_modified_callback2(mask_type_list, setting_mask_type_modified, data);

	source_mask_top_properties(props, filter->source_data);
	shape_mask_top_properties(props);
	bsm_mask_top_properties(props);

	color_adjustments_properties(props);

	source_mask_bot_properties(props, filter->source_data);
	shape_mask_bot_properties(props, filter->base->context, filter->shape_data);
	gradient_mask_properties(props);
	mask_chroma_key_properties(props);
	feather_mask_properties(props);
	mask_svg_properties(props, filter->svg_data);

	return props;
}

// Every property whose visibility depends on the mask type. All are hidden,
// then the ones belonging to the selected type are shown again.
static const char *const mask_type_props[] = {
	"mask_source",
	"mask_source_image",
	"mask_source_scaling_type",
	"mask_source_scaling_group",
	"mask_source_group",
	"source_mask_compression_group",
	"shape_type",
	"shape_relative",
	"shape_frame_check",
	"rectangle_source_group",
	"rectangle_rounded_corners_group",
	"shape_feather_group",
	"scale_position_group",
	"mask_gradient_group",
	"bsm_mask_source",
	"bsm_time",
	"bsm_freeze",
	"key_type",
	"show_matte",
	"mask_advanced_key_group",
	"mask_super_key_group",
	"mask_feather_group",
	"mask_svg_group",
	"mask_svg_advanced_group",
};

// Also the modified callback of "mask_effect".
static bool setting_mask_type_modified(void *data, obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	mask_filter_data_t *filter = data;
	const uint32_t mask_type = (uint32_t)obs_data_get_int(settings, "mask_type");
	const int64_t mask_effect = obs_data_get_int(settings, "mask_effect");
	const bool alpha = mask_effect == MASK_EFFECT_ALPHA;

	setting_visibility("mask_adjustments_group", mask_effect == MASK_EFFECT_ADJUSTMENT, props);

	if (mask_type < MASK_TYPE_SHAPE || mask_type > MASK_TYPE_SVG) {
		return false;
	}
	for (size_t i = 0; i < OBS_COUNTOF(mask_type_props); i++) {
		setting_visibility(mask_type_props[i], false, props);
	}

	switch (mask_type) {
	case MASK_TYPE_SHAPE:
		setting_visibility("shape_type", true, props);
		setting_visibility("shape_relative", true, props);
		setting_visibility("shape_frame_check", alpha, props);
		setting_visibility("rectangle_source_group", true, props);
		setting_visibility("rectangle_rounded_corners_group", true, props);
		setting_visibility("shape_feather_group", true, props);
		setting_visibility("scale_position_group", alpha, props);
		set_shape_settings_visibility(filter->shape_data, props, p, settings);
		break;
	case MASK_TYPE_SOURCE:
	case MASK_TYPE_IMAGE:
		setting_visibility(mask_type == MASK_TYPE_SOURCE ? "mask_source" : "mask_source_image", true, props);
		setting_visibility("mask_source_scaling_type", true, props);
		setting_visibility("mask_source_scaling_group",
				   obs_data_get_int(settings, "mask_source_scaling_type") == MASK_SOURCE_SCALING_MANUAL,
				   props);
		setting_visibility("mask_source_group", true, props);
		setting_visibility("source_mask_compression_group", true, props);
		setting_mask_source_filter_modified(props, p, settings);
		break;
	case MASK_TYPE_GRADIENT:
		setting_visibility("mask_gradient_group", true, props);
		break;
	case MASK_TYPE_BSM:
		setting_visibility("bsm_mask_source", true, props);
		setting_visibility("bsm_time", true, props);
		setting_visibility("bsm_freeze", alpha, props);
		break;
	case MASK_TYPE_CHROMA_KEY: {
		const int64_t key_type = obs_data_get_int(settings, "key_type");
		setting_visibility("key_type", true, props);
		setting_visibility("show_matte", true, props);
		setting_visibility("mask_advanced_key_group", key_type == KEY_ADVANCED, props);
		setting_visibility("mask_super_key_group", key_type == KEY_SUPER, props);
		break;
	}
	case MASK_TYPE_FEATHER:
		setting_visibility("mask_feather_group", true, props);
		break;
	case MASK_TYPE_SVG:
		setting_visibility("mask_svg_group", true, props);
		setting_visibility("mask_svg_advanced_group", true, props);
		break;
	}
	return true;
}

static void mask_filter_video_tick(void *data, float seconds)
{
	mask_filter_data_t *filter = data;
	obs_source_t *target = obs_filter_get_target(filter->base->context);
	if (!target) {
		return;
	}
	filter->base->width = (uint32_t)obs_source_get_base_width(target);
	filter->base->height = (uint32_t)obs_source_get_base_height(target);

	// Shape sizes default to the source size, which is only known once
	// the filter is attached, so re-run the update the first time it is.
	if (!filter->source_size_set && filter->base->width > 0) {
		obs_source_update(filter->base->context, NULL);
	}

	obs_source_t *parent = obs_filter_get_parent(filter->base->context);
	mask_source_tick(filter->source_data, parent, seconds);
	if (filter->base->mask_type == MASK_TYPE_SHAPE && filter->base->mask_effect == MASK_EFFECT_ALPHA)
		mask_tick_item_crop(filter->base);
	if (!mask_filter_multi_pass(filter)) {
		return;
	}

	filter->base->rendered = false;
	filter->base->input_texture_generated = false;
	bsm_mask_tick(filter->bsm_data, parent, seconds);
}

static void mask_filter_defaults(obs_data_t *settings)
{
	obs_data_set_default_int(settings, "mask_effect", MASK_EFFECT_ALPHA);
	obs_data_set_default_int(settings, "mask_type", MASK_TYPE_SHAPE);

	color_adjustments_defaults(settings);
	mask_shape_defaults(settings);
	mask_gradient_defaults(settings);
	mask_source_defaults(settings);
	mask_bsm_defaults(settings);
	mask_chroma_key_defaults(settings);
}

void get_input_source(base_filter_data_t *filter)
{
	// Use the OBS default effect file as our effect.
	gs_effect_t *pass_through = obs_get_base_effect(OBS_EFFECT_DEFAULT);

	// Set up our color space info.
	const enum gs_color_space preferred_spaces[] = {
		GS_CS_SRGB,
		GS_CS_SRGB_16F,
		GS_CS_709_EXTENDED,
	};

	const enum gs_color_space source_space = obs_source_get_color_space(
		obs_filter_get_target(filter->context), OBS_COUNTOF(preferred_spaces), preferred_spaces);

	const enum gs_color_format format = gs_get_format_from_space(source_space);

	// Set up our input_texrender to catch the output texture.
	filter->input_texrender = create_or_reset_texrender(filter->input_texrender, GS_RGBA);

	// Start the rendering process with our correct color space params,
	// And set up your texrender to recieve the created texture.
	if (obs_source_process_filter_begin_with_color_space(filter->context, format, source_space,
							     OBS_NO_DIRECT_RENDERING) &&
	    gs_texrender_begin(filter->input_texrender, filter->width, filter->height)) {

		set_blending_parameters();
		gs_ortho(0.0f, (float)filter->width, 0.0f, (float)filter->height, -100.0f, 100.0f);
		// The incoming source is pre-multiplied alpha, so use the
		// OBS default effect "DrawAlphaDivide" technique to convert
		// the colors back into non-pre-multiplied space.
		obs_source_process_filter_tech_end(filter->context, pass_through, filter->width, filter->height,
						   "DrawAlphaDivide");
		gs_texrender_end(filter->input_texrender);
		gs_blend_state_pop();
		filter->input_texture_generated = true;
	}
}

struct obs_source_info spectrum_mask_filter = {
	.id = "spectrum_mask_filter",
	.version = 2,
	.type = OBS_SOURCE_TYPE_FILTER,
	.output_flags = OBS_SOURCE_VIDEO | OBS_SOURCE_SRGB,
	.get_name = mask_filter_name,
	.create = mask_filter_create,
	.destroy = mask_filter_destroy,
	.update = mask_filter_update,
	.video_render = mask_filter_video_render,
	.video_tick = mask_filter_video_tick,
	.get_width = mask_filter_width,
	.get_height = mask_filter_height,
	.get_properties = mask_filter_properties,
	.get_defaults = mask_filter_defaults,
};
