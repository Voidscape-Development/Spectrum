#include "mask-chroma-key.h"
#include "obs-utils.h"

static const float cb_vec[] = {-0.100644f, -0.338572f, 0.439216f, 0.501961f};
static const float cr_vec[] = {0.439216f, -0.398942f, -0.040274f, 0.501961f};

static bool key_type_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings);
static bool color_type_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings);

mask_chroma_key_data_t *mask_chroma_key_create()
{
	mask_chroma_key_data_t *data = bzalloc(sizeof(mask_chroma_key_data_t));

	gs_effect_t *effect = load_shader_effect(NULL, "/shaders/masks/chroma-key.effect");
	data->effect_advanced_key_mask = effect;
	if (effect) {
		data->param_advanced_key_opacity = gs_effect_get_param_by_name(effect, "opacity");
		data->param_advanced_key_contrast = gs_effect_get_param_by_name(effect, "contrast");
		data->param_advanced_key_brightness = gs_effect_get_param_by_name(effect, "brightness");
		data->param_advanced_key_gamma = gs_effect_get_param_by_name(effect, "gamma");
		data->param_advanced_key_chroma_key = gs_effect_get_param_by_name(effect, "chroma_key");
		data->param_advanced_key_pixel_size = gs_effect_get_param_by_name(effect, "pixel_size");
		data->param_advanced_key_similarity = gs_effect_get_param_by_name(effect, "similarity");
		data->param_advanced_key_smoothness = gs_effect_get_param_by_name(effect, "smoothness");
		data->param_advanced_key_spill = gs_effect_get_param_by_name(effect, "spill");
	}

	effect = load_shader_effect(NULL, "/shaders/masks/super-key.effect");
	data->effect_super_key_mask = effect;
	if (effect) {
		data->param_super_key_k = gs_effect_get_param_by_name(effect, "k");
		data->param_super_key_k2 = gs_effect_get_param_by_name(effect, "k2");
		data->param_super_key_veil = gs_effect_get_param_by_name(effect, "veil");
	}

	return data;
}

void mask_chroma_key_destroy(mask_chroma_key_data_t *data)
{
	obs_enter_graphics();
	gs_effect_destroy(data->effect_super_key_mask);
	gs_effect_destroy(data->effect_advanced_key_mask);
	obs_leave_graphics();

	bfree(data);
}

void mask_chroma_key_update(mask_chroma_key_data_t *data, obs_data_t *settings)
{
	data->keyType = (uint32_t)obs_data_get_int(settings, "key_type");
	data->showMatte = obs_data_get_bool(settings, "show_matte");
	data->k = (float)obs_data_get_double(settings, "mask_super_key_k");
	data->k2 = (float)obs_data_get_double(settings, "mask_super_key_k2");
	data->veil = (float)obs_data_get_double(settings, "mask_super_key_veil");

	data->opacity = (float)obs_data_get_double(settings, "mask_advanced_key_opacity");

	double contrast = obs_data_get_double(settings, "mask_advanced_key_contrast");
	contrast = (contrast < 0.0) ? (1.0 / (-contrast + 1.0)) : (contrast + 1.0);
	data->contrast = (float)contrast;

	data->brightness = (float)obs_data_get_double(settings, "mask_advanced_key_brightness");

	double gamma = obs_data_get_double(settings, "mask_advanced_key_gamma");
	gamma = (gamma < 0.0) ? (-gamma + 1.0) : (1.0 / (gamma + 1.0));
	data->gamma = (float)gamma;

	struct vec4 key_rgb;
	if (obs_data_get_int(settings, "advanced_color_type") == KEY_COLOR_TYPE_DOUBLE) {
		struct vec4 light, dark;
		vec4_from_rgba(&light,
			       (uint32_t)obs_data_get_int(settings, "advanced_key_color_double_light") | 0xFF000000);
		vec4_from_rgba(&dark,
			       (uint32_t)obs_data_get_int(settings, "advanced_key_color_double_dark") | 0xFF000000);
		vec4_add(&key_rgb, &light, &dark);
		vec4_divf(&key_rgb, &key_rgb, 2.0f);
	} else {
		vec4_from_rgba(&key_rgb,
			       (uint32_t)obs_data_get_int(settings, "advanced_key_color_single") | 0xFF000000);
	}

	struct vec4 cb_v4;
	struct vec4 cr_v4;
	memcpy(&cb_v4, cb_vec, sizeof(cb_v4));
	memcpy(&cr_v4, cr_vec, sizeof(cr_v4));
	data->chroma.x = vec4_dot(&key_rgb, &cb_v4);
	data->chroma.y = vec4_dot(&key_rgb, &cr_v4);

	data->similarity = (float)obs_data_get_int(settings, "mask_advanced_key_similarity") / 1000.0f;
	data->smoothness = (float)obs_data_get_int(settings, "mask_advanced_key_smoothness") / 1000.0f;
	data->spill = (float)obs_data_get_int(settings, "mask_advanced_key_spill_reduction") / 1000.0f;
}

