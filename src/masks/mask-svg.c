#include "mask-svg.h"
#include "obs-utils.h"
#include "utils.h"
#include <math.h>

#ifndef _WIN32
#define min(a, b) (((a) < (b)) ? (a) : (b))
#define max(a, b) (((a) > (b)) ? (a) : (b))
#endif

// svg-utils.cpp
gs_texture_t *gs_texture_from_svg_path(const char *path, int width, int height, int scale_by);
gs_texture_t *gs_texture_from_svg(const char *svg, int width, int height, int scale_by);

static void mask_svg_defaults(obs_data_t *settings, uint32_t width, uint32_t height);
static void render_svg_to_texture(mask_svg_data_t *filter);
static bool svg_anchor_changed(obs_properties_t *props, obs_property_t *property, obs_data_t *settings);
static bool scale_by_changed(obs_properties_t *props, obs_property_t *property, obs_data_t *settings);
static bool input_type_changed(obs_properties_t *props, obs_property_t *property, obs_data_t *settings);

mask_svg_data_t *mask_svg_create(obs_data_t *settings, base_filter_data_t *base)
{
	mask_svg_data_t *data = bzalloc(sizeof(mask_svg_data_t));
	dstr_init_copy(&data->svg_image_path, "!");
	dstr_init_copy(&data->svg_text, "!");

	gs_effect_t *effect = load_shader_effect(NULL, "/shaders/masks/svg-mask.effect");
	data->effect_svg_mask = effect;
	if (effect) {
		data->param_svg_image = gs_effect_get_param_by_name(effect, "svg_image");
		data->param_uv_size = gs_effect_get_param_by_name(effect, "uv_size");
		data->param_svg_uv_size = gs_effect_get_param_by_name(effect, "svg_uv_size");
		data->param_offset = gs_effect_get_param_by_name(effect, "offset");
		data->param_primary_alpha = gs_effect_get_param_by_name(effect, "primary_alpha");
		data->param_secondary_alpha = gs_effect_get_param_by_name(effect, "secondary_alpha");
		data->param_invert = gs_effect_get_param_by_name(effect, "invert");
		data->param_anchor = gs_effect_get_param_by_name(effect, "anchor");
		data->param_rotation_matrix = gs_effect_get_param_by_name(effect, "rotation_matrix");
	}
	color_adjustments_load_params(&data->param_adj, effect);

	da_init(data->textures);

	mask_svg_update(data, base, settings);
	return data;
}

static void destroy_textures(gs_texture_t **textures, size_t num)
{
	for (size_t i = 0; i < num; i++) {
		gs_texture_destroy(textures[i]);
	}
}

void mask_svg_destroy(mask_svg_data_t *data)
{
	obs_enter_graphics();
	gs_effect_destroy(data->effect_svg_mask);
	destroy_textures(data->textures.array, data->textures.num);
	obs_leave_graphics();

	da_free(data->textures);
	dstr_free(&data->svg_image_path);
	dstr_free(&data->svg_text);
	bfree(data);
}

// Presets 1-9 are a 3x3 grid, left to right then top to bottom.
static void set_mask_anchor(mask_svg_data_t *data, int anchor)
{
	if (anchor >= SVG_ANCHOR_TOP_LEFT && anchor <= SVG_ANCHOR_BOTTOM_RIGHT) {
		data->anchor.x = (float)((anchor - SVG_ANCHOR_TOP_LEFT) % 3) / 2.0f;
		data->anchor.y = (float)((anchor - SVG_ANCHOR_TOP_LEFT) / 3) / 2.0f;
	}
}

