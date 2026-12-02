#include "gaussian.h"
#include "dual_kawase.h"
#include <stdio.h>

static void load_gradient_effect(blur_filter_data_t *filter);
static void sample_kernel(float radius, blur_filter_data_t *filter);

void set_gaussian_blur_types(obs_properties_t *props)
{
	obs_property_t *p = obs_properties_get(props, "blur_type");
	obs_property_list_clear(p);
	obs_property_list_add_int(p, obs_module_text(TYPE_AREA_LABEL), TYPE_AREA);
	obs_property_list_add_int(p, obs_module_text(TYPE_DIRECTIONAL_LABEL), TYPE_DIRECTIONAL);
	obs_property_list_add_int(p, obs_module_text(TYPE_ZOOM_LABEL), TYPE_ZOOM);
	obs_property_list_add_int(p, obs_module_text(TYPE_MOTION_LABEL), TYPE_MOTION);
	obs_property_list_add_int(p, obs_module_text(TYPE_VECTOR_LABEL), TYPE_VECTOR);
}

void gaussian_setup_callbacks(blur_filter_data_t *data)
{
	data->video_render = render_video_gaussian;
	data->load_effect = load_effect_gaussian;
	data->update = update_gaussian;
}

// Which sampling function the gradient shader is built with.
static const char *gradient_sample_function(int channel)
{
	return channel == GRADIENT_CHANNEL_LUMINANCE    ? "luminance"
	       : channel == GRADIENT_CHANNEL_SATURATION ? "saturation"
							: "sample_channel";
}

void update_gaussian(blur_filter_data_t *data)
{
	// One kernel is shared by every gaussian blur type, so sample it from
	// whichever setting the active type uses. kernel_radius_last is reset
	// whenever the effect is reloaded (including blur type changes).
	const float radius = data->blur_type == TYPE_VECTOR ? fabsf(data->vector_blur_amount) : data->radius;
	if (radius != data->kernel_radius_last) {
		data->kernel_radius_last = radius;
		sample_kernel(radius, data);
	}

	// The gradient shader is specialized for the vector channel.
	if (data->blur_type == TYPE_VECTOR &&
	    gradient_sample_function(data->vector_blur_channel) != data->gradient_sample_fn)
		load_gradient_effect(data);
}

// Binds the sampled kernel: weight/offset arrays on Direct3D, the kernel
// texture elsewhere (see sample_kernel).
static void gaussian_set_kernel(blur_filter_data_t *data)
{
	if (data->device_type == GS_DEVICE_DIRECT3D_11) {
		if (data->param_weight)
			gs_effect_set_val(data->param_weight, data->kernel.array, data->kernel.num * sizeof(float));
		if (data->param_offset)
			gs_effect_set_val(data->param_offset, data->offset.array, data->offset.num * sizeof(float));
	} else if (data->param_kernel_texture) {
		gs_effect_set_texture(data->param_kernel_texture, data->kernel_texture);
	}
	if (data->param_kernel_size)
		gs_effect_set_int(data->param_kernel_size, (int)data->kernel_size);
}

// Binds the parameters of the current gaussian effect for one draw. OBS
// clears effect parameters after each draw, so this runs before every pass.
static void gaussian_set_params(blur_filter_data_t *data, gs_texture_t *texture, const struct vec2 *texel_step)
{
	gs_effect_set_texture(data->param_image, texture);
	gaussian_set_kernel(data);
	if (data->param_texel_step)
		gs_effect_set_vec2(data->param_texel_step, texel_step);
	if (data->param_uv_size)
		gs_effect_set_vec2(data->param_uv_size, &data->uv_size);
	if (data->param_radial_center) {
		struct vec2 center = {.x = data->center_x, .y = data->center_y};
		gs_effect_set_vec2(data->param_radial_center, &center);
	}
	if (data->param_inactive_radius)
		gs_effect_set_float(data->param_inactive_radius, data->inactive_radius);
}

/*
 *  Gaussian blur. The area blur is separable (a horizontal then a vertical
 *  1D pass); directional and motion blurs run along `angle`; the zoom blur
 *  runs towards the zoom center, increasing with distance from it.
 */