void mask_chroma_key_defaults(obs_data_t *settings)
{
	obs_data_set_default_double(settings, "mask_super_key_k", 1.0);
	obs_data_set_default_double(settings, "mask_super_key_k2", 1.5);
	obs_data_set_default_double(settings, "mask_super_key_veil", 0.1);
	obs_data_set_default_bool(settings, "show_matte", false);
	obs_data_set_default_int(settings, "advanced_color_type", KEY_COLOR_TYPE_SINGLE);
	obs_data_set_default_int(settings, "mask_advanced_key_similarity", 65);
	obs_data_set_default_int(settings, "mask_advanced_key_smoothness", 35);
	obs_data_set_default_int(settings, "mask_advanced_key_spill_reduction", 40);
	obs_data_set_default_int(settings, "advanced_key_color_single", 0x28795a);
	obs_data_set_default_int(settings, "advanced_key_color_double_light", 0x3b8561);
	obs_data_set_default_int(settings, "advanced_key_color_double_dark", 0x0b301c);
	obs_data_set_default_double(settings, "mask_advanced_key_opacity", 1.0);
}

void mask_chroma_key_properties(obs_properties_t *props)
{
	obs_properties_t *mask_advanced_key_group = obs_properties_create();
	obs_properties_t *mask_super_key_group = obs_properties_create();

	obs_property_t *key_type_list = obs_properties_add_list(props, "key_type",
								obs_module_text("MaskFilter.ChromaKey.Type"),
								OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);

	obs_property_list_add_int(key_type_list, obs_module_text(KEY_ADVANCED_LABEL), KEY_ADVANCED);
	obs_property_list_add_int(key_type_list, obs_module_text(KEY_SUPER_LABEL), KEY_SUPER);

	obs_properties_add_bool(props, "show_matte", obs_module_text("MaskFilter.ChromaKey.ShowMatte"));

	obs_property_t *advanced_color_list = obs_properties_add_list(
		mask_advanced_key_group, "advanced_color_type",
		obs_module_text("MaskFilter.ChromaKey.Advanced.ColorType"), OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);

	obs_property_list_add_int(advanced_color_list, obs_module_text(KEY_COLOR_TYPE_SINGLE_LABEL),
				  KEY_COLOR_TYPE_SINGLE);
	obs_property_list_add_int(advanced_color_list, obs_module_text(KEY_COLOR_TYPE_DOUBLE_LABEL),
				  KEY_COLOR_TYPE_DOUBLE);

	obs_properties_add_color(mask_advanced_key_group, "advanced_key_color_single",
				 obs_module_text("MaskFilter.ChromaKey.Advanced.ColorSingle"));

	obs_properties_add_color(mask_advanced_key_group, "advanced_key_color_double_light",
				 obs_module_text("MaskFilter.ChromaKey.Advanced.ColorDoubleLight"));

	obs_properties_add_color(mask_advanced_key_group, "advanced_key_color_double_dark",
				 obs_module_text("MaskFilter.ChromaKey.Advanced.ColorDoubleDark"));

	obs_properties_add_int_slider(mask_advanced_key_group, "mask_advanced_key_similarity",
				      obs_module_text("MaskFilter.ChromaKey.Advanced.Similarity"), 1, 1000, 1);

	obs_properties_add_int_slider(mask_advanced_key_group, "mask_advanced_key_smoothness",
				      obs_module_text("MaskFilter.ChromaKey.Advanced.Smoothness"), 1, 1000, 1);

	obs_properties_add_int_slider(mask_advanced_key_group, "mask_advanced_key_spill_reduction",
				      obs_module_text("MaskFilter.ChromaKey.Advanced.SpillReduction"), 1, 1000, 1);

	obs_properties_add_float_slider(mask_advanced_key_group, "mask_advanced_key_opacity",
					obs_module_text("MaskFilter.ChromaKey.Advanced.Opacity"), 0.0, 1.0, 0.0001);

	obs_properties_add_float_slider(mask_advanced_key_group, "mask_advanced_key_contrast",
					obs_module_text("MaskFilter.ChromaKey.Advanced.Contrast"), -4.0, 4.0, 0.01);

	obs_properties_add_float_slider(mask_advanced_key_group, "mask_advanced_key_brightness",
					obs_module_text("MaskFilter.ChromaKey.Advanced.Brightness"), -1.0, 1.0, 0.0001);

	obs_properties_add_float_slider(mask_advanced_key_group, "mask_advanced_key_gamma",
					obs_module_text("MaskFilter.ChromaKey.Advanced.Gamma"), -1.0, 1.0, 0.01);

	obs_properties_add_float_slider(mask_super_key_group, "mask_super_key_k",
					obs_module_text("MaskFilter.ChromaKey.K"), 0.0, 10.0, 0.01);

	obs_properties_add_float_slider(mask_super_key_group, "mask_super_key_k2",
					obs_module_text("MaskFilter.ChromaKey.K2"), 0.0, 10.0, 0.01);

	obs_properties_add_float_slider(mask_super_key_group, "mask_super_key_veil",
					obs_module_text("MaskFilter.ChromaKey.Veil"), 0.0, 100.0, 0.01);

	obs_properties_add_group(props, "mask_advanced_key_group", obs_module_text("MaskFilter.ChromaKey.Advanced"),
				 OBS_GROUP_NORMAL, mask_advanced_key_group);

	obs_properties_add_group(props, "mask_super_key_group", obs_module_text("MaskFilter.ChromaKey.Super"),
				 OBS_GROUP_NORMAL, mask_super_key_group);

	obs_property_set_modified_callback(key_type_list, key_type_modified);

	obs_property_set_modified_callback(advanced_color_list, color_type_modified);
}

