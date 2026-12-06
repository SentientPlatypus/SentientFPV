#ifndef FPV_FFI_H
#define FPV_FFI_H

#pragma once

#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdbool.h>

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

bool fpv_quad_get_state(const struct FpvQuadHandle *handle, struct FpvState *out_state);

bool fpv_quad_get_motor_outputs(const struct FpvQuadHandle *handle, float *out_motors);

const char *fpv_get_version(void);

void fpv_free_string(char *s);

#endif /* FPV_FFI_H */
