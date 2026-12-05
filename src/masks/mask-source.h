#pragma once

#include <obs-module.h>
#include <util/dstr.h>
#include "base-filter.h"
#include "color-adjustments.h"
#include "../common/obs-utils.h"

#define MASK_SOURCE_FILTER_ALPHA 1
#define MASK_SOURCE_FILTER_ALPHA_LABEL "MaskFilter.SourceMask.Filter.Alpha"
#define MASK_SOURCE_FILTER_GRAYSCALE 2
#define MASK_SOURCE_FILTER_GRAYSCALE_LABEL "MaskFilter.SourceMask.Filter.Grayscale"
#define MASK_SOURCE_FILTER_LUMINOSITY 3
#define MASK_SOURCE_FILTER_LUMINOSITY_LABEL "MaskFilter.SourceMask.Filter.Luminosity"
#define MASK_SOURCE_FILTER_SLIDERS 4
#define MASK_SOURCE_FILTER_SLIDERS_LABEL "MaskFilter.SourceMask.Filter.Sliders"

#define MASK_SOURCE_COMPRESSION_NONE 1
#define MASK_SOURCE_COMPRESSION_NONE_LABEL "MaskFilter.SourceMask.Compression.None"
#define MASK_SOURCE_COMPRESSION_THRESHOLD 2
#define MASK_SOURCE_COMPRESSION_THRESHOLD_LABEL "MaskFilter.SourceMask.Compression.Threshold"
#define MASK_SOURCE_COMPRESSION_RANGE 3
#define MASK_SOURCE_COMPRESSION_RANGE_LABEL "MaskFilter.SourceMask.Compression.Range"

#define MASK_SOURCE_SCALING_STRETCH 0
#define MASK_SOURCE_SCALING_STRETCH_LABEL "MaskFilter.SourceMask.SourceScaling.Stretch"
#define MASK_SOURCE_SCALING_MANUAL 1
#define MASK_SOURCE_SCALING_MANUAL_LABEL "MaskFilter.SourceMask.SourceScaling.Manual"

#define MASK_SOURCE_SCALE_BY_PERCENT 0
#define MASK_SOURCE_SCALE_BY_PERCENT_LABEL "MaskFilter.SourceMask.SourceScaling.ScaleBy.Percent"
#define MASK_SOURCE_SCALE_BY_WIDTH 1
#define MASK_SOURCE_SCALE_BY_WIDTH_LABEL "MaskFilter.SourceMask.SourceScaling.ScaleBy.Width"
#define MASK_SOURCE_SCALE_BY_HEIGHT 2
#define MASK_SOURCE_SCALE_BY_HEIGHT_LABEL "MaskFilter.SourceMask.SourceScaling.ScaleBy.Height"
#define MASK_SOURCE_SCALE_BY_WIDTH_HEIGHT 3
#define MASK_SOURCE_SCALE_BY_WIDTH_HEIGHT_LABEL "MaskFilter.SourceMask.SourceScaling.ScaleBy.WidthHeight"

#define MASK_SOURCE_BOUNDARY_NONE 0
#define MASK_SOURCE_BOUNDARY_NONE_LABEL "MaskFilter.SourceMask.SourceScaling.Boundary.None"
#define MASK_SOURCE_BOUNDARY_EXTEND 1
#define MASK_SOURCE_BOUNDARY_EXTEND_LABEL "MaskFilter.SourceMask.SourceScaling.Boundary.Extend"
#define MASK_SOURCE_BOUNDARY_TILE 2
#define MASK_SOURCE_BOUNDARY_TILE_LABEL "MaskFilter.SourceMask.SourceScaling.Boundary.Tile"
#define MASK_SOURCE_BOUNDARY_MIRROR 3
#define MASK_SOURCE_BOUNDARY_MIRROR_LABEL "MaskFilter.SourceMask.SourceScaling.Boundary.Mirror"

