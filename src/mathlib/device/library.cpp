// library.cpp - the bitcode library: compiled once at build time, embedded into the engine, widened by link(). See ops.h.
#include "mathlib/device/approx.h"
#include "mathlib/device/device.h"

#define GWM_EXPORT_AS extern "C"
#include "mathlib/functions.def"

#define GWM_EXPORT_APPROX(name) extern "C" float gwm_approx_##name(float x) { return gwm::approx::name(x); }
GWM_APPROX_LIST(GWM_EXPORT_APPROX)

// The definitions of the gwop_* functions for instruction sets without an instruction for them.
#define GWM_OP2(name, ty, T) extern "C" T gwgeneric_##name##_##ty(T a, T b) { return gwm::generic::name(a, b); }
#define GWM_OP1(name, ty, T) extern "C" T gwgeneric_##name##_##ty(T a) { return gwm::generic::name(a); }
#define GWM_OP1B(name, ty, T) extern "C" bool gwgeneric_##name##_##ty(T a) { return gwm::generic::name(a); }
GWM_FOR_EACH_OP(GWM_OP2, GWM_OP1, GWM_OP1B)
