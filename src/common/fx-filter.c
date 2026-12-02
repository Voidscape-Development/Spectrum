#include "fx-filter.h"
#include "obs-utils.h"

#include <graphics/vec2.h>
#include <graphics/vec4.h>
#include <util/bmem.h>

#include <math.h>
#include <string.h>

// Provided by the Move Transition plugin (see plugin-main.c).
extern float (*move_get_transition_filter)(obs_source_t *filter_from, obs_source_t **filter_to);

/* ------------------------------------------------------------------------
 * Move Transition ids
 * --------------------------------------------------------------------- */

#define MAX_MOVE_IDS 64
static const char *move_ids[MAX_MOVE_IDS];
static size_t move_id_count = 0;

void fx_filter_register_move_id(const char *id)
{
	if (move_id_count < MAX_MOVE_IDS)
		move_ids[move_id_count++] = id;
}

size_t fx_filter_move_id_count(void)
{
	return move_id_count;
}

const char *fx_filter_move_id(size_t index)
{
	return index < move_id_count ? move_ids[index] : NULL;
}

/* ------------------------------------------------------------------------
 * Helpers
 * --------------------------------------------------------------------- */

void fx_set_float(gs_effect_t *effect, const char *name, float value)
{
	gs_eparam_t *p = gs_effect_get_param_by_name(effect, name);
	if (p)
		gs_effect_set_float(p, value);
}

void fx_set_int(gs_effect_t *effect, const char *name, int value)
{
	gs_eparam_t *p = gs_effect_get_param_by_name(effect, name);
	if (p)
		gs_effect_set_int(p, value);
}

void fx_set_vec2(gs_effect_t *effect, const char *name, float x, float y)
{
	gs_eparam_t *p = gs_effect_get_param_by_name(effect, name);
	if (p) {
		struct vec2 v;
		vec2_set(&v, x, y);
		gs_effect_set_vec2(p, &v);
	}
}

void fx_set_vec4(gs_effect_t *effect, const char *name, float x, float y, float z, float w)
{
	gs_eparam_t *p = gs_effect_get_param_by_name(effect, name);
	if (p) {
		struct vec4 v;
		vec4_set(&v, x, y, z, w);
		gs_effect_set_vec4(p, &v);
	}
}

void fx_set_texture(gs_effect_t *effect, const char *name, gs_texture_t *texture)
{
	gs_eparam_t *p = gs_effect_get_param_by_name(effect, name);
	if (p)
		gs_effect_set_texture(p, texture);
}

float fx_lerp_setting(obs_data_t *settings, obs_data_t *to, float t, const char *key)
{
	const float a = (float)obs_data_get_double(settings, key);
	if (!to || t <= 0.0f)
		return a;
	const float b = (float)obs_data_get_double(to, key);
	return a + (b - a) * t;
}

static void color_to_vec4(uint32_t c, struct vec4 *v)
{
	vec4_set(v, (float)(c & 0xFF) / 255.0f, (float)((c >> 8) & 0xFF) / 255.0f, (float)((c >> 16) & 0xFF) / 255.0f,
		 (float)((c >> 24) & 0xFF) / 255.0f);
}

static bool is_reserved(const char *name)
{
	static const char *reserved[] = {"ViewProj",
					 "image",
					 "uv_size",
					 "linear_input",
					 "dither_step",
					 "time",
					 "gradient_lut",
					 "gradient_lut_size",
					 "gradient_offset",
					 "gradient_repeat",
					 "gradient_hue",
					 "pad_px",
					 NULL};
	for (size_t i = 0; reserved[i]; i++)
		if (strcmp(name, reserved[i]) == 0)
			return true;
	return false;
}

