#include "ptx/math_names.h"

namespace gw::ptx {

std::optional<MathSignature> math_signature(std::string_view name, unsigned args, bool has_result) {
  if (!name.starts_with("__gw_") && !name.starts_with("__nv_")) return std::nullopt;
  name.remove_prefix(5);
  // A trailing f means float, except in the names of three double functions.
  const bool is_f32 = name.ends_with('f') && name != "erf" && name != "normcdf";
  if (is_f32) name.remove_suffix(1);
  const Type t = is_f32 ? Type::F32 : Type::F64;

  MathSignature s;
  s.result = t;
  if (!has_result) {
    if (!name.starts_with("sincos") || args != 3) return std::nullopt;
    s.args = {t};
    s.has_pair = true;
    return s;
  }
  if (name == "ldexp" || name == "scalbn" || name == "powi") s.args = {t, Type::S32};
  else if (name == "jn" || name == "yn") s.args = {Type::S32, t};
  else if (name == "frexp_exp" || name == "ilogb") s.args = {t}, s.result = Type::S32;
  else if (name == "llround" || name == "llrint") s.args = {t}, s.result = Type::S64;
  else if (name == "remquo_quo") s.args = {t, t}, s.result = Type::S32;
  else s.args.assign(args, t);
  if (s.args.size() != args) return std::nullopt;
  return s;
}

}  // namespace gw::ptx
