// mathlib.cpp - the table of functions, name resolution, and host-side evaluation.
#include "mathlib/mathlib.h"

#include <cstring>
#include <string>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>

#include "mathlib/device/approx.h"
#include "mathlib/device/device.h"
#include "mathlib/host_paths.h"
#include "mathlib/signature.h"

namespace gw::mathlib {
namespace {

// gwm_<name> for every function, compiled for the host: the same sources as the bitcode library.
#define GWM_EXPORT_AS static
#include "mathlib/functions.def"
#undef GW_MATH

template <class T> T load(const char* p) { T v; std::memcpy(&v, p, sizeof v); return v; }

template <class R, class... A, size_t... I>
void evaluate(R (*fn)(A...), size_t slot, const char* args, void* result, std::index_sequence<I...>) {
  const R r = fn(load<A>(args + I * slot)...);
  // An int32 result of a double function fills the whole element.
  const std::conditional_t<std::is_same_v<R, int32_t>, int64_t, R> filled = r;
  std::memcpy(result, &filled, sizeof r < slot ? slot : sizeof r);
}
template <class T> void evaluate(void (*fn)(T, T*, T*), const char* args, void* result) {
  T r[2];
  fn(load<T>(args), &r[0], &r[1]);
  std::memcpy(result, r, sizeof r);
}

using Evaluator = void (*)(const char* args, void* result);
#define GW_ARITY_F_F 1
#define GW_ARITY_FF_F 2
#define GW_ARITY_FFF_F 3
#define GW_ARITY_FFFF_F 4
#define GW_ARITY_FI_F 2
#define GW_ARITY_IF_F 2
#define GW_ARITY_F_I 1
#define GW_ARITY_FF_I 2
#define GW_ARITY_F_L 1
#define GW_EVALUATE(ty, name, shape) evaluate(&gwm_##name, sizeof(GWM_T_##ty), args, result, std::make_index_sequence<GW_ARITY_##shape>())
#define GW_EVALUATE_F_FF(ty, name) evaluate<GWM_T_##ty>(&gwm_##name, args, result)
#define GW_EVALUATE_F_F(ty, name) GW_EVALUATE(ty, name, F_F)
#define GW_EVALUATE_FF_F(ty, name) GW_EVALUATE(ty, name, FF_F)
#define GW_EVALUATE_FFF_F(ty, name) GW_EVALUATE(ty, name, FFF_F)
#define GW_EVALUATE_FFFF_F(ty, name) GW_EVALUATE(ty, name, FFFF_F)
#define GW_EVALUATE_FI_F(ty, name) GW_EVALUATE(ty, name, FI_F)
#define GW_EVALUATE_IF_F(ty, name) GW_EVALUATE(ty, name, IF_F)
#define GW_EVALUATE_F_I(ty, name) GW_EVALUATE(ty, name, F_I)
#define GW_EVALUATE_FF_I(ty, name) GW_EVALUATE(ty, name, FF_I)
#define GW_EVALUATE_F_L(ty, name) GW_EVALUATE(ty, name, F_L)

constexpr Signature signature_of(std::string_view shape) {  // "FI_F"
  Signature s;
  auto kind = [](char c) { return c == 'I' ? Kind::I32 : c == 'L' ? Kind::I64 : Kind::Real; };
  const size_t split = shape.find('_');
  for (char c : shape.substr(0, split)) s.arg[s.args++] = kind(c);
  s.results = uint8_t(shape.size() - split - 1);
  s.result = kind(shape[split + 1]);
  return s;
}

struct Entry { std::string_view name; Ty ty; Signature signature; Evaluator evaluator; };
constexpr Entry kEntries[] = {
#define GW_MATH(ty, name, shape, bound) {#name, Ty::ty, signature_of(#shape), [](const char* args, void* result) { GW_EVALUATE_##shape(ty, name); }},
#include "mathlib/functions.def"
#undef GW_MATH
};

// Measured by mathcheck.
struct Measured { std::string_view name; double max_ulp; float cycles, monotone_slack, approx_max_ulp; };
constexpr Measured kMeasured[] = {
#define GW_MEASURED(name, max_ulp, cycles, slack, approx) {#name, max_ulp, cycles##f, slack##f, approx##f},
#include "mathlib/error_table.inc"
#undef GW_MEASURED
};

struct Registry {
  std::vector<FunctionInfo> functions;
  std::unordered_map<std::string_view, const FunctionInfo*> by_name;
  Registry() {
    std::unordered_map<std::string_view, const Measured*> measured;
    for (const Measured& m : kMeasured) measured[m.name] = &m;
    functions.reserve(std::size(kEntries));
    for (const Entry& e : kEntries) {
      FunctionInfo f{e.name, e.ty, e.signature.args, e.signature.results, 0, 10};
      if (auto it = measured.find(e.name); it != measured.end()) {
        const Measured& m = *it->second;
        f.max_ulp = m.max_ulp;
        f.cycles_per_lane = m.cycles;
        f.monotone_slack_ulp = m.monotone_slack;
        f.approx_max_ulp = m.approx_max_ulp;
      }
      functions.push_back(f);
      by_name[e.name] = &functions.back();
    }
  }
};
const Registry& registry() {
  static const Registry* r = new Registry;
  return *r;
}

const FunctionInfo* find(std::string_view canonical) {
  const auto& names = registry().by_name;
  const auto it = names.find(canonical);
  return it == names.end() ? nullptr : it->second;
}

// Names that are not <prefix><canonical name>.
constexpr std::pair<std::string_view, std::string_view> kAliases[] = {
    // PTX instructions with an error bound. The library functions are at least as accurate.
    {"gw.approx.sin.f32", "sinf"},     {"gw.approx.cos.f32", "cosf"},   {"gw.approx.lg2.f32", "log2f"}, {"gw.approx.ex2.f32", "exp2f"},
    {"gw.approx.rsqrt.f32", "rsqrtf"}, {"gw.approx.rcp.f32", "rcpf"},   {"gw.approx.sqrt.f32", "sqrtf"}, {"gw.approx.tanh.f32", "tanhf"},
    {"gw.approx.rsqrt.f64", "rsqrt"},  {"gw.approx.rcp.f64", "rcp"},
    // libdevice names of the correctly rounded instructions, and its fast variants
    {"__nv_frcp_rn", "rcpf"},          {"__nv_drcp_rn", "rcp"},         {"__nv_fsqrt_rn", "sqrtf"},     {"__nv_dsqrt_rn", "sqrt"},
    {"__nv_frsqrt_rn", "rsqrtf"},      {"__nv_fast_expf", "expf"},      {"__nv_fast_exp10f", "exp10f"}, {"__nv_fast_logf", "logf"},
    {"__nv_fast_log2f", "log2f"},      {"__nv_fast_log10f", "log10f"},  {"__nv_fast_powf", "powf"},     {"__nv_fast_sinf", "sinf"},
    {"__nv_fast_cosf", "cosf"},        {"__nv_fast_tanf", "tanf"},      {"__nv_fast_sincosf", "sincosf"}};

}  // namespace

std::span<const FunctionInfo> functions() { return registry().functions; }

const FunctionInfo* lookup(std::string_view callee) {
  for (const auto& [alias, name] : kAliases) if (callee == alias) return find(name);
  if (callee.starts_with("__gw_") || callee.starts_with("__nv_")) return find(callee.substr(5));
  return nullptr;
}

bool has_approx_version(const FunctionInfo& f) {
#define GW_SAME_NAME(function) || f.name == #function
  return false GWM_APPROX_LIST(GW_SAME_NAME);
#undef GW_SAME_NAME
}

Signature signature(const FunctionInfo& f) { return kEntries[&f - registry().functions.data()].signature; }

std::span<const Symbol> symbols() { return host_loops(); }

bool eval(const FunctionInfo& f, const void* args, void* result) {
  const FunctionInfo* known = find(f.name);
  if (!known) return false;
  kEntries[known - registry().functions.data()].evaluator(static_cast<const char*>(args), result);
  return true;
}

}  // namespace gw::mathlib
