// combine.h - accumulation operators on the bits of 32-bit cells. Private to lift.
#pragma once
#include <bit>
#include <cmath>
#include <cstdint>

#include "lift/patterns.h"

namespace gw::lift {

// Order-independent operators: associative and commutative on the bits (minima and maxima up to the payload of a NaN, float Add up to rounding).
constexpr bool is_associative(StepOp op) {
  switch (op) {
    case StepOp::Add: case StepOp::FMin: case StepOp::FMax: case StepOp::IAdd: case StepOp::IMin: case StepOp::IMax: case StepOp::UMin: case StepOp::UMax:
    case StepOp::IAnd: case StepOp::IOr: case StepOp::IXor: return true;
    default: return false;
  }
}
// combine(neutral, x) == x, except that a NaN may come out as another NaN.
constexpr uint32_t neutral(StepOp op) {
  switch (op) {
    case StepOp::Add: return 0x80000000u;           // -0: the only float that changes nothing, not even -0
    case StepOp::FMin: case StepOp::FMax: return 0x7fc00000u;
    case StepOp::IMin: return 0x7fffffffu;
    case StepOp::IMax: return 0x80000000u;
    case StepOp::UMin: case StepOp::IAnd: return ~0u;
    default: return 0;
  }
}
template <StepOp op>
inline uint32_t combine(uint32_t a, uint32_t b) {
  if constexpr (op == StepOp::IAdd) return a + b;
  else if constexpr (op == StepOp::IMin) return int32_t(a) < int32_t(b) ? a : b;
  else if constexpr (op == StepOp::IMax) return int32_t(a) > int32_t(b) ? a : b;
  else if constexpr (op == StepOp::UMin) return a < b ? a : b;
  else if constexpr (op == StepOp::UMax) return a > b ? a : b;
  else if constexpr (op == StepOp::IAnd) return a & b;
  else if constexpr (op == StepOp::IOr) return a | b;
  else if constexpr (op == StepOp::IXor) return a ^ b;
  else {
    const float x = std::bit_cast<float>(a), y = std::bit_cast<float>(b);
    if constexpr (op == StepOp::Add) return std::bit_cast<uint32_t>(x + y);
    else {  // PTX minimum and maximum: a NaN loses, and -0 < +0
      const bool first = op == StepOp::FMin ? x < y : x > y;
      const uint32_t tie = op == StepOp::FMin ? a | b : a & b;
      return x == y ? tie : first || y != y ? a : b;
    }
  }
}
// Calls f.template operator()<op>() for an associative operator.
template <class F>
decltype(auto) with_op(StepOp op, F&& f) {
  switch (op) {
    case StepOp::Add: return f.template operator()<StepOp::Add>();
    case StepOp::FMin: return f.template operator()<StepOp::FMin>();
    case StepOp::FMax: return f.template operator()<StepOp::FMax>();
    case StepOp::IAdd: return f.template operator()<StepOp::IAdd>();
    case StepOp::IMin: return f.template operator()<StepOp::IMin>();
    case StepOp::IMax: return f.template operator()<StepOp::IMax>();
    case StepOp::UMin: return f.template operator()<StepOp::UMin>();
    case StepOp::UMax: return f.template operator()<StepOp::UMax>();
    case StepOp::IAnd: return f.template operator()<StepOp::IAnd>();
    case StepOp::IOr: return f.template operator()<StepOp::IOr>();
    default: return f.template operator()<StepOp::IXor>();
  }
}

}  // namespace gw::lift
