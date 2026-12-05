#include "obs-utils.h"

#include <graphics/matrix4.h>
#include <math.h>

void label_indent(char *label, const char *label_text)
{
	strcpy(label, "\t");
	strcat(label, label_text);
}

bool mask_filter_begin(base_filter_data_t *base)
{
	obs_source_t *target = obs_filter_get_target(base->context);
	base->width = obs_source_get_base_width(target);
	base->height = obs_source_get_base_height(target);

	const enum gs_color_space preferred_spaces[] = {
		GS_CS_SRGB,
		GS_CS_SRGB_16F,
		GS_CS_709_EXTENDED,
	};
	const enum gs_color_space space =
		obs_source_get_color_space(target, OBS_COUNTOF(preferred_spaces), preferred_spaces);
	if (space == GS_CS_709_EXTENDED) {
		obs_source_skip_video_filter(base->context);
		return false;
	}
	return obs_source_process_filter_begin_with_color_space(base->context, gs_get_format_from_space(space), space,
								OBS_NO_DIRECT_RENDERING);
}

void mask_filter_end(base_filter_data_t *base, gs_effect_t *effect, const char *technique)
{
	gs_blend_state_push();
	gs_blend_function_separate(GS_BLEND_SRCALPHA, GS_BLEND_INVSRCALPHA, GS_BLEND_ONE, GS_BLEND_INVSRCALPHA);
	obs_source_process_filter_tech_end(base->context, effect, 0, 0, technique);
	gs_blend_state_pop();
}

void mask_set_uv_size(gs_eparam_t *param, const base_filter_data_t *base)
{
	if (param) {
		struct vec2 uv_size = {.x = (float)base->width, .y = (float)base->height};
		gs_effect_set_vec2(param, &uv_size);
	}
}

gs_texture_t *mask_render_source(gs_texrender_t **render, obs_source_t *source)
{
	const enum gs_color_space preferred_spaces[] = {
		GS_CS_SRGB,
		GS_CS_SRGB_16F,
		GS_CS_709_EXTENDED,
	};
	const enum gs_color_space space =
		obs_source_get_color_space(source, OBS_COUNTOF(preferred_spaces), preferred_spaces);
	*render = create_or_reset_texrender(*render, gs_get_format_from_space(space));

	const uint32_t width = obs_source_get_width(source);
	const uint32_t height = obs_source_get_height(source);
	bool rendered = false;
	gs_blend_state_push();
	gs_blend_function(GS_BLEND_ONE, GS_BLEND_ZERO);
	if (gs_texrender_begin_with_color_space(*render, width, height, space)) {
		struct vec4 clear_color;
		vec4_zero(&clear_color);
		gs_clear(GS_CLEAR_COLOR, &clear_color, 0.0f, 0);
		gs_ortho(0.0f, (float)width, 0.0f, (float)height, -100.0f, 100.0f);
		obs_source_video_render(source);
		gs_texrender_end(*render);
		rendered = true;
	}
	gs_blend_state_pop();
	return rendered ? gs_texrender_get_texture(*render) : NULL;
}

struct item_search {
	const char *name;
	obs_sceneitem_t *item;
};

static bool find_item_in_scene(void *param, obs_source_t *scene_source)
{
	struct item_search *search = param;
	search->item = obs_scene_find_source_recursive(obs_scene_from_source(scene_source), search->name);
	return !search->item;
}

// Splits the overdraw OBS crops off one axis by bounds alignment, swapping sides when flipped (see obs-scene.c).
static void add_bounds_crop(float *tl, float *br, float over, uint32_t align, uint32_t tl_align, uint32_t br_align,
			    bool flipped)
{
	float a = (align & tl_align) ? 0.0f : (align & br_align) ? over : over / 2.0f;
	*tl += roundf(flipped ? over - a : a);
	*br += roundf(flipped ? a : over - a);
}

static bool has_crop(const struct vec4 *crop)
{
	return crop->x > 0.5f || crop->y > 0.5f || crop->z > 0.5f || crop->w > 0.5f;
}

