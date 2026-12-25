// vector_code.h - runs the vector versions of math functions from C++, for tests and mathcheck.
#pragma once
#include <cstdint>
#include <string>
#include <vector>

#include "base/cpu.h"
#include "mathlib/mathlib.h"
#include "support/mini_jit.h"

namespace gw::mathlib::check {

// One lane of an argument or result occupies this many bytes at most; argument k starts at byte k * kStride.
inline constexpr uint32_t kMaxLanes = 16, kStride = kMaxLanes * 8;

// Lane l of argument k lies at args + k * kStride + l * (size of the argument's type); results likewise.
using VectorCall = void (*)(const char* args, char* results, uint64_t mask);

struct Variant {
  const FunctionInfo* info;
  uint32_t lanes;            // 0: the scalar callee "__gw_<name>", without a mask
  bool approx = false;
  std::string wrapper_name() const;
};

// Compiles all `variants` with link(..., isa), in one module, for the instructions of `isa`. Empty error() on success.
class VectorCode {
 public:
  VectorCode(std::vector<Variant> variants, Isa isa);
  VectorCall get(const Variant& v);
  const std::string& error() const { return error_; }

 private:
  gwt::MiniJit jit_;
  std::string error_;
};

}  // namespace gw::mathlib::check
