// math_names.h - the signature of a math function follows from its name. Private to src/ptx and src/interp.
//
// PTX declares the parameters of external functions as .b32 and .b64, which does not say whether they are numbers or integers.
#pragma once
#include <optional>
#include <string_view>
#include <vector>

#include "ptx/types.h"

namespace gw::ptx {

struct MathSignature {
  std::vector<Type> args;            // by value
  Type result = Type::F32;
  bool has_pair = false;             // {result, result}, stored through two more pointer arguments (sincos)
};

// name: "__gw_expf", "__nv_exp", ...; args and has_result as declared. Nothing if the declaration does not fit any math function.
std::optional<MathSignature> math_signature(std::string_view name, unsigned args, bool has_result);

}  // namespace gw::ptx
