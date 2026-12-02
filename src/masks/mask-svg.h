#pragma once

#include <obs-module.h>
#include <util/dstr.h>
#include <util/darray.h>
#include <graphics/matrix4.h>
#include "base-filter.h"
#include "color-adjustments.h"

struct mask_svg_data;
typedef struct mask_svg_data mask_svg_data_t;

#define SVG_SCALE_WIDTH 1
#define SVG_SCALE_WIDTH_LABEL "MaskFilter.SvgMask.ScaleBy.Width"
#define SVG_SCALE_HEIGHT 2
#define SVG_SCALE_HEIGHT_LABEL "MaskFilter.SvgMask.ScaleBy.Height"
#define SVG_SCALE_BOTH 3
#define SVG_SCALE_BOTH_LABEL "MaskFilter.SvgMask.ScaleBy.Both"

#define SVG_INPUT_TYPE_FILE 1
#define SVG_INPUT_TYPE_FILE_LABEL "MaskFilter.SvgMask.InputType.File"
#define SVG_INPUT_TYPE_TEXT 2
#define SVG_INPUT_TYPE_TEXT_LABEL "MaskFilter.SvgMask.InputType.Text"

#define SVG_GENERATE_NEW_SMALL 1
#define SVG_GENERATE_NEW_LARGE 2
#define SVG_GENERATE_ALL 3

#define SVG_ANCHOR_TOP_LEFT 1
#define SVG_ANCHOR_TOP_LEFT_LABEL "MaskFilter.SvgMask.Anchor.TopLeft"
#define SVG_ANCHOR_TOP_CENTER 2
#define SVG_ANCHOR_TOP_CENTER_LABEL "MaskFilter.SvgMask.Anchor.TopCenter"
#define SVG_ANCHOR_TOP_RIGHT 3
#define SVG_ANCHOR_TOP_RIGHT_LABEL "MaskFilter.SvgMask.Anchor.TopRight"
#define SVG_ANCHOR_CENTER_LEFT 4
#define SVG_ANCHOR_CENTER_LEFT_LABEL "MaskFilter.SvgMask.Anchor.CenterLeft"
#define SVG_ANCHOR_CENTER_CENTER 5
#define SVG_ANCHOR_CENTER_CENTER_LABEL "MaskFilter.SvgMask.Anchor.CenterCenter"
#define SVG_ANCHOR_CENTER_RIGHT 6
#define SVG_ANCHOR_CENTER_RIGHT_LABEL "MaskFilter.SvgMask.Anchor.CenterRight"
#define SVG_ANCHOR_BOTTOM_LEFT 7
#define SVG_ANCHOR_BOTTOM_LEFT_LABEL "MaskFilter.SvgMask.Anchor.BottomLeft"
#define SVG_ANCHOR_BOTTOM_CENTER 8
#define SVG_ANCHOR_BOTTOM_CENTER_LABEL "MaskFilter.SvgMask.Anchor.BottomCenter"
#define SVG_ANCHOR_BOTTOM_RIGHT 9
#define SVG_ANCHOR_BOTTOM_RIGHT_LABEL "MaskFilter.SvgMask.Anchor.BottomRight"
#define SVG_ANCHOR_MANUAL 10
#define SVG_ANCHOR_MANUAL_LABEL "MaskFilter.SvgMask.Anchor.Manual"

struct mask_svg_data {
	gs_effect_t *effect_svg_mask;

	gs_eparam_t *param_svg_image;
	gs_eparam_t *param_uv_size;
	gs_eparam_t *param_svg_uv_size;
	gs_eparam_t *param_offset;
	gs_eparam_t *param_primary_alpha;
	gs_eparam_t *param_secondary_alpha;
	gs_eparam_t *param_invert;
	gs_eparam_t *param_anchor;
	gs_eparam_t *param_rotation_matrix;
	color_adj_params_t param_adj;

	int input_type;

	uint32_t scale_by;
	uint32_t target_width;
	uint32_t target_height;

	uint32_t texture_width;
	uint32_t texture_height;

	uint32_t svg_render_width;
	uint32_t svg_render_height;

	uint32_t max_texture_size;

	int offset_x;
	int offset_y;

	float rotation;
	bool invert;

	struct vec2 anchor;
	struct matrix4 rotation_matrix;

	size_t textureIndex;

	struct dstr svg_image_path;
	struct dstr svg_text;

	DARRAY(gs_texture_t *) textures;
};

extern mask_svg_data_t *mask_svg_create(obs_data_t *settings, base_filter_data_t *base);
extern void mask_svg_destroy(mask_svg_data_t *data);
extern void mask_svg_update(mask_svg_data_t *data, base_filter_data_t *base, obs_data_t *settings);
extern void mask_svg_properties(obs_properties_t *props, mask_svg_data_t *data);
extern void render_mask_svg(mask_svg_data_t *data, base_filter_data_t *base, color_adjustments_data_t *color_adj);
