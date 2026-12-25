// device.h - all functions of the library, in namespace gwm.
#pragma once
#include "mathlib/device/exact.h"
#include "mathlib/device/exp_log_f32.h"
#include "mathlib/device/exp_log_f64.h"
#include "mathlib/device/hyperbolic_f32.h"
#include "mathlib/device/interim.h"
#include "mathlib/device/inverse_trig_f32.h"
#include "mathlib/device/roots_f32.h"
#include "mathlib/device/roots_f64.h"
#include "mathlib/device/tail_f32.h"
#include "mathlib/device/tail_f64.h"
#include "mathlib/device/trig_f32.h"
#include "mathlib/device/trig_f64.h"

// One plain function per entry of functions.def: gwm_<name>. The bitcode library consists of these; the engine takes their addresses for eval().
#define GWM_T_F32 float
#define GWM_T_F64 double
#define GWM_EXPORT_F_F(T, name) GWM_EXPORT_AS T gwm_##name(T a) { return gwm::name(a); }
#define GWM_EXPORT_FF_F(T, name) GWM_EXPORT_AS T gwm_##name(T a, T b) { return gwm::name(a, b); }
#define GWM_EXPORT_FFF_F(T, name) GWM_EXPORT_AS T gwm_##name(T a, T b, T c) { return gwm::name(a, b, c); }
#define GWM_EXPORT_FFFF_F(T, name) GWM_EXPORT_AS T gwm_##name(T a, T b, T c, T d) { return gwm::name(a, b, c, d); }
#define GWM_EXPORT_FI_F(T, name) GWM_EXPORT_AS T gwm_##name(T a, int32_t b) { return gwm::name(a, b); }
#define GWM_EXPORT_IF_F(T, name) GWM_EXPORT_AS T gwm_##name(int32_t a, T b) { return gwm::name(a, b); }
#define GWM_EXPORT_F_I(T, name) GWM_EXPORT_AS int32_t gwm_##name(T a) { return gwm::name(a); }
#define GWM_EXPORT_FF_I(T, name) GWM_EXPORT_AS int32_t gwm_##name(T a, T b) { return gwm::name(a, b); }
#define GWM_EXPORT_F_L(T, name) GWM_EXPORT_AS int64_t gwm_##name(T a) { return gwm::name(a); }
#define GWM_EXPORT_F_FF(T, name) GWM_EXPORT_AS void gwm_##name(T a, T* r0, T* r1) { gwm::name(a, r0, r1); }
#define GW_MATH(ty, name, shape, bound) GWM_EXPORT_##shape(GWM_T_##ty, name)