static void gaussian_blur(blur_filter_data_t *data)
{
	gs_effect_t *effect = data->effect;
	gs_texture_t *texture = gs_texrender_get_texture(data->input_texrender);
	if (!effect || !data->param_image || !texture)
		return;

	if (data->radius < MIN_GAUSSIAN_BLUR_RADIUS) {
		blur_passthrough(data, texture);
		return;
	}

	texture = blend_composite(texture, data);

	struct vec2 step = {.x = 1.0f / data->width, .y = 0.0f};
	if (data->blur_type == TYPE_DIRECTIONAL || data->blur_type == TYPE_MOTION) {
		const float rads = -data->angle * ((float)M_PI / 180.0f);
		vec2_set(&step, cosf(rads) / data->width, sinf(rads) / data->height);
	} else if (data->blur_type == TYPE_AREA) {
		gaussian_set_params(data, texture, &step);
		texture = blur_draw(data, effect, texture, &data->render2);
		vec2_set(&step, 0.0f, 1.0f / data->height);
	}
	gaussian_set_params(data, texture, &step);
	blur_draw(data, effect, texture, &data->output_texrender);
}

// Computes the image gradient of the vector source (or the input if no
// vector source is set) into data->vb_gradient.
static bool gaussian_vector_gradient(blur_filter_data_t *data)
{
	gs_effect_t *effect = data->gradient_effect;
	gs_texture_t *texture = NULL;

	obs_source_t *source = external_source_get(data, &data->vector_source);
	if (source) {
		// Compute gradients from linear (float) values.
		const enum gs_color_space preferred_spaces[] = {
			GS_CS_SRGB_16F,
			GS_CS_709_EXTENDED,
		};
		const enum gs_color_space space =
			obs_source_get_color_space(source, OBS_COUNTOF(preferred_spaces), preferred_spaces);
		texture = render_source_to_texrender(source, &data->vector_source_texrender, space);
		obs_source_release(source);
	} else {
		bool has_vector_source;
		pthread_mutex_lock(&data->sources_mutex);
		has_vector_source = data->vector_source.name.len > 0;
		pthread_mutex_unlock(&data->sources_mutex);
		if (has_vector_source) {
			// Named but not (yet) available.
			return false;
		}
		texture = gs_texrender_get_texture(data->input_texrender);
	}

	if (!effect || !texture) {
		return false;
	}

	if (data->param_gradient_image) {
		gs_effect_set_texture(data->param_gradient_image, texture);
	}

	if (data->param_gradient_channel) {
		gs_effect_set_int(data->param_gradient_channel, data->vector_blur_channel);
	}
	const char *technique = data->vector_blur_type == GRADIENT_TYPE_SOBEL                ? "DrawSobelGrad"
				: data->vector_blur_type == GRADIENT_TYPE_CENTRAL_LIMIT_DIFF ? "DrawCentralDiffGrad"
											     : "DrawForwardDiffGrad";
	if (data->param_gradient_uv_size) {
		gs_effect_set_vec2(data->param_gradient_uv_size, &data->uv_size);
	}

	set_blending_parameters();

	// Gradients are an encoded vector field, independent of the
	// pipeline's color space.
	data->vb_gradient = create_or_reset_texrender(data->vb_gradient, GS_RGBA);

	bool rendered = false;
	if (gs_texrender_begin(data->vb_gradient, data->width, data->height)) {
		gs_ortho(0.0f, (float)data->width, 0.0f, (float)data->height, -100.0f, 100.0f);
		while (gs_effect_loop(effect, technique))
			gs_draw_sprite(texture, 0, data->width, data->height);
		gs_texrender_end(data->vb_gradient);
		rendered = true;
	}

	gs_blend_state_pop();
	return rendered;
}

// Smooths data->vb_gradient into data->vb_smoothed_gradient.
static bool gaussian_vector_smooth_gradient(blur_filter_data_t *data)
{
	gs_texture_t *gradient = gs_texrender_get_texture(data->vb_gradient);
	if (!gradient)
		return false;

	gs_texrender_t *tmp = data->output_texrender;
	data->output_texrender = data->vb_smoothed_gradient;
	data->vb_smoothed_gradient = tmp;

	dual_kawase_blur_texture(data, gradient, data->vector_blur_smoothing + 1.0f);

	tmp = data->output_texrender;
	data->output_texrender = data->vb_smoothed_gradient;
	data->vb_smoothed_gradient = tmp;

	return data->vb_smoothed_gradient && gs_texrender_get_texture(data->vb_smoothed_gradient);
}

/*
 *  Performs a vector blur using the gaussian kernel. Blur for a pixel
 *  is performed in direction of the image gradient.
 */