// A cropped scene item renders its source into a texture the size of the visible area, with a transform that
// scales and offsets the crop out of it (render_item in obs-scene.c). When that is the current transform, the crop
// is read straight from it: exact for whichever item is rendering. Only the last filter on a source sees it.
static bool crop_from_transform(float width, float height, struct vec4 *crop)
{
	struct matrix4 m;
	struct gs_rect vp;
	gs_matrix_get(&m);
	gs_get_viewport(&vp);
	if (fabsf(m.x.y) + fabsf(m.y.x) > 1.e-4f || m.x.x < 0.999f || m.y.y < 0.999f ||
	    fabsf(width / m.x.x - (float)vp.cx) > 0.5f || fabsf(height / m.y.y - (float)vp.cy) > 0.5f)
		return false;
	vec4_set(crop, -m.t.x / m.x.x, -m.t.y / m.y.y, 0.0f, 0.0f);
	crop->z = width - crop->x - (float)vp.cx;
	crop->w = height - crop->y - (float)vp.cy;
	return crop->x > -0.5f && crop->y > -0.5f && crop->z > -0.5f && crop->w > -0.5f && has_crop(crop);
}

// Crop (left, top, right, bottom in source pixels) that the source's scene item applies: its own crop plus the
// crop OBS adds for "Crop to Bounding Box", from the item found in the program scene first, then any scene.
// Takes scene locks, so it must not run while rendering: the render thread holds a scene's video lock there,
// and locking another scene (audio, then video) inverts the lock order and deadlocks against the UI thread.
static bool find_item_crop(obs_source_t *source, struct vec4 *crop)
{
	const float width = (float)obs_source_get_width(source), height = (float)obs_source_get_height(source);
	struct item_search search = {obs_source_get_name(source), NULL};
	obs_source_t *output = obs_get_output_source(0);
	obs_source_t *program = output && obs_source_get_type(output) == OBS_SOURCE_TYPE_TRANSITION
					? obs_transition_get_active_source(output)
					: obs_source_get_ref(output);
	if (program)
		find_item_in_scene(&search, program);
	obs_source_release(program);
	obs_source_release(output);
	if (!search.item)
		obs_enum_scenes(find_item_in_scene, &search);
	if (!search.item)
		return false;

	struct obs_sceneitem_crop c;
	obs_sceneitem_get_crop(search.item, &c);
	vec4_set(crop, (float)c.left, (float)c.top, (float)c.right, (float)c.bottom);

	enum obs_bounds_type type = obs_sceneitem_get_bounds_type(search.item);
	if (obs_sceneitem_get_bounds_crop(search.item) &&
	    (type == OBS_BOUNDS_SCALE_OUTER || type == OBS_BOUNDS_SCALE_TO_WIDTH ||
	     type == OBS_BOUNDS_SCALE_TO_HEIGHT)) {
		struct vec2 scale, bounds;
		obs_sceneitem_get_scale(search.item, &scale);
		obs_sceneitem_get_bounds(search.item, &bounds);
		float w = (width - crop->x - crop->z) * fabsf(scale.x);
		float h = (height - crop->y - crop->w) * fabsf(scale.y);
		float mul = type == OBS_BOUNDS_SCALE_TO_WIDTH    ? bounds.x / w
			    : type == OBS_BOUNDS_SCALE_TO_HEIGHT ? bounds.y / h
			    : bounds.x / bounds.y < w / h        ? bounds.y / h
								 : bounds.x / w;
		uint32_t align = obs_sceneitem_get_bounds_alignment(search.item);
		if (bounds.x - w * mul < -0.1f)
			add_bounds_crop(&crop->x, &crop->z, (w * mul - bounds.x) / (fabsf(scale.x) * mul), align,
					OBS_ALIGN_LEFT, OBS_ALIGN_RIGHT, scale.x < 0.0f);
		else if (bounds.y - h * mul < -0.1f)
			add_bounds_crop(&crop->y, &crop->w, (h * mul - bounds.y) / (fabsf(scale.y) * mul), align,
					OBS_ALIGN_TOP, OBS_ALIGN_BOTTOM, scale.y < 0.0f);
	}
	return has_crop(crop);
}

void mask_tick_item_crop(base_filter_data_t *base)
{
	obs_source_t *parent = obs_filter_get_parent(base->context);
	base->has_item_crop = parent && find_item_crop(parent, &base->item_crop);
}

// Read from the render transform when possible (exact for whichever item is rendering), otherwise the crop
// looked up in the last video_tick. Call before the filter starts drawing.
bool mask_get_item_crop(base_filter_data_t *base, struct vec4 *crop)
{
	obs_source_t *source = obs_filter_get_parent(base->context);
	if (source &&
	    crop_from_transform((float)obs_source_get_width(source), (float)obs_source_get_height(source), crop))
		return true;
	*crop = base->item_crop;
	return base->has_item_crop;
}
