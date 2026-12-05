// Spectrum Motion: gentle looping movement of a source inside its bounds:
// pulse (towards the camera and back), drift (a slow random wander), bob
// (floating) and sway (a 3D tilt wobble). The motions combine into one
// perspective mapping per frame, and the content shrinks just enough that
// the largest movement never leaves the source's frame.

#include "../common/fx-filter.h"

#include <math.h>

enum { EASE_SINE, EASE_LINEAR, EASE_SMOOTH, EASE_IN_OUT, EASE_IN, EASE_OUT };

#define FOV_DEG 45.0

// A loop in [-1, 1] at phase p (cycles): -1 at rest, 1 half way.
static double wave(double p, int ease)
{
	const double u = 1.0 - fabs(2.0 * (p - floor(p)) - 1.0);
	switch (ease) {
	case EASE_LINEAR:
		return 2.0 * u - 1.0;
	case EASE_SMOOTH:
		return 2.0 * u * u * (3.0 - 2.0 * u) - 1.0;
	case EASE_IN_OUT:
		return 2.0 * u * u * u * (u * (u * 6.0 - 15.0) + 10.0) - 1.0;
	case EASE_IN:
		return 2.0 * u * u - 1.0;
	case EASE_OUT:
		return 1.0 - 2.0 * (1.0 - u) * (1.0 - u);
	default:
		return -cos(M_PI * u);
	}
}

static double hash(uint32_t x)
{
	x ^= x >> 16;
	x *= 0x7feb352dU;
	x ^= x >> 15;
	x *= 0x846ca68bU;
	x ^= x >> 16;
	return (double)x / 4294967296.0;
}

// Smooth, never repeating noise in [-1, 1]: three sines at unrelated
// frequencies and seeded phases. t in (average) cycles.
static double drift(double t, uint32_t seed, uint32_t axis)
{
	static const double freq[3] = {1.0, 1.618, 2.718}, amp[3] = {1.0, 0.5, 0.25};
	double sum = 0.0;
	for (uint32_t i = 0; i < 3; i++) {
		const uint32_t k = seed * 16u + axis * 3u + i;
		sum += amp[i] * sin(2.0 * M_PI * (t * freq[i] * (0.8 + 0.4 * hash(k * 2u + 1u)) + hash(k * 2u)));
	}
	return sum / 1.75;
}

// R = Rz * Ry * Rx, angles in degrees (as Spectrum Warp's tilt).
static void rotation(double ax, double ay, double az, double r[9])
{
	const double deg = M_PI / 180.0;
	const double cx = cos(ax * deg), sx = sin(ax * deg), cy = cos(ay * deg), sy = sin(ay * deg);
	const double cz = cos(az * deg), sz = sin(az * deg);
	r[0] = cz * cy;
	r[1] = cz * sy * sx - sz * cx;
	r[3] = sz * cy;
	r[4] = sz * sy * sx + cz * cx;
	r[6] = -sy;
	r[7] = cy * sx;
}

struct motion_state {
	double scale, tx, ty; // pulse scale, offset in px
	double ax, ay, az;    // degrees
};

static double setting(obs_data_t *s, obs_data_t *to, float t, const char *key)
{
	return fx_lerp_setting(s, to, t, key);
}

static double period(obs_data_t *s, obs_data_t *to, float t, const char *key)
{
	return fmax(setting(s, to, t, key), 0.1);
}

static void motion_at(obs_data_t *s, obs_data_t *to, float t, double time, double sw, double sh, struct motion_state *m)
{
	const int ease = (int)obs_data_get_int(s, "mo_ease");
	const double phase = setting(s, to, t, "mo_phase") / 100.0;
	const uint32_t seed = (uint32_t)obs_data_get_int(s, "mo_seed");

	m->scale = 1.0 + setting(s, to, t, "mo_pulse") / 100.0 *
				 (wave(time / period(s, to, t, "mo_pulse_period") + phase, ease) + 1.0) * 0.5;

	const double dt = time / period(s, to, t, "mo_drift_period") + phase;
	const double drift_amt = setting(s, to, t, "mo_drift") / 100.0;
	const double bob = setting(s, to, t, "mo_bob") / 100.0;
	m->tx = drift_amt * sw * drift(dt, seed, 0);
	m->ty = drift_amt * sh * drift(dt, seed, 1) -
		bob * sh * wave(time / period(s, to, t, "mo_bob_period") + phase, ease);

	const double sp = time / period(s, to, t, "mo_sway_period") + phase;
	m->ax = setting(s, to, t, "mo_sway_tilt") * wave(sp + 0.25, ease);
	m->ay = setting(s, to, t, "mo_sway_turn") * wave(sp, ease);
	m->az = setting(s, to, t, "mo_sway_roll") * wave(sp + 0.5, ease) +
		setting(s, to, t, "mo_drift_rotate") * drift(dt, seed, 2);
}