static void gaussian_vector_blur(blur_filter_data_t *data)
{
	gs_effect_t *effect = data->gv_effect;
	gs_texture_t *texture = gs_texrender_get_texture(data->input_texrender);
	if (!texture)
		return;

	if (!gaussian_vector_gradient(data) || !gaussian_vector_smooth_gradient(data)) {
		// No usable gradient map (e.g. the vector source is missing):
		// pass the input through unchanged.
		blur_passthrough(data, texture);
		return;
	}

	if (!effect || !data->param_image)
		return;

	if (fabsf(data->vector_blur_amount) < MIN_GAUSSIAN_BLUR_RADIUS) {
		blur_passthrough(data, texture);
		return;
	}

	texture = blend_composite(texture, data);

	gaussian_set_params(data, texture, NULL);
	if (data->param_radius)
		gs_effect_set_float(data->param_radius, data->vector_blur_amount);
	if (data->param_gradient_map)
		gs_effect_set_texture(data->param_gradient_map, gs_texrender_get_texture(data->vb_smoothed_gradient));

	blur_draw(data, effect, texture, &data->output_texrender);
}

void render_video_gaussian(blur_filter_data_t *data)
{
	switch (data->blur_type) {
	case TYPE_AREA:
	case TYPE_DIRECTIONAL:
	case TYPE_ZOOM:
	case TYPE_MOTION:
		gaussian_blur(data);
		break;
	case TYPE_VECTOR:
		gaussian_vector_blur(data);
		break;
	}
}

// Loads gaussian_<name>.effect (Direct3D, kernel as uniform arrays) or
// gaussian_<name>_texture.effect (kernel as a texture) into *effect. Every
// gaussian parameter slot is bound; those the effect lacks become NULL.
static void load_gaussian_effect(blur_filter_data_t *filter, gs_effect_t **effect, const char *name)
{
	const struct effect_param_binding params[] = {
		EFFECT_PARAM("image", filter->param_image),
		EFFECT_PARAM("uv_size", filter->param_uv_size),
		EFFECT_PARAM("texel_step", filter->param_texel_step),
		EFFECT_PARAM("offset", filter->param_offset),
		EFFECT_PARAM("weight", filter->param_weight),
		EFFECT_PARAM("kernel_size", filter->param_kernel_size),
		EFFECT_PARAM("kernel_texture", filter->param_kernel_texture),
		EFFECT_PARAM("radial_center", filter->param_radial_center),
		EFFECT_PARAM("inactive_radius", filter->param_inactive_radius),
		EFFECT_PARAM("gradient", filter->param_gradient_map),
		EFFECT_PARAM("blur_radius", filter->param_radius),
	};
	char path[64];
	snprintf(path, sizeof(path), "/shaders/blur/gaussian_%s%s.effect", name,
		 filter->device_type == GS_DEVICE_DIRECT3D_11 ? "" : "_texture");
	LOAD_EFFECT(effect, path, params);
}

void load_effect_gaussian(blur_filter_data_t *filter)
{
	switch (filter->blur_type) {
	case TYPE_AREA:
	case TYPE_DIRECTIONAL:
		load_gaussian_effect(filter, &filter->effect, "1d");
		break;
	case TYPE_ZOOM:
		load_gaussian_effect(filter, &filter->effect, "radial");
		break;
	case TYPE_MOTION:
		load_gaussian_effect(filter, &filter->effect, "motion");
		break;
	case TYPE_VECTOR:
		load_gaussian_effect(filter, &filter->gv_effect, "vector");
		load_gradient_effect(filter);
		blur_load_effect_dual_kawase(filter);
		break;
	}
}

static void load_gradient_effect(blur_filter_data_t *filter)
{
	const struct effect_param_binding params[] = {
		EFFECT_PARAM("uv_size", filter->param_gradient_uv_size),
		EFFECT_PARAM("image", filter->param_gradient_image),
		EFFECT_PARAM("channel", filter->param_gradient_channel),
	};
	filter->gradient_sample_fn = gradient_sample_function(filter->vector_blur_channel);
	load_effect_with_params(&filter->gradient_effect, "/shaders/blur/gradient_map.effect", params,
				OBS_COUNTOF(params), "<SAMPLE_FUNCTION>", filter->gradient_sample_fn);
}