// Binds every uniform that has a setting of the same name.
static void bind_settings(gs_effect_t *effect, obs_data_t *from, obs_data_t *to, float t)
{
	const size_t count = gs_effect_get_num_params(effect);
	for (size_t i = 0; i < count; i++) {
		gs_eparam_t *param = gs_effect_get_param_by_idx(effect, i);
		struct gs_effect_param_info info;
		gs_effect_get_param_info(param, &info);
		if (is_reserved(info.name))
			continue;
		obs_data_item_t *item = obs_data_item_byname(from, info.name);
		if (!item) {
			// OBS rejects drawing with a uniform that was never set and
			// has no default in the shader (ints never have one): zero it.
			if (gs_effect_get_default_val_size(param) == 0 && gs_effect_get_val_size(param) == 0) {
				static const float zero[16] = {0};
				if (info.type == GS_SHADER_PARAM_FLOAT || info.type == GS_SHADER_PARAM_INT ||
				    info.type == GS_SHADER_PARAM_BOOL)
					gs_effect_set_val(param, zero, 4);
				else if (info.type == GS_SHADER_PARAM_VEC2)
					gs_effect_set_val(param, zero, 8);
				else if (info.type == GS_SHADER_PARAM_VEC4)
					gs_effect_set_val(param, zero, 16);
			}
			continue;
		}
		// Ints and bools switch half way through a Move Transition.
		const bool second = to && t >= 0.5f;

		switch (info.type) {
		case GS_SHADER_PARAM_FLOAT: {
			const float a = (float)obs_data_item_get_double(item);
			const float b = to && t > 0.0f ? (float)obs_data_get_double(to, info.name) : a;
			gs_effect_set_float(param, a + (b - a) * t);
			break;
		}
		case GS_SHADER_PARAM_INT:
			gs_effect_set_int(param, (int)(second ? obs_data_get_int(to, info.name)
							      : obs_data_item_get_int(item)));
			break;
		case GS_SHADER_PARAM_BOOL:
			gs_effect_set_bool(param,
					   second ? obs_data_get_bool(to, info.name) : obs_data_item_get_bool(item));
			break;
		case GS_SHADER_PARAM_VEC4: {
			if (obs_data_item_numtype(item) != OBS_DATA_NUM_INT)
				break;
			struct vec4 a;
			color_to_vec4((uint32_t)obs_data_item_get_int(item), &a);
			if (to && t > 0.0f) {
				struct vec4 b;
				color_to_vec4((uint32_t)obs_data_get_int(to, info.name), &b);
				a.x += (b.x - a.x) * t;
				a.y += (b.y - a.y) * t;
				a.z += (b.z - a.z) * t;
				a.w += (b.w - a.w) * t;
			}
			gs_effect_set_vec4(param, &a);
			break;
		}
		default:
			break;
		}
		obs_data_item_release(&item);
	}
}

/* ------------------------------------------------------------------------
 * Lifetime
 * --------------------------------------------------------------------- */

const char *fx_cb_name(void *type_data)
{
	const struct fx_filter_def *def = type_data;
	return obs_module_text(def->name);
}

void fx_cb_update(void *data, obs_data_t *settings)
{
	fx_filter_t *fx = data;
	obs_data_t *snapshot = obs_data_create_from_json(obs_data_get_json_with_defaults(settings));
	pthread_mutex_lock(&fx->mutex);
	obs_data_t *old = fx->snapshot;
	fx->snapshot = snapshot;
	pthread_mutex_unlock(&fx->mutex);
	obs_data_release(old);

	if (fx->has_gradient)
		gradient_update(&fx->gradient, settings);
	if (fx->def->update)
		fx->def->update(fx, settings);
}

void *fx_cb_create(obs_data_t *settings, obs_source_t *context)
{
	const struct fx_filter_def *def = obs_source_get_type_data(context);
	fx_filter_t *fx = bzalloc(sizeof(fx_filter_t));
	fx->context = context;
	fx->def = def;
	pthread_mutex_init(&fx->mutex, NULL);
	if (def->gradient_prefix) {
		fx->has_gradient = true;
		gradient_init(&fx->gradient, context, def->gradient_prefix);
	}
	if (def->create)
		def->create(fx, settings);
	fx_cb_update(fx, settings);
	return fx;
}

void fx_cb_destroy(void *data)
{
	fx_filter_t *fx = data;
	if (fx->def->destroy)
		fx->def->destroy(fx);
	// fx->effect was created from a file: libobs caches it and owns it.
	if (fx->has_gradient)
		gradient_free(&fx->gradient);
	obs_data_release(fx->snapshot);
	pthread_mutex_destroy(&fx->mutex);
	bfree(fx);
}

obs_data_t *fx_filter_settings(fx_filter_t *fx)
{
	pthread_mutex_lock(&fx->mutex);
	obs_data_t *s = fx->snapshot;
	obs_data_addref(s);
	pthread_mutex_unlock(&fx->mutex);
	return s;
}