// The farthest the content reaches from the centre at the motion's
// extremes (pulse fully in, rotations at their limits, without offsets).
static void motion_extent(obs_data_t *s, obs_data_t *to, float t, double sw, double sh, double d, double *ex,
			  double *ey)
{
	const double a = 1.0 + fmax(setting(s, to, t, "mo_pulse"), 0.0) / 100.0;
	const double mx = fabs(setting(s, to, t, "mo_sway_tilt"));
	const double my = fabs(setting(s, to, t, "mo_sway_turn"));
	const double mz = fabs(setting(s, to, t, "mo_sway_roll")) + fabs(setting(s, to, t, "mo_drift_rotate"));
	*ex = *ey = 0.0;
	for (int i = 0; i < 8; i++) {
		double r[9];
		rotation(i & 1 ? mx : -mx, i & 2 ? my : -my, i & 4 ? fmin(mz, 90.0) : -fmin(mz, 90.0), r);
		for (int c = 0; c < 4; c++) {
			const double qx = (c & 1 ? 0.5 : -0.5) * sw * a, qy = (c & 2 ? 0.5 : -0.5) * sh * a;
			const double w = fmax(r[6] * qx + r[7] * qy + d, d * 0.05);
			*ex = fmax(*ex, fabs(d * (r[0] * qx + r[1] * qy) / w));
			*ey = fmax(*ey, fabs(d * (r[3] * qx + r[4] * qy) / w));
		}
	}
}

static void motion_set_params(fx_filter_t *fx, gs_effect_t *effect, obs_data_t *s, obs_data_t *to, float t,
			      uint32_t width, uint32_t height)
{
	const double sw = width, sh = height, cx = sw * 0.5, cy = sh * 0.5;
	const double d = 0.5 * sqrt(sw * sw + sh * sh) / tan(FOV_DEG * M_PI / 360.0);
	struct motion_state m;
	motion_at(s, to, t, *(double *)fx->user, sw, sh, &m);

	double fit = 1.0;
	if (obs_data_get_bool(s, "mo_fit")) {
		double ex, ey;
		motion_extent(s, to, t, sw, sh, d, &ex, &ey);
		const double drift_amt = fabs(setting(s, to, t, "mo_drift")) / 100.0;
		const double bob = fabs(setting(s, to, t, "mo_bob")) / 100.0;
		fit = fmin(1.0, fmin(cx / (ex + drift_amt * sw), cy / (ey + (drift_amt + bob) * sh)));
	}

	// Source px (relative to the centre) -> homogeneous output px:
	// scaled, rotated, projected, then fitted and offset.
	double r[9];
	rotation(m.ax, m.ay, m.az, r);
	const double a = m.scale, ox = cx + fit * m.tx, oy = cy + fit * m.ty, f = fit * d;
	const double fwd[9] = {
		a * (f * r[0] + ox * r[6]),
		a * (f * r[1] + ox * r[7]),
		ox * d,
		a * (f * r[3] + oy * r[6]),
		a * (f * r[4] + oy * r[7]),
		oy * d,
		a * r[6],
		a * r[7],
		d,
	};
	// Invert (adjugate; the scale doesn't matter) and move the origin
	// back to the source's corner.
	double inv[9] = {
		fwd[4] * fwd[8] - fwd[5] * fwd[7], fwd[2] * fwd[7] - fwd[1] * fwd[8], fwd[1] * fwd[5] - fwd[2] * fwd[4],
		fwd[5] * fwd[6] - fwd[3] * fwd[8], fwd[0] * fwd[8] - fwd[2] * fwd[6], fwd[2] * fwd[3] - fwd[0] * fwd[5],
		fwd[3] * fwd[7] - fwd[4] * fwd[6], fwd[1] * fwd[6] - fwd[0] * fwd[7], fwd[0] * fwd[4] - fwd[1] * fwd[3],
	};
	// The adjugate is the inverse times det: flip it with a negative det
	// so points in front of the camera keep a positive w.
	const double sign = fwd[0] * inv[0] + fwd[1] * inv[3] + fwd[2] * inv[6] < 0.0 ? -1.0 : 1.0;
	const char *names[3] = {"hom0", "hom1", "hom2"};
	for (int i = 0; i < 3; i++) {
		// Row i of shift(+c) * inv: x and y gain c times the w row.
		const double k = i == 0 ? cx : i == 1 ? cy : 0.0;
		const double *row = inv + i * 3;
		fx_set_vec4(effect, names[i], (float)(sign * (row[0] + k * inv[6])),
			    (float)(sign * (row[1] + k * inv[7])), (float)(sign * (row[2] + k * inv[8])), 0.0f);
	}
}

static void motion_create(fx_filter_t *fx, obs_data_t *settings)
{
	UNUSED_PARAMETER(settings);
	fx->user = bzalloc(sizeof(double));
}