void render_chroma_key_mask(mask_chroma_key_data_t *data, base_filter_data_t *base)
{
	if ((data->keyType != KEY_ADVANCED && data->keyType != KEY_SUPER) || !mask_filter_begin(base)) {
		return;
	}
	const char *technique = data->showMatte ? "DrawMatte" : "Draw";

	if (data->keyType == KEY_SUPER) {
		gs_effect_set_float(data->param_super_key_k, data->k);
		gs_effect_set_float(data->param_super_key_k2, data->k2);
		gs_effect_set_float(data->param_super_key_veil, data->veil);
		mask_filter_end(base, data->effect_super_key_mask, technique);
		return;
	}

	struct vec2 pixel_size;
	vec2_set(&pixel_size, 1.0f / (float)base->width, 1.0f / (float)base->height);

	gs_effect_set_float(data->param_advanced_key_opacity, data->opacity);
	gs_effect_set_float(data->param_advanced_key_contrast, data->contrast);
	gs_effect_set_float(data->param_advanced_key_brightness, data->brightness);
	gs_effect_set_float(data->param_advanced_key_gamma, data->gamma);
	gs_effect_set_vec2(data->param_advanced_key_chroma_key, &data->chroma);
	gs_effect_set_vec2(data->param_advanced_key_pixel_size, &pixel_size);
	gs_effect_set_float(data->param_advanced_key_similarity, data->similarity);
	gs_effect_set_float(data->param_advanced_key_smoothness, data->smoothness);
	gs_effect_set_float(data->param_advanced_key_spill, data->spill);
	mask_filter_end(base, data->effect_advanced_key_mask, technique);
}

// The key groups are top level properties, so only show them for chroma key
// masks: OBS runs this callback on every properties refresh.
static bool key_type_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	const bool chroma = obs_data_get_int(settings, "mask_type") == MASK_TYPE_CHROMA_KEY;
	const int64_t key_type = obs_data_get_int(settings, "key_type");
	if (key_type != KEY_ADVANCED && key_type != KEY_SUPER) {
		return true;
	}
	setting_visibility("mask_advanced_key_group", chroma && key_type == KEY_ADVANCED, props);
	setting_visibility("mask_super_key_group", chroma && key_type == KEY_SUPER, props);
	return true;
}

static bool color_type_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings)
{
	UNUSED_PARAMETER(p);
	const int64_t color_type = obs_data_get_int(settings, "advanced_color_type");
	if (color_type != KEY_COLOR_TYPE_SINGLE && color_type != KEY_COLOR_TYPE_DOUBLE) {
		return true;
	}
	setting_visibility("advanced_key_color_single", color_type == KEY_COLOR_TYPE_SINGLE, props);
	setting_visibility("advanced_key_color_double_light", color_type == KEY_COLOR_TYPE_DOUBLE, props);
	setting_visibility("advanced_key_color_double_dark", color_type == KEY_COLOR_TYPE_DOUBLE, props);
	return true;
}