void mask_svg_update(mask_svg_data_t *data, base_filter_data_t *base, obs_data_t *settings)
{
	uint32_t w = obs_source_get_width(base->context);
	uint32_t h = obs_source_get_height(base->context);

	if (w > 0) {
		obs_data_set_int(settings, "mask_source_width", w);
	} else {
		w = (uint32_t)obs_data_get_int(settings, "mask_source_width");
	}

	if (h > 0) {
		obs_data_set_int(settings, "mask_source_height", h);
	} else {
		h = (uint32_t)obs_data_get_int(settings, "mask_source_height");
	}

	mask_svg_defaults(settings, w, h);

	if (obs_data_get_int(settings, "mask_type") != MASK_TYPE_SVG) {
		return;
	}

	const char *svg_image_path = obs_data_get_string(settings, "mask_svg_image");
	const char *svg_text = obs_data_get_string(settings, "mask_svg_text");

	int input_type = (int)obs_data_get_int(settings, "mask_svg_input_type");
	uint32_t width = (uint32_t)obs_data_get_int(settings, "mask_svg_width");
	uint32_t height = (uint32_t)obs_data_get_int(settings, "mask_svg_height");
	uint32_t scaleBy = (uint32_t)obs_data_get_int(settings, "mask_svg_scale_by");
	uint32_t max_texture_size = (uint32_t)obs_data_get_int(settings, "mask_svg_max_texture_size");

	bool image_path_changed = false;
	bool scaleByChanged = data->scale_by != scaleBy;
	bool maxTextureSizeChanged = data->max_texture_size != max_texture_size;
	bool input_type_changed = data->input_type != input_type;

	if (input_type == SVG_INPUT_TYPE_FILE) {
		bool cur_img_path_zero = data->svg_image_path.len == 0;
		if (!cur_img_path_zero) {
			image_path_changed = dstr_cmp(&data->svg_image_path, svg_image_path) != 0;
		} else {
			image_path_changed = strlen(svg_image_path) > 0;
		}
	} else {
		bool cur_text_zero = data->svg_text.len == 0;
		if (!cur_text_zero) {
			image_path_changed = dstr_cmp(&data->svg_text, svg_text) != 0;
		} else {
			image_path_changed = strlen(svg_text) > 0;
		}
	}

	bool regen_bitmap = image_path_changed || input_type_changed;

	dstr_copy(&data->svg_image_path, svg_image_path);
	dstr_copy(&data->svg_text, svg_text);

	data->input_type = input_type;

	data->target_width = width;
	data->target_height = height;
	data->scale_by = scaleBy;

	data->offset_x = (int)obs_data_get_int(settings, "mask_pos_x");
	data->offset_y = (int)obs_data_get_int(settings, "mask_pos_y");
	data->max_texture_size = max_texture_size;

	data->rotation = (float)obs_data_get_double(settings, "mask_svg_rotation");
	data->invert = obs_data_get_bool(settings, "mask_svg_invert");

	bool empty = (input_type == SVG_INPUT_TYPE_FILE && dstr_is_empty(&data->svg_image_path)) ||
		     (input_type == SVG_INPUT_TYPE_TEXT && dstr_is_empty(&data->svg_text));

	if ((regen_bitmap || scaleByChanged || maxTextureSizeChanged) && !empty) {
		render_svg_to_texture(data);
	}

	const int anchor = (int)obs_data_get_int(settings, "mask_svg_anchor");
	if (anchor == SVG_ANCHOR_MANUAL) {
		data->anchor.x = (float)obs_data_get_double(settings, "mask_svg_anchor_x");
		data->anchor.y = (float)obs_data_get_double(settings, "mask_svg_anchor_y");
	} else {
		set_mask_anchor(data, anchor);
	}

	switch (data->scale_by) {
	case SVG_SCALE_WIDTH:
		data->svg_render_width = data->target_width;
		data->svg_render_height = (uint32_t)((double)data->target_width * (double)data->texture_height /
						     (double)data->texture_width);
		break;
	case SVG_SCALE_HEIGHT:
		data->svg_render_height = data->target_height;
		data->svg_render_width = (uint32_t)((double)data->target_height * (double)data->texture_width /
						    (double)data->texture_height);
		break;
	case SVG_SCALE_BOTH:
		data->svg_render_width = data->target_width;
		data->svg_render_height = data->target_height;
		break;
	}
	if (data->scale_by >= SVG_SCALE_WIDTH && data->scale_by <= SVG_SCALE_BOTH) {
		// The smallest texture is 8px (2^3).
		uint32_t npt =
			next_power_of_2(data->scale_by == SVG_SCALE_HEIGHT ? data->target_height : data->target_width);
		data->textureIndex = min((uint32_t)log2(npt) - 3, data->textures.num - 1);
	}

	float theta = data->rotation * M_PI / 180.0f;
	float x = data->anchor.x * data->svg_render_width;
	float y = data->anchor.y * data->svg_render_height;

	vec4_zero(&(data->rotation_matrix.x));
	vec4_zero(&data->rotation_matrix.y);
	vec4_zero(&data->rotation_matrix.z);
	vec4_zero(&data->rotation_matrix.t);
	data->rotation_matrix.x.x = cosf(theta);
	data->rotation_matrix.x.y = sinf(theta);
	data->rotation_matrix.y.x = -sinf(theta);
	data->rotation_matrix.y.y = cosf(theta);
	data->rotation_matrix.z.x = x - x * cosf(theta) + y * sinf(theta);
	data->rotation_matrix.z.y = y - x * sinf(theta) - y * cosf(theta);
	data->rotation_matrix.z.z = 1.0;
	data->rotation_matrix.t.x = 1.0;
	data->rotation_matrix.t.y = 1.0;
	data->rotation_matrix.t.w = 1.0;
}

