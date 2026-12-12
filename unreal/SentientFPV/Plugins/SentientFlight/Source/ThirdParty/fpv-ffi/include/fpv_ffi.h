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
 * Max axes / buttons in an FpvRadioSnapshot.
 */
#define FPV_RADIO_MAX_AXES 16

#define FPV_RADIO_MAX_BUTTONS 32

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

/**
 * One AUX mode. kind: 0 = off, 1 = channel (axis, 1-based index), 2 = button (1-based index).
 * Active while the channel (-1..1 -> 1000..2000 us) or button (1000 / 2000 us) is within [min_us, max_us].
 */
typedef struct FpvAuxSwitch {
  uint32_t kind;
  uint32_t index;
  float min_us;
  float max_us;
} FpvAuxSwitch;

typedef struct FpvRadioConfig {
  float arm_throttle_max_us;
  struct FpvAuxSwitch arm;
  struct FpvAuxSwitch reset;
  struct FpvAuxSwitch map_next;
  struct FpvAuxSwitch map_prev;
} FpvRadioConfig;

/**
 * Live view of the active device. Axes by 0-based index (CH1 = 0) in microseconds (unseen axes read
 * 1500); buttons as a bit mask (bit 0 = BTN1). arm_block: 0 = none, 1 = throttle too high,
 * 2 = arm switch must be cycled low first. sticks = the mapped throttle (0..1), roll, pitch, yaw.
 */
typedef struct FpvRadioSnapshot {
  uint32_t device_kind;
  uint32_t axis_count;
  uint32_t axis_seen_mask;
  float axis_us[16];
  uint32_t button_count;
  uint32_t buttons_mask;
  uint32_t buttons_seen_mask;
  float throttle_us;
  bool arm_switch_on;
  uint32_t arm_block;
  bool reset_active;
  bool map_next_active;
  bool map_prev_active;
  float sticks[4];
} FpvRadioSnapshot;

/**
 * Radio stick mapping of the active profile (profile axis index, inversion, deadband), in the order
 * throttle, roll, pitch, yaw. Read-only: shown in SETTINGS > CONTROLS.
 */
typedef struct FpvStickMap {
  uint32_t axis[4];
  bool inverted[4];
  float deadband[4];
} FpvStickMap;

/**
 * Gamepad mapping (Config/gamepad.toml) as plain numbers. throttle_mode: 0 = stick, 1 = triggers.
 */
typedef struct FpvGamepadConfig {
  uint32_t throttle_mode;
  uint32_t stick_mode;
  float deadzone;
  float trigger_deadzone;
  float throttle_stick_cross_deadzone;
  bool invert_throttle;
  bool invert_roll;
  bool invert_pitch;
  bool invert_yaw;
} FpvGamepadConfig;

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
#endif // __cplusplus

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
 * Defaults: arm = CH5 1700..2100, reset = CH6 1700..2100, throttle guard 1050 us.
 */
bool fpv_radio_config_default(struct FpvRadioConfig *out);

bool fpv_input_get_radio_config(const struct FpvInputHandle *handle, struct FpvRadioConfig *out);

bool fpv_input_set_radio_config(struct FpvInputHandle *handle, const struct FpvRadioConfig *cfg);

/**
 * Load Config/radio.toml text (see that file). Missing keys use defaults; false if invalid.
 */
bool fpv_input_load_radio_config_toml(struct FpvInputHandle *handle, const char *toml_text);

/**
 * Current radio config as TOML (caller frees with fpv_free_string).
 */
char *fpv_input_radio_config_to_toml(const struct FpvInputHandle *handle);

bool fpv_input_radio_snapshot(const struct FpvInputHandle *handle, struct FpvRadioSnapshot *out);

/**
 * Tell the arm switch logic the game's real armed state (call every frame).
 */
void fpv_input_notify_armed(struct FpvInputHandle *handle, bool armed);

/**
 * Menu open: observe only (no arm / reset / map events, arm state machine frozen).
 */
void fpv_input_set_ui_mode(struct FpvInputHandle *handle, bool ui);

/**
 * Name of the device currently driving the sticks, or null. Caller frees with fpv_free_string.
 */
char *fpv_input_active_device_name(const struct FpvInputHandle *handle);

/**
 * What the active radio's USB HID report declares ("WGI HID 0483:5710: 8 axes / 24 buttons / 0 hats"),
 * or null. Caller frees with fpv_free_string.
 */
char *fpv_input_hid_summary(const struct FpvInputHandle *handle);

bool fpv_input_get_stick_map(const struct FpvInputHandle *handle, struct FpvStickMap *out);

bool fpv_input_get_gamepad_config(const struct FpvInputHandle *handle,
                                  struct FpvGamepadConfig *out);

bool fpv_input_set_gamepad_config(struct FpvInputHandle *handle,
                                  const struct FpvGamepadConfig *cfg);

/**
 * Current gamepad mapping as TOML (caller frees with fpv_free_string).
 */
char *fpv_input_gamepad_config_to_toml(const struct FpvInputHandle *handle);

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
} // extern "C"
#endif // __cplusplus

#endif /* FPV_FFI_H */
