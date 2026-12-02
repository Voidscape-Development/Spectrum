#include "obs-utils.h"

#include <graphics/matrix4.h>
#include <math.h>

void label_indent(char *label, const char *label_text)
{
	strcpy(label, "\t");
	strcat(label, label_text);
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
// crop OBS adds for "Crop to Bounding Box". Read from the render transform when possible, otherwise from the
// item found in the program scene first, then any scene. Call from the render thread before drawing.
bool mask_get_item_crop(obs_source_t *source, struct vec4 *crop)
{
	const float width = (float)obs_source_get_width(source), height = (float)obs_source_get_height(source);
	if (crop_from_transform(width, height, crop))
		return true;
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