#define MASK_SOURCE_MASK_POSITION_TL 0
#define MASK_SOURCE_MASK_POSITION_TL_LABEL "MaskFilter.SourceMask.SourceScaling.PositionalAlignment.TL"
#define MASK_SOURCE_MASK_POSITION_TC 1
#define MASK_SOURCE_MASK_POSITION_TC_LABEL "MaskFilter.SourceMask.SourceScaling.PositionalAlignment.TC"
#define MASK_SOURCE_MASK_POSITION_TR 2
#define MASK_SOURCE_MASK_POSITION_TR_LABEL "MaskFilter.SourceMask.SourceScaling.PositionalAlignment.TR"
#define MASK_SOURCE_MASK_POSITION_CL 3
#define MASK_SOURCE_MASK_POSITION_CL_LABEL "MaskFilter.SourceMask.SourceScaling.PositionalAlignment.CL"
#define MASK_SOURCE_MASK_POSITION_CC 4
#define MASK_SOURCE_MASK_POSITION_CC_LABEL "MaskFilter.SourceMask.SourceScaling.PositionalAlignment.CC"
#define MASK_SOURCE_MASK_POSITION_CR 5
#define MASK_SOURCE_MASK_POSITION_CR_LABEL "MaskFilter.SourceMask.SourceScaling.PositionalAlignment.CR"
#define MASK_SOURCE_MASK_POSITION_BL 6
#define MASK_SOURCE_MASK_POSITION_BL_LABEL "MaskFilter.SourceMask.SourceScaling.PositionalAlignment.BL"
#define MASK_SOURCE_MASK_POSITION_BC 7
#define MASK_SOURCE_MASK_POSITION_BC_LABEL "MaskFilter.SourceMask.SourceScaling.PositionalAlignment.BC"
#define MASK_SOURCE_MASK_POSITION_BR 8
#define MASK_SOURCE_MASK_POSITION_BR_LABEL "MaskFilter.SourceMask.SourceScaling.PositionalAlignment.BR"

struct source_mask_params {
	gs_eparam_t *source_image;
	gs_eparam_t *source_image_size;
	gs_eparam_t *mask_image_size;
	gs_eparam_t *mask_offset;
	gs_eparam_t *mask_rotation;
	gs_eparam_t *positional_offset;
	gs_eparam_t *mask_position;
	gs_eparam_t *invert;
	gs_eparam_t *channel_multipliers;
	gs_eparam_t *multiplier;
	gs_eparam_t *threshold_value;
	gs_eparam_t *range_min;
	gs_eparam_t *range_max;
	color_adj_params_t adj;
};

struct mask_source_data;
typedef struct mask_source_data mask_source_data_t;

struct mask_source_data {
	gs_texrender_t *source_mask_texrender;
	gs_effect_t *effect_source_mask;
	struct source_mask_params params;

	gs_texture_t *mask_texture;

	uint32_t source_mask_filter_type;
	struct source_ref mask_source;
	struct vec4 channel_multipliers;
	float multiplier;
	bool source_invert;
	uint32_t compression_type;
	float threshold_value;
	float range_min;
	float range_max;
	char *mask_image_path;
	uint32_t mask_source_scaling;
	uint32_t mask_source_scale_by;
	float mask_scale_pct;
	float mask_scale_width;
	float mask_scale_height;
	struct vec2 mask_source_size;
	struct vec2 source_size;
	struct vec2 mask_offset;
	struct vec2 mask_position;
	uint32_t boundary_horizontal;
	uint32_t boundary_vertical;
	struct vec2 positional_alignment;
	float rotation;
};

extern mask_source_data_t *mask_source_create(obs_data_t *settings);
extern void mask_source_destroy(mask_source_data_t *data);
extern void mask_source_update(mask_source_data_t *data, obs_data_t *settings);
extern void mask_source_defaults(obs_data_t *settings);
// Resolves the mask source by name. Graphics thread (video_tick).
extern void mask_source_tick(mask_source_data_t *data, obs_source_t *owner, float seconds);
extern void source_mask_top_properties(obs_properties_t *props, mask_source_data_t *data);
extern void source_mask_bot_properties(obs_properties_t *props, mask_source_data_t *data);
extern void render_source_mask(mask_source_data_t *data, base_filter_data_t *base, color_adjustments_data_t *color_adj);
extern void render_image_mask(mask_source_data_t *data, base_filter_data_t *base, color_adjustments_data_t *color_adj);
extern bool setting_mask_source_filter_modified(obs_properties_t *props, obs_property_t *p, obs_data_t *settings);