void fx_cb_tick(void *data, float seconds)
{
	fx_filter_t *fx = data;
	// Wrapped to keep float precision; effects use periods that divide it.
	fx->time = fmodf(fx->time + seconds, 3600.0f);
	if (fx->has_gradient)
		gradient_tick(&fx->gradient, seconds);
	if (fx->def->tick)
		fx->def->tick(fx, seconds);
}

/* ------------------------------------------------------------------------
 * Rendering
 * --------------------------------------------------------------------- */

bool fx_filter_ensure_effect(fx_filter_t *fx)
{
	if (fx->effect)
		return true;
	if (fx->load_failed)
		return false;
	char *path = obs_module_file(fx->def->effect_file);
	char *errors = NULL;
	fx->effect = gs_effect_create_from_file(path, &errors);
	if (!fx->effect) {
		blog(LOG_WARNING, "[Spectrum] Unable to load %s: %s", path ? path : fx->def->effect_file,
		     errors ? errors : "(no errors)");
		fx->load_failed = true;
	}
	bfree(errors);
	bfree(path);
	return fx->effect != NULL;
}

// The Move Transition counterpart of this filter (same kind), if any.
static fx_filter_t *move_target(fx_filter_t *fx, float *t)
{
	*t = 0.0f;
	if (!move_get_transition_filter)
		return NULL;
	obs_source_t *to_source = NULL;
	const float f = move_get_transition_filter(fx->context, &to_source);
	if (!to_source || f <= 0.0f)
		return NULL;
	if (strcmp(obs_source_get_unversioned_id(to_source), obs_source_get_unversioned_id(fx->context)) != 0)
		return NULL;
	fx_filter_t *to = obs_obj_get_data(to_source);
	if (!to || to->def != fx->def)
		return NULL;
	*t = f;
	return to;
}

void fx_filter_set_common(fx_filter_t *fx, gs_effect_t *e, obs_data_t *settings, obs_data_t *to, float t, uint32_t w,
			  uint32_t h, bool linear, float pad)
{
	// First: set_params may render other sources, and one drawn with this
	// same (cached) effect resets every parameter set before.
	if (fx->def->set_params)
		fx->def->set_params(fx, e, settings, to, t, w, h);
	fx_set_vec2(e, "uv_size", (float)w, (float)h);
	fx_set_float(e, "linear_input", linear ? 1.0f : 0.0f);
	const bool dither = !fx->def->dither_key || obs_data_get_bool(settings, fx->def->dither_key);
	fx_set_float(e, "dither_step", dither ? spectrum_target_dither_step() : 0.0f);
	fx_set_float(e, "time", fx->time);
	fx_set_float(e, "pad_px", pad);
	if (fx->has_gradient)
		gradient_bind_lut(&fx->gradient, e);
	bind_settings(e, settings, to, t);
}

gs_texture_t *fx_render_source(obs_source_t *source, gs_texrender_t **texrender, uint32_t *w, uint32_t *h)
{
	*w = obs_source_get_width(source);
	*h = obs_source_get_height(source);
	if (!*w || !*h)
		return NULL;
	*texrender = create_or_reset_texrender(*texrender, GS_RGBA16F);
	gs_texture_t *tex = NULL;
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	const bool previous = gs_framebuffer_srgb_enabled();
	gs_enable_framebuffer_srgb(false);
	if (gs_texrender_begin_with_color_space(*texrender, *w, *h, GS_CS_SRGB_16F)) {
		struct vec4 clear_color;
		vec4_zero(&clear_color);
		gs_clear(GS_CLEAR_COLOR, &clear_color, 0.0f, 0);
		gs_ortho(0.0f, (float)*w, 0.0f, (float)*h, -100.0f, 100.0f);
		obs_source_video_render(source);
		gs_texrender_end(*texrender);
		tex = gs_texrender_get_texture(*texrender);
	}
	gs_enable_framebuffer_srgb(previous);
	gs_blend_state_pop();
	return tex;
}