static void mask_svg_defaults(obs_data_t *settings, uint32_t width, uint32_t height)
{
	obs_data_set_default_int(settings, "mask_svg_width", 512);
	obs_data_set_default_int(settings, "mask_svg_height", 512);
	obs_data_set_default_int(settings, "mask_pos_x", width / 2);
	obs_data_set_default_int(settings, "mask_pos_y", height / 2);
	obs_data_set_default_int(settings, "mask_svg_anchor", SVG_ANCHOR_CENTER_CENTER);
	obs_data_set_default_bool(settings, "mask_svg_invert", false);
	obs_data_set_default_double(settings, "mask_svg_anchor_x", 0.5);
	obs_data_set_default_double(settings, "mask_svg_anchor_y", 0.5);
	obs_data_set_default_int(settings, "mask_svg_max_texture_size", max(width, height));
	obs_data_set_default_int(settings, "mask_svg_input_type", SVG_INPUT_TYPE_FILE);
}

void mask_svg_properties(obs_properties_t *props, mask_svg_data_t *data)
{
	UNUSED_PARAMETER(data);
	obs_properties_t *mask_svg_group = obs_properties_create();
	obs_properties_t *mask_svg_advanced_group = obs_properties_create();
	obs_property_t *p;

	obs_property_t *input_type = obs_properties_add_list(mask_svg_group, "mask_svg_input_type",
							     obs_module_text("MaskFilter.SvgMask.InputType"),
							     OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);

	obs_property_list_add_int(input_type, obs_module_text(SVG_INPUT_TYPE_FILE_LABEL), SVG_INPUT_TYPE_FILE);

	obs_property_list_add_int(input_type, obs_module_text(SVG_INPUT_TYPE_TEXT_LABEL), SVG_INPUT_TYPE_TEXT);

	obs_property_set_modified_callback(input_type, input_type_changed);

	obs_properties_add_path(mask_svg_group, "mask_svg_image", obs_module_text("MaskFilter.SvgMask.File"),
				OBS_PATH_FILE, "Textures (*.svg);;", NULL);

	obs_properties_add_text(mask_svg_group, "mask_svg_text", obs_module_text("MaskFilter.SvgMask.Text"),
				OBS_TEXT_MULTILINE);

	obs_property_t *anchor = obs_properties_add_list(mask_svg_group, "mask_svg_anchor",
							 obs_module_text("MaskFilter.SvgMask.Anchor"),
							 OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);

	obs_property_list_add_int(anchor, obs_module_text(SVG_ANCHOR_TOP_LEFT_LABEL), SVG_ANCHOR_TOP_LEFT);

	obs_property_list_add_int(anchor, obs_module_text(SVG_ANCHOR_TOP_CENTER_LABEL), SVG_ANCHOR_TOP_CENTER);

	obs_property_list_add_int(anchor, obs_module_text(SVG_ANCHOR_TOP_RIGHT_LABEL), SVG_ANCHOR_TOP_RIGHT);

	obs_property_list_add_int(anchor, obs_module_text(SVG_ANCHOR_CENTER_LEFT_LABEL), SVG_ANCHOR_CENTER_LEFT);

	obs_property_list_add_int(anchor, obs_module_text(SVG_ANCHOR_CENTER_CENTER_LABEL), SVG_ANCHOR_CENTER_CENTER);

	obs_property_list_add_int(anchor, obs_module_text(SVG_ANCHOR_CENTER_RIGHT_LABEL), SVG_ANCHOR_CENTER_RIGHT);

	obs_property_list_add_int(anchor, obs_module_text(SVG_ANCHOR_BOTTOM_LEFT_LABEL), SVG_ANCHOR_BOTTOM_LEFT);

	obs_property_list_add_int(anchor, obs_module_text(SVG_ANCHOR_BOTTOM_CENTER_LABEL), SVG_ANCHOR_BOTTOM_CENTER);

	obs_property_list_add_int(anchor, obs_module_text(SVG_ANCHOR_BOTTOM_RIGHT_LABEL), SVG_ANCHOR_BOTTOM_RIGHT);

	obs_property_list_add_int(anchor, obs_module_text(SVG_ANCHOR_MANUAL_LABEL), SVG_ANCHOR_MANUAL);

	obs_property_set_modified_callback(anchor, svg_anchor_changed);

	obs_properties_add_float_slider(mask_svg_group, "mask_svg_anchor_x",
					obs_module_text("MaskFilter.SvgMask.AnchorX"), 0.0f, 1.0f, 0.01f);

	obs_properties_add_float_slider(mask_svg_group, "mask_svg_anchor_y",
					obs_module_text("MaskFilter.SvgMask.AnchorY"), 0.0f, 1.0f, 0.01f);

	obs_properties_add_bool(mask_svg_group, "mask_svg_invert", "Invert?");

	obs_property_t *scale_by = obs_properties_add_list(mask_svg_group, "mask_svg_scale_by",
							   obs_module_text("MaskFilter.SvgMask.ScaleBy"),
							   OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);

	obs_property_list_add_int(scale_by, obs_module_text(SVG_SCALE_WIDTH_LABEL), SVG_SCALE_WIDTH);

	obs_property_list_add_int(scale_by, obs_module_text(SVG_SCALE_HEIGHT_LABEL), SVG_SCALE_HEIGHT);

	obs_property_list_add_int(scale_by, obs_module_text(SVG_SCALE_BOTH_LABEL), SVG_SCALE_BOTH);

	obs_property_set_modified_callback(scale_by, scale_by_changed);

	p = obs_properties_add_int_slider(mask_svg_group, "mask_svg_width", obs_module_text("MaskFilter.SvgMask.Width"),
					  0, 4000, 1);
	obs_property_float_set_suffix(p, "px");

	p = obs_properties_add_int_slider(mask_svg_group, "mask_svg_height",
					  obs_module_text("MaskFilter.SvgMask.Height"), 0, 4000, 1);
	obs_property_float_set_suffix(p, "px");

	p = obs_properties_add_int_slider(mask_svg_group, "mask_pos_x", obs_module_text("MaskFilter.SvgMask.PosX"),
					  -4000, 4000, 1);
	obs_property_float_set_suffix(p, "px");

	p = obs_properties_add_int_slider(mask_svg_group, "mask_pos_y", obs_module_text("MaskFilter.SvgMask.PosY"),
					  -4000, 4000, 1);
	obs_property_float_set_suffix(p, "px");

	p = obs_properties_add_float_slider(mask_svg_group, "mask_svg_rotation",
					    obs_module_text("MaskFilter.SvgMask.Rotation"), -360.0, 360.0, 1.0);
	obs_property_float_set_suffix(p, "deg");

	obs_properties_add_group(props, "mask_svg_group", obs_module_text("MaskFilter.SvgMask.Label"), OBS_GROUP_NORMAL,
				 mask_svg_group);

	p = obs_properties_add_int(mask_svg_advanced_group, "mask_svg_max_texture_size",
				   obs_module_text("MaskFilter.SvgMask.MaxTextureSize"), 8, 8196, 1);

	obs_properties_add_group(props, "mask_svg_advanced_group", obs_module_text("MaskFilter.SvgMask.Advanced"),
				 OBS_GROUP_NORMAL, mask_svg_advanced_group);
}

