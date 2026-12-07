#ifndef FPV_FFI_H
#define FPV_FFI_H

#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>

/**
 * One axis in Betaflight CLI units: rc_rate = `roll_rc_rate` (1..255), srate = `roll_srate`
 * (0..255), expo = `roll_expo` (0..100), rate_limit = `roll_rate_limit` (200..1998).
 */
typedef struct FpvAxisRates {
  float rc_rate;
  float srate;
  float expo;
  float rate_limit;
} FpvAxisRates;

/**
 * A Betaflight rate profile. rates_type: 0 BETAFLIGHT, 1 RACEFLIGHT, 2 KISS, 3 ACTUAL, 4 QUICK.
 * thr_mid / thr_expo are 0..1 (Configurator values). throttle_limit_type: 0 OFF, 1 SCALE, 2 CLIP.
 */
typedef struct FpvRates {
  uint32_t rates_type;
  struct FpvAxisRates roll;
  struct FpvAxisRates pitch;
  struct FpvAxisRates yaw;
  float thr_mid;
  float thr_expo;
  uint32_t throttle_limit_type;
  float throttle_limit_percent;
  bool quick_rates_rc_expo;
} FpvRates;

/**
 * Airframe: preset 0 = 5" freestyle 6S, 1 = 5" freestyle + GoPro, 2 = 5" race, 3 = 3" cinewhoop.
 * auw_g = all-up weight incl. battery; motor_thrust_g = max static thrust of one motor.
 * camera_tilt_deg / fov_deg are used by the host only.
 */
typedef struct FpvQuadSetup {
  uint32_t preset;
  float auw_g;
  float motor_thrust_g;
  float camera_tilt_deg;
  float fov_deg;
} FpvQuadSetup;

/**
 * Derived numbers shown in the QUAD tab.
 */
typedef struct FpvQuadStats {
  float thrust_to_weight;
  /**
   * Motor command that hovers (0..1), ignoring inflow / prop wash.
   */
  float hover_motor;
  float mass_kg;
  float max_thrust_n;
} FpvQuadStats;

typedef struct FpvProfile {
  struct FpvQuadSetup quad;
  struct FpvRates rates;
} FpvProfile;