void fx_cb_render(void *data, gs_effect_t *effect)
{
	UNUSED_PARAMETER(effect);
	fx_filter_t *fx = data;
	obs_source_t *target = obs_filter_get_target(fx->context);
	const uint32_t w = obs_source_get_base_width(target);
	const uint32_t h = obs_source_get_base_height(target);
	if (!w || !h || !fx_filter_ensure_effect(fx)) {
		obs_source_skip_video_filter(fx->context);
		return;
	}
	const enum gs_color_space preferred[] = {GS_CS_SRGB, GS_CS_SRGB_16F, GS_CS_709_EXTENDED};
	const enum gs_color_space space = obs_source_get_color_space(target, OBS_COUNTOF(preferred), preferred);
	if (space == GS_CS_709_EXTENDED) {
		// HDR is not supported by these effects.
		obs_source_skip_video_filter(fx->context);
		return;
	}

	obs_data_t *settings = fx_filter_settings(fx);
	const char *tech = fx->def->technique ? fx->def->technique(settings) : "Draw";
	float t = 0.0f;
	fx_filter_t *to = move_target(fx, &t);
	obs_data_t *to_settings = to ? fx_filter_settings(to) : NULL;

	const uint32_t pad = fx->def->padding ? fx->def->padding(settings) : 0;
	const uint32_t ow = w + 2 * pad, oh = h + 2 * pad;

	if (obs_source_process_filter_begin_with_color_space(fx->context, gs_get_format_from_space(space), space,
							     OBS_NO_DIRECT_RENDERING)) {
		// For filters flagged OBS_SOURCE_SRGB, OBS samples the input and
		// writes the output in linear light inside
		// obs_source_process_filter_tech_end(), whatever
		// gs_get_linear_srgb() says here.
		const bool linear = (obs_source_get_output_flags(fx->context) & OBS_SOURCE_SRGB) != 0 ||
				    gs_get_linear_srgb();
		fx_filter_set_common(fx, fx->effect, settings, to_settings, t, ow, oh, linear, (float)pad);
		gs_blend_state_push();
		gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
		gs_matrix_push();
		if (pad)
			gs_matrix_translate3f(-(float)pad, -(float)pad, 0.0f);
		obs_source_process_filter_tech_end(fx->context, fx->effect, ow, oh, tech);
		gs_matrix_pop();
		gs_blend_state_pop();
	}

	obs_data_release(to_settings);
	obs_data_release(settings);
}

/* ------------------------------------------------------------------------
 * Properties
 * --------------------------------------------------------------------- */

obs_property_t *fx_slider(obs_properties_t *props, const char *key, const char *text, double min, double max,
			  double step, const char *suffix)
{
	obs_property_t *p = obs_properties_add_float_slider(props, key, obs_module_text(text), min, max, step);
	if (suffix)
		obs_property_float_set_suffix(p, suffix);
	return p;
}

void fx_set_visible(obs_properties_t *props, const char *key, bool visible)
{
	obs_property_set_visible(obs_properties_get(props, key), visible);
}

void fx_add_blend_list(obs_properties_t *props, const char *key)
{
	// Values match blend_rgb() in fx-common.effect and are stored in
	// settings: never renumber them. Listed in Photoshop's order.
	static const struct {
		const char *text;
		int value;
	} modes[] = {
		{"Fx.Blend.Normal", 1},       {"Fx.Blend.Darken", 10},       {"Fx.Blend.Multiply", 2},
		{"Fx.Blend.ColorBurn", 12},   {"Fx.Blend.LinearBurn", 14},   {"Fx.Blend.DarkerColor", 26},
		{"Fx.Blend.Lighten", 11},     {"Fx.Blend.Screen", 3},        {"Fx.Blend.ColorDodge", 13},
		{"Fx.Blend.LinearDodge", 6},  {"Fx.Blend.LighterColor", 25}, {"Fx.Blend.Overlay", 4},
		{"Fx.Blend.SoftLight", 5},    {"Fx.Blend.HardLight", 15},    {"Fx.Blend.VividLight", 16},
		{"Fx.Blend.LinearLight", 17}, {"Fx.Blend.PinLight", 18},     {"Fx.Blend.HardMix", 19},
		{"Fx.Blend.Difference", 20},  {"Fx.Blend.Exclusion", 21},    {"Fx.Blend.Subtract", 22},
		{"Fx.Blend.Divide", 23},      {"Fx.Blend.Hue", 9},           {"Fx.Blend.Saturation", 24},
		{"Fx.Blend.Color", 7},        {"Fx.Blend.Luminosity", 8},
	};
	obs_property_t *p = obs_properties_add_list(props, key, obs_module_text("Fx.BlendMode"), OBS_COMBO_TYPE_LIST,
						    OBS_COMBO_FORMAT_INT);
	for (size_t i = 0; i < OBS_COUNTOF(modes); i++)
		obs_property_list_add_int(p, obs_module_text(modes[i].text), modes[i].value);
}