static void sample_kernel(float radius, blur_filter_data_t *filter)
{
	const size_t max_size = 128;
	const float max_radius = 250.0;
	const float min_radius = 0.0;

	fDarray d_weights;
	da_init(d_weights);

	radius *= 3.0f;
	radius = (float)fmax(fmin(radius, max_radius), min_radius);

	// 1. Calculate discrete weights
	const float bins_per_pixel = ((2.f * (float)gaussian_kernel_size - 1.f)) / (1.f + 2.f * radius);
	size_t current_bin = 0;
	float fractional_bin = 0.5f;
	float ceil_radius = (radius - (float)floor(radius)) < 0.001f ? radius : (float)ceil(radius);
	float fractional_extra = 1.0f - (ceil_radius - radius);

	for (int i = 0; i <= (int)ceil_radius; i++) {
		float fractional_pixel = i < (int)ceil_radius        ? 1.0f
					 : fractional_extra < 0.002f ? 1.0f
								     : fractional_extra;
		float bpp_mult = i == 0 ? 0.5f : 1.0f;
		float weight = 1.0f / bpp_mult * fractional_bin * gaussian_kernel[current_bin];
		float remaining_bins = bpp_mult * fractional_pixel * bins_per_pixel - fractional_bin;
		while ((int)floor(remaining_bins) > 0) {
			current_bin++;
			weight += 1.0f / bpp_mult * gaussian_kernel[current_bin];
			remaining_bins -= 1.f;
		}
		current_bin++;
		if (remaining_bins > 1.e-6f) {
			weight += 1.0f / bpp_mult * gaussian_kernel[current_bin] * remaining_bins;
			fractional_bin = 1.0f - remaining_bins;
		} else {
			fractional_bin = 1.0f;
		}
		if (weight > 1.0001f || weight < 0.0f) {
			blog(LOG_WARNING, "   === BAD WEIGHT VALUE FOR GAUSSIAN === [%d] %f", (int)(d_weights.num + 1),
			     weight);
			weight = 0.0;
		}
		da_push_back(d_weights, &weight);
	}
	fDarray d_offsets;
	da_init(d_offsets);

	// 2. Calculate discrete offsets
	for (int i = 0; i <= (int)ceil_radius; i++) {
		float val = (float)i;
		da_push_back(d_offsets, &val);
	}

	fDarray weights;
	da_init(weights);

	fDarray offsets;
	da_init(offsets);

	DARRAY(float) weight_offset_texture;
	da_init(weight_offset_texture);

	// 3. Calculate linear sampled weights and offsets
	da_push_back(weights, &d_weights.array[0]);
	da_push_back(offsets, &d_offsets.array[0]);

	da_push_back(weight_offset_texture, &d_weights.array[0]);
	da_push_back(weight_offset_texture, &d_offsets.array[0]);

	for (size_t i = 1; i < d_weights.num - 1; i += 2) {
		const float weight = d_weights.array[i] + d_weights.array[i + 1];
		const float offset =
			(d_offsets.array[i] * d_weights.array[i] + d_offsets.array[i + 1] * d_weights.array[i + 1]) /
			weight;

		da_push_back(weights, &weight);
		da_push_back(offsets, &offset);

		da_push_back(weight_offset_texture, &weight);
		da_push_back(weight_offset_texture, &offset);
	}
	if (d_weights.num % 2 == 0) {
		const float weight = d_weights.array[d_weights.num - 1];
		const float offset = d_offsets.array[d_offsets.num - 1];
		da_push_back(weights, &weight);
		da_push_back(offsets, &offset);

		da_push_back(weight_offset_texture, &weight);
		da_push_back(weight_offset_texture, &offset);
	}

	// 4. Pad out kernel arrays to length of max_size
	const size_t kernel_size = weights.num;
	const size_t padding = max_size > weights.num ? max_size - weights.num : 0;

	for (size_t i = 0; i < padding; i++) {
		float pad = 0.0f;
		da_push_back(weights, &pad);
	}
	for (size_t i = 0; i < padding; i++) {
		float pad = 0.0f;
		da_push_back(offsets, &pad);
	}

	// Swap in the new kernel while holding the graphics lock: the render
	// thread reads filter->kernel/offset/kernel_texture while drawing.
	//
	// The kernel and offsets are also uploaded as a texture for OpenGL
	// systems where the red value is the kernel weight and the green value
	// is the offset value.
	obs_enter_graphics();
	fDarray old_kernel = filter->kernel;
	fDarray old_offset = filter->offset;
	filter->kernel = weights;
	filter->offset = offsets;
	filter->kernel_size = kernel_size;

	if (filter->kernel_texture) {
		gs_texture_destroy(filter->kernel_texture);
	}

	filter->kernel_texture = gs_texture_create((uint32_t)weight_offset_texture.num / 2u, 1u, GS_RG32F, 1u,
						   (const uint8_t **)&weight_offset_texture.array, 0);

	if (!filter->kernel_texture) {
		blog(LOG_WARNING, "[Spectrum] Gaussian kernel texture couldn't be created.");
	}
	obs_leave_graphics();

	da_free(old_kernel);
	da_free(old_offset);
	da_free(d_weights);
	da_free(d_offsets);
	da_free(weight_offset_texture);
}