static void motion_tick(fx_filter_t *fx, float seconds)
{
	*(double *)fx->user += seconds;
}

static void motion_destroy(fx_filter_t *fx)
{
	bfree(fx->user);
}

static const struct fx_filter_def motion_def = {
	.name = "MotionFilter",
	.effect_file = "shaders/fx/motion.effect",
	.dither_key = "mo_dither",
	.set_params = motion_set_params,
	.create = motion_create,
	.tick = motion_tick,
	.destroy = motion_destroy,
};

static void motion_defaults(obs_data_t *settings)
{
	obs_data_set_default_double(settings, "mo_pulse", 6.0);
	obs_data_set_default_double(settings, "mo_pulse_period", 4.0);
	obs_data_set_default_double(settings, "mo_drift_period", 12.0);
	obs_data_set_default_double(settings, "mo_bob_period", 3.0);
	obs_data_set_default_double(settings, "mo_sway_period", 6.0);
	obs_data_set_default_int(settings, "mo_ease", EASE_SINE);
	obs_data_set_default_bool(settings, "mo_fit", true);
	obs_data_set_default_bool(settings, "mo_dither", true);
}

static obs_properties_t *group(obs_properties_t *props, const char *key, const char *text)
{
	obs_properties_t *g = obs_properties_create();
	obs_properties_add_group(props, key, obs_module_text(text), OBS_GROUP_NORMAL, g);
	return g;
}

static obs_properties_t *motion_properties(void *data)
{
	UNUSED_PARAMETER(data);
	obs_properties_t *props = obs_properties_create();
	obs_properties_t *g;

	g = group(props, "mo_pulse_group", "Motion.Pulse");
	fx_slider(g, "mo_pulse", "Fx.Amount", 0.0, 50.0, 0.1, "%");
	fx_slider(g, "mo_pulse_period", "Motion.Period", 0.5, 60.0, 0.1, "s");

	g = group(props, "mo_drift_group", "Motion.Drift");
	fx_slider(g, "mo_drift", "Fx.Amount", 0.0, 25.0, 0.1, "%");
	fx_slider(g, "mo_drift_rotate", "Motion.Rotation", 0.0, 30.0, 0.1, "°");
	fx_slider(g, "mo_drift_period", "Motion.Period", 0.5, 60.0, 0.1, "s");

	g = group(props, "mo_bob_group", "Motion.Bob");
	fx_slider(g, "mo_bob", "Fx.Amount", 0.0, 25.0, 0.1, "%");
	fx_slider(g, "mo_bob_period", "Motion.Period", 0.5, 60.0, 0.1, "s");

	g = group(props, "mo_sway_group", "Motion.Sway");
	fx_slider(g, "mo_sway_turn", "Warp.TiltY", 0.0, 45.0, 0.1, "°");
	fx_slider(g, "mo_sway_tilt", "Warp.TiltX", 0.0, 45.0, 0.1, "°");
	fx_slider(g, "mo_sway_roll", "Warp.TiltZ", 0.0, 30.0, 0.1, "°");
	fx_slider(g, "mo_sway_period", "Motion.Period", 0.5, 60.0, 0.1, "s");

	g = group(props, "mo_timing_group", "Motion.Timing");
	obs_property_t *p = obs_properties_add_list(g, "mo_ease", obs_module_text("Transition.Easing"),
						    OBS_COMBO_TYPE_LIST, OBS_COMBO_FORMAT_INT);
	obs_property_list_add_int(p, obs_module_text("Motion.Ease.Sine"), EASE_SINE);
	obs_property_list_add_int(p, obs_module_text("Gradient.Ease.Linear"), EASE_LINEAR);
	obs_property_list_add_int(p, obs_module_text("Gradient.Ease.Smooth"), EASE_SMOOTH);
	obs_property_list_add_int(p, obs_module_text("Gradient.Ease.InOut"), EASE_IN_OUT);
	obs_property_list_add_int(p, obs_module_text("Gradient.Ease.In"), EASE_IN);
	obs_property_list_add_int(p, obs_module_text("Gradient.Ease.Out"), EASE_OUT);
	fx_slider(g, "mo_phase", "Motion.Phase", 0.0, 100.0, 0.1, "%");
	obs_properties_add_int(g, "mo_seed", obs_module_text("Noise.Seed"), 0, 9999, 1);

	p = obs_properties_add_bool(props, "mo_fit", obs_module_text("Motion.Fit"));
	obs_property_set_long_description(p, obs_module_text("Motion.Fit.Description"));
	obs_properties_add_bool(props, "mo_dither", obs_module_text("Gradient.Dither"));
	return props;
}

struct obs_source_info spectrum_motion_filter = {
	FX_FILTER_INFO("spectrum_motion_filter", motion_def),
	.get_properties = motion_properties,
	.get_defaults = motion_defaults,
};