#ifdef __cplusplus
extern "C" {
#endif

typedef struct FpvQuadHandle {
  uint8_t _private[0];
} FpvQuadHandle;

typedef struct FpvVector3 {
  float x;
  float y;
  float z;
} FpvVector3;

typedef struct FpvQuaternion {
  float w;
  float x;
  float y;
  float z;
} FpvQuaternion;

typedef struct FpvState {
  struct FpvVector3 position;
  struct FpvVector3 velocity;
  struct FpvQuaternion orientation;
  struct FpvVector3 angular_velocity;
} FpvState;

typedef struct FpvStepResult {
  struct FpvState state;
  float motor_outputs[4];
} FpvStepResult;

typedef struct FpvInputHandle {
  uint8_t _private[0];
} FpvInputHandle;

typedef struct FpvInputState {
  float throttle;
  float roll;
  float pitch;
  float yaw;
  bool armed;
  uint32_t mode;
} FpvInputState;

struct FpvQuadHandle *fpv_quad_create_from_toml(const char *config_toml);

struct FpvQuadHandle *fpv_quad_create_preset(const char *preset);

void fpv_quad_destroy(struct FpvQuadHandle *handle);

bool fpv_quad_set_rate_config(struct FpvQuadHandle *handle, const char *rate_config_toml);

bool fpv_quad_step(struct FpvQuadHandle *handle,
                   float dt,
                   const float *sticks,
                   bool armed,
                   struct FpvStepResult *out_result);

bool fpv_quad_reset(struct FpvQuadHandle *handle, struct FpvState state);

bool fpv_quad_teleport(struct FpvQuadHandle *handle,
                       struct FpvVector3 position,
                       struct FpvQuaternion orientation);

bool fpv_quad_apply_collision_impulse(struct FpvQuadHandle *handle,
                                      struct FpvVector3 impulse,
                                      struct FpvVector3 contact_point);

/**
 * Overwrite position, velocity and angular velocity (world/body frames as in FpvState)
 * without resetting orientation, motor spool or PID state. For host-side collision response.
 */
bool fpv_quad_set_kinematics(struct FpvQuadHandle *handle,
                             struct FpvVector3 position,
                             struct FpvVector3 velocity,
                             struct FpvVector3 angular_velocity);

bool fpv_quad_get_state(const struct FpvQuadHandle *handle, struct FpvState *out_state);

bool fpv_quad_get_motor_outputs(const struct FpvQuadHandle *handle, float *out_motors);

const char *fpv_get_version(void);

void fpv_free_string(char *s);

struct FpvInputHandle *fpv_input_create(void);

void fpv_input_destroy(struct FpvInputHandle *handle);

bool fpv_input_detect_controller(struct FpvInputHandle *handle);

bool fpv_input_has_controller(const struct FpvInputHandle *handle);

char *fpv_input_list_devices(const struct FpvInputHandle *handle, uint32_t *out_count);

bool fpv_input_load_profile_toml(struct FpvInputHandle *handle, const char *profile_toml);

bool fpv_input_load_taranis_profile(struct FpvInputHandle *handle);

/**
 * Active input device: 0 = none, 1 = radio / joystick, 2 = gamepad (Xbox / XInput).
 */
uint32_t fpv_input_device_kind(const struct FpvInputHandle *handle);

/**
 * Button edges latched since the last call (gamepad only): bit 0 = arm toggle, bit 1 = reset,
 * bit 2 = next map, bit 3 = previous map. Reading clears them.
 */
uint32_t fpv_input_take_events(struct FpvInputHandle *handle);

/**
 * Load a gamepad mapping (see Config/gamepad.toml). Missing keys use defaults.
 */
bool fpv_input_load_gamepad_profile_toml(struct FpvInputHandle *handle, const char *profile_toml);

/**
 * Map raw gamepad axes through the handle's gamepad.toml profile (or defaults if handle is null).
 * `left_y`/`right_y` must already be up-positive, `right`/`left` trigger 0..1. Writes sticks only;
 * armed and mode are left 0.
 */
bool fpv_input_map_gamepad(const struct FpvInputHandle *handle,
                           float left_x,
                           float left_y,
                           float right_x,
                           float right_y,
                           float left_trigger,
                           float right_trigger,
                           struct FpvInputState *out_state);

/**
 * Connected gilrs devices as `"name (radio|gamepad)"` lines, for the host log.
 * Returns null if none are connected; caller must `fpv_free_string`.
 */
char *fpv_input_describe_devices(const struct FpvInputHandle *handle, uint32_t *out_count);

bool fpv_input_update(struct FpvInputHandle *handle, struct FpvInputState *out_state);

bool fpv_input_get_state(const struct FpvInputHandle *handle, struct FpvInputState *out_state);

/**
 * Default rate profile (Betaflight type, RC Rate 1.00, Super Rate 0.70, Expo 0).
 */
bool fpv_rates_default(struct FpvRates *out_rates);

/**
 * Configurator defaults for one rates type (all ~670 deg/s at full stick).
 */
bool fpv_rates_type_default_axis(uint32_t rates_type, struct FpvAxisRates *out_axis);

/**
 * Setpoint in deg/s for axis 0 = roll, 1 = pitch, 2 = yaw at stick -1..1.
 */
float fpv_rates_eval(const struct FpvRates *rates, uint32_t axis, float stick);

/**
 * Configurator "Max Vel [deg/s]" for an axis.
 */
float fpv_rates_max(const struct FpvRates *rates, uint32_t axis);

/**
 * Throttle stick 0..1 -> throttle 0..1 (thr_mid / thr_expo curve + throttle limit).
 */
float fpv_rates_eval_throttle(const struct FpvRates *rates, float stick);

/**
 * Apply the rate settings in a Betaflight CLI `diff` / `dump` (or pasted `set` lines) to
 * `inout_rates`. Returns the number of settings applied (0 = nothing recognised).
 */
uint32_t fpv_rates_import_betaflight_cli(const char *text, struct FpvRates *inout_rates);

/**
 * The rates as Betaflight CLI `set` lines. Caller must `fpv_free_string`.
 */
char *fpv_rates_to_betaflight_cli(const struct FpvRates *rates);

/**
 * Replace the quad's rate profile (takes effect on the next step; motors/PID state kept).
 */
bool fpv_quad_set_rates(struct FpvQuadHandle *handle, const struct FpvRates *rates);

bool fpv_quad_get_rates(const struct FpvQuadHandle *handle, struct FpvRates *out_rates);

/**
 * Number of airframe presets.
 */
uint32_t fpv_quad_preset_count(void);

/**
 * Static, NUL-terminated preset name ("5\" Freestyle 6S", ...). Do not free.
 */
const char *fpv_quad_preset_name(uint32_t preset);

/**
 * Default weight / thrust / camera for a preset.
 */
bool fpv_quad_setup_default(uint32_t preset, struct FpvQuadSetup *out_setup);

bool fpv_quad_setup_stats(const struct FpvQuadSetup *setup, struct FpvQuadStats *out_stats);

/**
 * Swap the airframe (weight, thrust, preset aero/geometry; inertia scales with weight, PID
 * gains are rescaled to keep the reference rate response). Position/attitude/motors kept.
 */
bool fpv_quad_set_config(struct FpvQuadHandle *handle, const struct FpvQuadSetup *setup);

/**
 * Current physics mass (kg) and thrust-to-weight, for checking a set_config round trip.
 */
bool fpv_quad_get_mass_twr(const struct FpvQuadHandle *handle, float *out_mass_kg, float *out_twr);

bool fpv_profile_default(struct FpvProfile *out_profile);

/**
 * Parse quad_profile.toml. Missing keys take defaults. On a parse error `out_profile` is
 * left untouched and false is returned.
 */
bool fpv_profile_from_toml(const char *toml_text, struct FpvProfile *out_profile);

/**
 * Serialize a profile as TOML. Caller must `fpv_free_string`.
 */
char *fpv_profile_to_toml(const struct FpvProfile *profile);

#ifdef __cplusplus
}  // extern "C"
#endif

#endif /* FPV_FFI_H */