static bool svg_anchor_changed(obs_properties_t *props, obs_property_t *property, obs_data_t *settings)
{
	UNUSED_PARAMETER(property);
	bool manual = obs_data_get_int(settings, "mask_svg_anchor") == SVG_ANCHOR_MANUAL;
	setting_visibility("mask_svg_anchor_x", manual, props);
	setting_visibility("mask_svg_anchor_y", manual, props);
	return true;
}

// Rasterizes the SVG at every power of two size up to max_texture_size. The
// new textures are built first and swapped in while holding the graphics
// lock, so the render thread never draws a destroyed texture.
static void render_svg_to_texture(mask_svg_data_t *filter)
{
	const bool file = filter->input_type == SVG_INPUT_TYPE_FILE;
	gs_texture_t *(*gen_texture)(const char *, int, int, int) = file ? gs_texture_from_svg_path
									 : gs_texture_from_svg;
	const char *svg_data = file ? filter->svg_image_path.array : filter->svg_text.array;

	DARRAY(gs_texture_t *) textures;
	da_init(textures);
	const int max_size = (int)filter->max_texture_size;
	int last_size = 1000000;
	for (int i = 8; i <= max_size; i *= 2) {
		gs_texture_t *tex = gen_texture(svg_data, i, i, filter->scale_by);
		da_push_back(textures, &tex);
		last_size = i;
	}
	if (last_size < max_size) {
		gs_texture_t *tex = gen_texture(svg_data, max_size, max_size, filter->scale_by);
		da_push_back(textures, &tex);
	}

	obs_enter_graphics();
	if (textures.num) {
		gs_texture_t *largest = textures.array[textures.num - 1];
		filter->texture_width = largest ? gs_texture_get_width(largest) : 0;
		filter->texture_height = largest ? gs_texture_get_height(largest) : 0;
	}
	destroy_textures(filter->textures.array, filter->textures.num);
	da_move(filter->textures, textures);
	obs_leave_graphics();
}

