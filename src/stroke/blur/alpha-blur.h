#pragma once

#include <obs-module.h>

// The glow/shadow mask blurs (single channel). Both leave their result in
// alpha_blur_output.
struct alpha_blur_data;
typedef struct alpha_blur_data alpha_blur_data_t;

struct alpha_blur_data {
	// Conical/Triangular alpha blur
	gs_effect_t *effect_alpha_blur;
	gs_texrender_t *alpha_blur_pass_1;
	gs_texrender_t *alpha_blur_output;

	gs_eparam_t *param_blur_image;
	gs_eparam_t *param_blur_radius;
	gs_eparam_t *param_blur_texel_step;

	// Dual Kawase Blur: ping-pong targets, and a spare that keeps a level
	// for the residual mix.
	gs_effect_t *effect_dual_kawase_downsample;
	gs_effect_t *effect_dual_kawase_upsample;
	gs_effect_t *effect_dual_kawase_mix;
	gs_texrender_t *render;
	gs_texrender_t *render2;
	gs_texrender_t *spare;

	gs_eparam_t *param_downsample_image;
	gs_eparam_t *param_downsample_texel_step;
	gs_eparam_t *param_upsample_image;
	gs_eparam_t *param_upsample_texel_step;

	gs_eparam_t *param_mix_ratio;
	gs_eparam_t *param_mix_image;
	gs_eparam_t *param_mix_image2;
};

extern void alpha_blur_load(alpha_blur_data_t *data);
// Graphics thread.
extern void alpha_blur_destroy(alpha_blur_data_t *data);
extern void alpha_blur(float radius, bool ignore_border, alpha_blur_data_t *data, gs_texrender_t *input);
extern void dual_kawase_blur(int radius, bool ignore_border, alpha_blur_data_t *data, gs_texrender_t *input);
