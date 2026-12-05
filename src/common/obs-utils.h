#pragma once
#include <obs-module.h>

#include <util/dstr.h>
#include <util/threading.h>

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

// Binds a named uniform in an effect to a gs_eparam_t* slot.
struct effect_param_binding {
	const char *name;
	gs_eparam_t **param;
};

#define EFFECT_PARAM(name, slot) {name, &(slot)}

// Returns `render` reset for a new frame, (re)creating it if it is NULL or
// was created with a different color format.
gs_texrender_t *create_or_reset_texrender(gs_texrender_t *render, enum gs_color_format format);
// Pushes the blend state and switches to plain overwrite (pop it after).
void set_blending_parameters(void);
void set_render_parameters(void);
// Copies `source` into `dest` (which must be reset first).
void texrender_set_texture(gs_texture_t *source, gs_texrender_t *dest);
// obs_enum_sources() callback: inserts video sources into a list property, sorted by name.
bool add_source_to_list(void *data, obs_source_t *source);
void setting_visibility(const char *prop_name, bool visible, obs_properties_t *props);

// Reads a shader file, inlining #include "..." directives (relative to the including file).
char *load_shader_from_file(const char *file_name);
// Loads the effect at `effect_file_path` (relative to the module data dir)
// into *effect, destroying any previous effect, and binds every parameter in
// `bindings` (unmatched bindings are set to NULL). If `find` is non-NULL, all
// occurrences of it in the shader source are replaced by `replace` before
// compiling. The swap is done while holding the graphics context, so the
// render thread never sees a destroyed effect or stale parameter handles.
// Returns true on success.
extern bool load_effect_with_params(gs_effect_t **effect, const char *effect_file_path,
				    const struct effect_param_binding *bindings, size_t num_bindings, const char *find,
				    const char *replace);

#define LOAD_EFFECT(effect_ptr, path, bindings)             \
	load_effect_with_params(effect_ptr, path, bindings, \
				OBS_COUNTOF(bindings), NULL, NULL)

// load_effect_with_params() without bindings: returns the new effect (NULL on failure).
gs_effect_t *load_shader_effect(gs_effect_t *effect, const char *effect_file_path);

// Whether rendering a referenced source would render `owner` again (it is,
// or contains, owner), which recurses until OBS crashes. Updated from
// video_tick when the source changes and every second; render trusts it only
// for the source it was made for.
struct cycle_guard {
	const obs_source_t *child; // identity only, never dereferenced
	bool cycle;
	float timer;
};
void cycle_guard_update(struct cycle_guard *g, obs_source_t *child, obs_source_t *owner, float seconds);
// True if `context` may render `source` (not itself, its parent, or a source containing it).
bool cycle_guard_allows(const struct cycle_guard *g, obs_source_t *context, obs_source_t *source);

// A source referenced by name from the settings (a fill source, or the input
// of a stroke/glow/shadow source).
//
// The settings only change the name: source_ref_set_name() may be called
// from any thread. The weak reference is resolved and used only on the
// graphics thread (source_ref_tick() from video_tick, source_ref_get() from
// video_render), so it is never released while the render code is using it.
struct source_ref {
	pthread_mutex_t mutex;
	struct dstr name;  // protected by mutex
	bool name_changed; // protected by mutex

	// Graphics thread only.
	struct dstr resolved_name;
	obs_weak_source_t *weak;
	float retry_timer;

	// The source we hold showing/active (see source_ref_update_activation),
	// and how: 0 = not held, 1 = showing, 2 = active (live, which also
	// counts as showing).
	obs_weak_source_t *held;
	int held_view;
	struct cycle_guard guard;
};

void source_ref_init(struct source_ref *ref);
void source_ref_free(struct source_ref *ref);
void source_ref_set_name(struct source_ref *ref, const char *name);
void source_ref_tick(struct source_ref *ref, float seconds);
// Returns a new strong reference (release it), or NULL.
obs_source_t *source_ref_get(struct source_ref *ref);
bool source_ref_has_name(struct source_ref *ref);
// source_ref_get(), or NULL when rendering it from `context` would recurse. Render thread.
obs_source_t *source_ref_get_safe(struct source_ref *ref, obs_source_t *context);
// Updates the cycle guard without holding the source showing. Graphics thread (video_tick).
void source_ref_check_cycle(struct source_ref *ref, obs_source_t *owner, float seconds);
// Keeps the referenced source showing/active while `owner` is (and `used` is
// true), as a scene does for its items, so sources that only update when
// shown or live (media, browser sources, ...) work as fills and inputs.
// Refuses references that would make a cycle back to `owner`. Graphics
// thread (video_tick).
void source_ref_update_activation(struct source_ref *ref, obs_source_t *owner, bool used, float seconds);

// Renders a source into *texrender (created once and reused between frames)
// and returns its texture, or NULL if the source has no size. Always renders
// in SDR sRGB (OBS tonemaps HDR sources), since the result is used as a
// fill color or shape mask.
gs_texture_t *render_source_to_texture(obs_source_t *source, gs_texrender_t **texrender);

// True if rendering `source` from inside `context` (a filter or a source
// that draws another source) would just render `context` again, e.g. when a
// source is picked as its own fill source.
bool is_self_reference(obs_source_t *context, obs_source_t *source);

// The color space a stroke/glow/shadow filter works and outputs in.
// GS_CS_SRGB is 8-bit SDR; the others are linear float (GS_CS_709_EXTENDED
// is HDR, with 1.0 = SDR white). Pass the spaces the caller wants, most
// preferred first (when rendering: the current space).
enum gs_color_space filter_working_space(obs_source_t *filter, size_t count,
					 const enum gs_color_space *preferred_spaces);

// Shader flags for working in a float (non-SDR) color space: the crop/pad
// pass then sRGB-encodes the input itself (extended range, so HDR values
// above 1.0 survive), and the output pass skips the 8-bit dither.
void set_encode_input(gs_effect_t *effect, enum gs_color_space space);
void set_hdr_output(gs_effect_t *effect, enum gs_color_space space);

#ifdef __cplusplus
}
#endif