/* ------------------------------------------------------------------------
 * Settings interpolation (Move Transition for multi-pass filters)
 * --------------------------------------------------------------------- */

static uint32_t lerp_color(uint32_t a, uint32_t b, float t)
{
	uint32_t out = 0;
	for (int shift = 0; shift < 32; shift += 8) {
		const float ca = (float)((a >> shift) & 0xFF), cb = (float)((b >> shift) & 0xFF);
		const uint32_t c = (uint32_t)(ca + (cb - ca) * t + 0.5f);
		out |= (c > 255 ? 255 : c) << shift;
	}
	return out;
}

obs_data_t *fx_lerp_settings(obs_data_t *from, obs_data_t *to, float t)
{
	obs_data_t *a = obs_data_create_from_json(obs_data_get_json_with_defaults(from));
	obs_data_t *b = obs_data_create_from_json(obs_data_get_json_with_defaults(to));
	obs_data_t *out = obs_data_create();

	for (obs_data_item_t *item = obs_data_first(a); item; obs_data_item_next(&item)) {
		const char *name = obs_data_item_get_name(item);
		obs_data_item_t *other = obs_data_item_byname(b, name);
		const bool second = t >= 0.5f && other;
		obs_data_t *src = second ? b : a;

		if (obs_data_item_gettype(item) == OBS_DATA_NUMBER && other &&
		    obs_data_item_gettype(other) == OBS_DATA_NUMBER) {
			if (obs_data_item_numtype(item) == OBS_DATA_NUM_DOUBLE) {
				const double va = obs_data_get_double(a, name), vb = obs_data_get_double(b, name);
				obs_data_set_double(out, name, va + (vb - va) * t);
			} else if (strstr(name, "color")) {
				obs_data_set_int(out, name,
						 lerp_color((uint32_t)obs_data_get_int(a, name),
							    (uint32_t)obs_data_get_int(b, name), t));
			} else {
				obs_data_set_int(out, name, obs_data_get_int(src, name));
			}
		} else {
			// Strings, bools, arrays and objects switch half way.
			obs_data_item_t *chosen = second ? other : item;
			switch (obs_data_item_gettype(chosen)) {
			case OBS_DATA_STRING:
				obs_data_set_string(out, name, obs_data_item_get_string(chosen));
				break;
			case OBS_DATA_BOOLEAN:
				obs_data_set_bool(out, name, obs_data_item_get_bool(chosen));
				break;
			case OBS_DATA_NUMBER:
				if (obs_data_item_numtype(chosen) == OBS_DATA_NUM_DOUBLE)
					obs_data_set_double(out, name, obs_data_item_get_double(chosen));
				else
					obs_data_set_int(out, name, obs_data_item_get_int(chosen));
				break;
			case OBS_DATA_ARRAY: {
				obs_data_array_t *arr = obs_data_item_get_array(chosen);
				obs_data_set_array(out, name, arr);
				obs_data_array_release(arr);
				break;
			}
			case OBS_DATA_OBJECT: {
				obs_data_t *obj = obs_data_item_get_obj(chosen);
				obs_data_set_obj(out, name, obj);
				obs_data_release(obj);
				break;
			}
			default:
				break;
			}
		}
		obs_data_item_release(&other);
	}
	obs_data_release(a);
	obs_data_release(b);
	return out;
}

float fx_move_target(obs_source_t *filter, obs_source_t **target)
{
	*target = NULL;
	if (!move_get_transition_filter || obs_source_get_type(filter) != OBS_SOURCE_TYPE_FILTER)
		return 0.0f;
	obs_source_t *to = NULL;
	const float f = move_get_transition_filter(filter, &to);
	if (!to || f <= 0.0f || strcmp(obs_source_get_unversioned_id(to), obs_source_get_unversioned_id(filter)) != 0)
		return 0.0f;
	*target = to;
	return f;
}
