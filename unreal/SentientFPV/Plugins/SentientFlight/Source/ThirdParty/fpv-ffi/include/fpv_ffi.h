#ifndef FPV_FFI_H
#define FPV_FFI_H

#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>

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

#ifdef __cplusplus
}  // extern "C"
#endif

#endif /* FPV_FFI_H */
