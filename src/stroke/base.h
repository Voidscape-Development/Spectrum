#pragma once

// What Spectrum Stroke, Glow and Shadow (filter and source versions) share:
// their struct stroke_base comes first in their data, so the shared
// obs_source_info callbacks below take either.

#include <obs-module.h>
#include "../common/obs-utils.h"
#include "corners.h"
#include "../gradient/gradient.h"

enum padding_type {
	PADDING_NONE = 0,
	PADDING_AUTO = 1,
	PADDING_MANUAL,
};

// Saved values. 3 was an image fill, which was never offered.
enum fill_type {
	FILL_TYPE_COLOR = 1,
	FILL_TYPE_SOURCE = 2,
	FILL_TYPE_GRADIENT = 4,
	// Stroke: the gradient runs across the stroke width (or contour falloff).
	FILL_TYPE_GRADIENT_ACROSS = 5,
	// Glow/Shadow: the gradient colors the glow by its strength.
	FILL_TYPE_GRADIENT_STRENGTH = 5,
};

// The settings keys that differ between Stroke and Glow/Shadow.
struct stroke_keys {
	const char *source; // the input (source version)
	const char *padding;
	const char *fill_type;
	const char *fill_color;
	const char *fill_source;
	const char *gradient; // prefix
};

struct stroke_ops {
	// The full update (also called with interpolated settings during a
	// Move Transition).
	void (*update)(void *data, obs_data_t *settings);
	// Draws the effect of input_texrender into output_texrender.
	void (*draw)(void *data);
	// Draws output_texrender (or skips the filter).
	void (*output)(void *data);
};

struct stroke_base {
	obs_source_t *context;
	const struct stroke_keys *keys;
	const struct stroke_ops *ops;
	bool is_filter;
	bool is_source;

	// The source to draw (source version only), and the fill source, with
	// cached render targets for them.
	struct source_ref input_ref;
	struct source_ref fill_ref;
	gs_texrender_t *source_texrender;
	gs_texrender_t *fill_texrender;
	gradient_t gradient;
	struct corners corners;

	gs_effect_t *effect;
	gs_eparam_t *param_image;
	gs_eparam_t *param_output_image;
	gs_eparam_t *param_uv_size;
	gs_eparam_t *param_mul_val;
	gs_eparam_t *param_add_val;
	gs_eparam_t *param_fill_gradient;

	// Render pipeline: the padded input, and the result.
	gs_texrender_t *input_texrender;
	gs_texrender_t *output_texrender;
	bool input_texture_generated;
	bool rendering;
	bool rendered;
	// Result caching for static inputs: keep the last result until the
	// settings or size change (or every cache_refresh seconds).
	bool cache;
	float cache_refresh;
	float cache_timer;
	bool cache_valid;
	uint32_t cache_w, cache_h;

	// Settings
	bool skip; // nothing to draw
	enum fill_type fill_type;
	struct vec4 color;
	bool fill;
	bool ignore_source_border;
	enum padding_type padding;
	uint32_t padding_amount; // manual padding (0 otherwise)
	// Draw the padding outside the source's bounds instead of growing the
	// source's reported size.
	bool overflow;
	uint32_t pad; // padding on each side

	// The input's size, the padded size, and the reported size.
	uint32_t source_width;
	uint32_t source_height;
	uint32_t width;
	uint32_t height;
	uint32_t output_width;
	uint32_t output_height;
	// Color space of the current frame (see filter_working_space).
	enum gs_color_space working_space;
};

// Callbacks every Stroke/Glow/Shadow obs_source_info has.
#define STROKE_BASE_CALLBACKS                                                                     \
	.version = 1, .video_render = stroke_base_video_render, .get_width = stroke_base_width, \
	.get_height = stroke_base_height, .video_get_color_space = stroke_base_color_space

// Bindings for the effect parameters above (see LOAD_EFFECT).
#define STROKE_BASE_PARAMS(b)                                                                                    \
	EFFECT_PARAM("image", (b)->param_image), EFFECT_PARAM("output_image", (b)->param_output_image),          \
		EFFECT_PARAM("uv_size", (b)->param_uv_size), EFFECT_PARAM("mul_val", (b)->param_mul_val),        \
		EFFECT_PARAM("add_val", (b)->param_add_val), EFFECT_PARAM("fill_gradient", (b)->param_fill_gradient)

void stroke_base_init(struct stroke_base *b, obs_source_t *source, const struct stroke_keys *keys,
		      const struct stroke_ops *ops);
void stroke_base_free(struct stroke_base *b);
void stroke_base_update(struct stroke_base *b, obs_data_t *settings);
// Returns true to keep the cached result. crop: the padding only makes the
// source border an edge and is cut off again.
bool stroke_base_tick(struct stroke_base *b, float seconds, bool crop);

void stroke_base_video_render(void *data, gs_effect_t *effect);
uint32_t stroke_base_width(void *data);
uint32_t stroke_base_height(void *data);
enum gs_color_space stroke_base_color_space(void *data, size_t count, const enum gs_color_space *preferred_spaces);

// Binds the fill: a fill source or gradient texture, else `color` (made
// transparent if the fill source is missing). Returns true when drawing
// with a color.
bool stroke_base_bind_fill(struct stroke_base *b, gs_eparam_t *param_texture, gs_eparam_t *param_color,
			   const struct vec4 *color);
// The result, or NULL (a filter then draws its source unchanged).
gs_texture_t *stroke_base_result(struct stroke_base *b);
// Draws the result (w x h; the caller sets its other parameters) where the
// source is drawn. linear_srgb: framebuffer sRGB for the source version.
void stroke_base_draw_output(struct stroke_base *b, gs_texture_t *texture, uint32_t w, uint32_t h, bool linear_srgb);

void stroke_base_defaults(obs_data_t *settings, const struct stroke_keys *keys);
// Shows the padding amount and overflow for the padding type, if the
// padding list is shown.
void stroke_base_padding_visibility(obs_properties_t *props, obs_data_t *settings, const struct stroke_keys *keys,
				    bool shown);
void stroke_base_source_property(obs_properties_t *props, const char *name, const char *label);
void stroke_base_padding_properties(obs_properties_t *props, const struct stroke_keys *keys);
// The fill type (the last one labelled gradient_shape_label), fill and cache
// properties.
void stroke_base_fill_properties(obs_properties_t *props, struct stroke_base *b, const struct stroke_keys *keys,
				 const char *gradient_shape_label);