void render_mask_svg(mask_svg_data_t *data, base_filter_data_t *base, color_adjustments_data_t *color_adj)
{
	gs_texture_t *svg_texture =
		data->textures.num ? data->textures.array[min(data->textureIndex, data->textures.num - 1)] : NULL;
	if (!svg_texture) {
		obs_source_skip_video_filter(base->context);
		return;
	}
	if (!mask_filter_begin(base)) {
		return;
	}

	gs_effect_set_texture(data->param_svg_image, svg_texture);
	mask_set_uv_size(data->param_uv_size, base);

	struct vec2 svg_uv_size = {.x = (float)data->svg_render_width, .y = (float)data->svg_render_height};
	gs_effect_set_vec2(data->param_svg_uv_size, &svg_uv_size);

	struct vec2 offset = {.x = (float)data->offset_x, .y = (float)data->offset_y};
	gs_effect_set_vec2(data->param_offset, &offset);

	gs_effect_set_float(data->param_primary_alpha, 1.0f);
	gs_effect_set_float(data->param_secondary_alpha, 1.0f);
	gs_effect_set_float(data->param_invert, data->invert ? 1.0f : 0.0f);
	gs_effect_set_vec2(data->param_anchor, &data->anchor);
	gs_effect_set_matrix4(data->param_rotation_matrix, &data->rotation_matrix);

	if (base->mask_effect == MASK_EFFECT_ADJUSTMENT) {
		color_adjustments_set_params(&data->param_adj, color_adj, NULL, 0.0f);
	}
	mask_filter_end(base, data->effect_svg_mask,
			base->mask_effect == MASK_EFFECT_ALPHA ? "DrawFA" : "DrawFAAdjustments");
}

static bool scale_by_changed(obs_properties_t *props, obs_property_t *property, obs_data_t *settings)
{
	UNUSED_PARAMETER(property);
	const int64_t scale_by = obs_data_get_int(settings, "mask_svg_scale_by");
	if (scale_by < SVG_SCALE_WIDTH || scale_by > SVG_SCALE_BOTH) {
		return true;
	}
	setting_visibility("mask_svg_width", scale_by != SVG_SCALE_HEIGHT, props);
	setting_visibility("mask_svg_height", scale_by != SVG_SCALE_WIDTH, props);
	return true;
}

static bool input_type_changed(obs_properties_t *props, obs_property_t *property, obs_data_t *settings)
{
	UNUSED_PARAMETER(property);
	const int64_t input_type = obs_data_get_int(settings, "mask_svg_input_type");
	if (input_type != SVG_INPUT_TYPE_FILE && input_type != SVG_INPUT_TYPE_TEXT) {
		return true;
	}
	setting_visibility("mask_svg_image", input_type == SVG_INPUT_TYPE_FILE, props);
	setting_visibility("mask_svg_text", input_type == SVG_INPUT_TYPE_TEXT, props);
	return true;
}
