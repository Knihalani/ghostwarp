// mathcheck - measures the functions of mathlib and writes error_table.inc.
//
//   mathcheck [--table FILE] [--samples N] [--quick] [NAME...]     default: all functions, 2^20 samples where a sweep is not possible
//
// Unary float functions are swept over all 2^32 arguments, running the code that link() produces for 16 lanes. The reference is the double version of the same
// function, also from this library, which is accurate to a few ulp of double, 1e-8 ulp of float; that version is itself compared with long double references
// (reference.h) at random points and at the floats around special values. All other functions are compared with long double references at random points.
// With --quick a sweep visits one argument in 241. With --table the lines of the measured functions are replaced in FILE and the others are kept.
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <sstream>
#include <string>
#include <vector>

#include "mathlib/check/domains.h"
#include "mathlib/check/inputs.h"
#include "mathlib/check/reference.h"
#include "mathlib/check/vector_code.h"
#include "mathlib/signature.h"

using namespace gw;
using namespace gw::mathlib;
using namespace gw::mathlib::check;

namespace {

struct Result {
  double max_ulp = 0, worst_at = 0;
  bool exhaustive = false;
  double cycles = 0;
  double monotone_slack = -1;
  double approx_max_ulp = 0;
  double max_absolute = 0;  // where relative_bound_applies() is false
};

double bound_of(std::string_view name) {
  static const std::map<std::string_view, double> bounds = {
#define GW_MATH(ty, name, shape, bound) {#name, bound},
#include "mathlib/functions.def"
#undef GW_MATH
  };
  return bounds.at(name) == 0 ? 0.5 : bounds.at(name);
}

const FunctionInfo* double_version(const FunctionInfo& f) {
  if (f.ty != Ty::F32) return nullptr;
  return lookup("__gw_" + std::string(f.name.substr(0, f.name.size() - 1)));
}

// Interim functions without vector code are too slow for a sweep.
bool is_fast(const FunctionInfo& f, Isa isa) {
  const Variant v{&f, 16u * 4 / uint32_t(size_of(f.ty))};
  VectorCode code({v}, isa);
  VectorCall call = code.get(v);
  alignas(64) char args[4 * kStride], results[2 * kStride];
  for (size_t i = 0; i < sizeof args / 8; i++) reinterpret_cast<double*>(args)[i] = f.ty == Ty::F64 ? 0.3 : 0.3 + 1e-8;
  const uint64_t start = tsc();
  for (int i = 0; i < 1000; i++) call(args, results, 0xffff);
  return tsc() - start < 1000 * 400;
}

// ---- the sweep ------------------------------------------------------------------------------------------------------------------------------------------------------

#pragma clang diagnostic ignored "-Wpsabi"  // 64-byte vectors are passed between functions of this file only

// Sixteen lanes as two vectors of doubles; most of the time of a sweep is spent here, so nothing is computed lane by lane.
using Doubles = double __attribute__((vector_size(64)));
using Longs = int64_t __attribute__((vector_size(64)));
using HalfFloats = float __attribute__((vector_size(32)));

template <class V> V load(const void* p) { V v; std::memcpy(&v, p, sizeof v); return v; }
template <class V> bool any(V mask) {
  const auto halves = (Longs)mask;
  int64_t r = 0;
  for (int i = 0; i < 8; i++) r |= halves[i];
  return r != 0;
}

struct Sweep {
  VectorCall f, reference;
  std::string_view name;
  int results;
  int direction;
  Result out;
  float extreme = -INFINITY;  // the largest direction * f so far

  // Error in ulp of float; right only for finite numbers.
  static Doubles ulp_errors(Doubles y, Doubles exact) {
    const Longs exponent = ((Longs)exact >> 52 & 2047) - 1023 - 23, lowest = exponent * 0 - 149;
    const Longs unit = exponent > lowest ? exponent : lowest;
    return magnitude(y - exact) * (Doubles)((1023 - unit) << 52);
  }
  // y is the float nearest to `exact`, or both are NaN. This settles the long stretches of infinite, zero and undefined results.
  static Longs is_rounded(Doubles exact, HalfFloats y) {
    using HalfInts = int32_t __attribute__((vector_size(32)));
    const HalfFloats nearest = __builtin_convertvector(exact, HalfFloats);
    return __builtin_convertvector(((HalfInts)nearest == (HalfInts)y) | ((nearest != nearest) & (y != y)), Longs);
  }
  static Doubles magnitude(Doubles x) { return (Doubles)((Longs)x & INT64_MAX); }

  void block(uint32_t first_bits) {
    using Bits = uint32_t __attribute__((vector_size(64)));
    const Bits bits = first_bits + Bits{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
    alignas(64) float x[16];
    alignas(64) char y[2 * kStride], d[2][2 * kStride];
    alignas(64) double wide[2][8];
    std::memcpy(x, &bits, 64);
    for (int h = 0; h < 2; h++) {
      const Doubles w = __builtin_convertvector(load<HalfFloats>(x + 8 * h), Doubles);
      std::memcpy(wide[h], &w, 64);
      reference(reinterpret_cast<char*>(wide[h]), d[h], 0xff);
    }
    f(reinterpret_cast<char*>(x), y, 0xffff);
    for (int r = 0; r < results; r++) {
      const float* got = reinterpret_cast<float*>(y + r * kStride);
      for (int h = 0; h < 2; h++) {
        const Doubles exact = load<Doubles>(d[h] + r * kStride), computed = __builtin_convertvector(load<HalfFloats>(got + 8 * h), Doubles);
        const Longs ordinary = (magnitude(exact) < 0x1.fffffep127) & (magnitude(computed) <= 0x1.fffffep127);
        const Longs suspicious = (ulp_errors(computed, exact) > out.max_ulp) | ~ordinary;
        if (any(suspicious & ~is_rounded(exact, load<HalfFloats>(got + 8 * h)))) careful(x + 8 * h, got + 8 * h, d[h] + r * kStride);
      }
    }
    if (direction) track_monotony(reinterpret_cast<float*>(y), first_bits >> 31);
  }

  void careful(const float* x, const float* got, const void* exact_values) {
    double exact[8];
    std::memcpy(exact, exact_values, 64);
    for (int i = 0; i < 8; i++) {
      const double error = ulp_error(Ty::F32, got[i], exact[i]);
      if (!(error > out.max_ulp)) continue;
      if (relative_bound_applies(name, x[i])) {
        out.max_ulp = error;
        out.worst_at = x[i];
      } else {
        out.max_absolute = std::max(out.max_absolute, std::fabs(got[i] - exact[i]));
      }
    }
  }

  void track_monotony(const float* y, bool descending_arguments) {
    float v[17];
    v[0] = extreme;
    for (int i = 0; i < 16; i++) v[i + 1] = y[descending_arguments ? 15 - i : i] * float(direction);
    bool rising = true;
    for (int i = 0; i < 16; i++) rising &= v[i + 1] >= v[i];
    if (rising) { extreme = v[16]; return; }
    for (int i = 1; i <= 16; i++) {
      if (v[i] >= extreme) {
        extreme = v[i];
      } else if (v[i] < extreme) {  // not for NaN
        const double ulp = std::ldexp(1.0, std::max(std::ilogb(v[i]) - 23, -149));
        out.monotone_slack = std::max(out.monotone_slack, (double(extreme) - v[i]) / ulp);
      }
    }
  }
};

// All arguments, or every stride-th block of sixteen.
Result sweep(const FunctionInfo& f, const FunctionInfo& reference, bool approx, uint32_t stride, Isa isa) {
  const Variant vf{&f, 16, approx}, vr{&reference, 8};
  VectorCode code({vf, vr}, isa);
  if (!code.error().empty()) { fprintf(stderr, "%s\n", code.error().c_str()); std::exit(1); }
  Sweep s{code.get(vf), code.get(vr), f.name, f.results, approx || stride > 1 ? 0 : direction(f.name), {}};
  s.out.exhaustive = stride == 1;
  if (s.direction) s.out.monotone_slack = 0;
  // In ascending order of x: negative numbers from -inf, then positive ones. NaN last.
  const uint32_t step = 16 * stride;
  for (uint32_t b = 0xff800000u; b >= 0x80000000u; b -= step) s.block(b);
  for (uint32_t b = 0; b <= 0x7f800000u; b += step) s.block(b);
  return s.out;
}

// ---- samples ----------------------------------------------------------------------------------------------------------------------------------------------------------

template <class T> void sample_type(const FunctionInfo& f, int samples, Result* out) {
  const Signature s = signature(f);
  Values<T> values(12345);
  for (int n = 0; n < samples; n++) {
    char args[4 * 8] = {};
    long double wide[4] = {};
    for (int k = 0; k < s.args; k++) {
      if (s.arg[k] == Kind::I32) {
        const int32_t i = values.next_int(f.name);
        std::memcpy(args + k * sizeof(T), &i, 4);
        wide[k] = i;
      } else {
        const T x = values.next();
        std::memcpy(args + k * sizeof(T), &x, sizeof x);
        wide[k] = x;
      }
    }
    char result[16] = {};
    eval(f, args, result);
    for (int r = 0; r < s.results; r++) {
      const long double exact = reference(f, wide, r);
      double got, error;
      if (s.result == Kind::Real) {
        T y;
        std::memcpy(&y, result + r * sizeof(T), sizeof y);
        got = y;
        error = ulp_error(f.ty, got, exact);
      } else if (s.result == Kind::I32) {
        int32_t i;
        std::memcpy(&i, result, 4);
        error = std::fabs(double(i - exact));
      } else {
        int64_t i;
        std::memcpy(&i, result, 8);
        error = std::fabs(double(i - exact));
      }
      if (!relative_bound_applies(f.name, double(wide[s.args - 1]))) {
        if (error > bound_of(f.name) && error < 1e29) out->max_absolute = std::max(out->max_absolute, std::fabs(double(got - exact)));
      } else if (error > out->max_ulp) {
        out->max_ulp = error;
        out->worst_at = double(wide[0]);
      }
    }
  }
}

// ---- speed ---------------------------------------------------------------------------------------------------------------------------------------------------------------

template <class T> double measure_cycles(const FunctionInfo& f, Isa isa) {
  const uint32_t lanes = uint32_t(64 / sizeof(T));
  const Variant v{&f, lanes};
  VectorCode code({v}, isa);
  VectorCall call = code.get(v);
  const Signature s = signature(f);
  constexpr int kBlocks = 64;
  std::vector<char> args(kBlocks * 4 * kStride);
  std::mt19937_64 rng(1);
  for (int b = 0; b < kBlocks; b++) {
    for (int k = 0; k < s.args; k++) {
      for (uint32_t l = 0; l < lanes; l++) {
        char* p = args.data() + b * 4 * kStride + k * kStride;
        const T x = T(std::uniform_real_distribution<double>(0.1, 0.9)(rng));  // ordinary arguments of every function
        const int32_t i = int32_t(rng() % 5) + 1;
        if (s.arg[k] == Kind::I32) std::memcpy(p + l * 4, &i, 4);
        else std::memcpy(p + l * sizeof(T), &x, sizeof x);
      }
    }
  }
  alignas(64) char results[2 * kStride];
  uint64_t best = ~uint64_t(0);
  for (int repeat = 0; repeat < 200; repeat++) {
    const uint64_t start = tsc();
    for (int b = 0; b < kBlocks; b++) call(args.data() + b * 4 * kStride, results, 0xffff);
    best = std::min(best, tsc() - start);
  }
  return double(best) / (kBlocks * lanes);
}

// ---- the table -----------------------------------------------------------------------------------------------------------------------------------------------------------

std::string number(double v) {  // rounded up in the third decimal; valid with the suffix f
  char text[40];
  snprintf(text, sizeof text, "%.3f", v <= 0 ? v : std::ceil(v * 1000 - 1e-6) / 1000);
  return text;
}

// What the table promises. A sample misses the worst arguments: a quarter is added, unless that exceeds the documented bound.
double promised(double error, bool exhaustive, double documented) {
  if (exhaustive || error <= 0.5) return error;
  return std::max(error, std::min(error * 1.25, documented));
}

void write_table(const std::string& path, const std::map<std::string, Result>& results) {
  std::map<std::string, std::string> lines;
  std::ifstream in(path);
  for (std::string line; std::getline(in, line);) {
    const size_t open = line.find("GW_MEASURED("), comma = line.find(',');
    if (open == 0 && comma != std::string::npos) lines[line.substr(12, comma - 12)] = line;
  }
  for (const auto& [name, r] : results) {
    lines[name] = "GW_MEASURED(" + name + ", " + number(promised(r.max_ulp, r.exhaustive, bound_of(name))) + ", " + number(r.cycles) + ", " + number(r.monotone_slack) + ", " + number(promised(r.approx_max_ulp, r.exhaustive, INFINITY)) + ")" +
                  (r.exhaustive ? "  // all arguments" : "");
  }
  std::ofstream out(path, std::ios::trunc);
  out << "// Generated by mathcheck --table. Do not edit.\n"
         "// GW_MEASURED(name, max_ulp, cycles_per_lane, monotone_slack_ulp, approx_max_ulp). \"all arguments\": swept, otherwise the maximum over random samples and a quarter of it.\n";
  for (const FunctionInfo& f : functions())
    if (auto it = lines.find(std::string(f.name)); it != lines.end()) out << it->second << "\n";
}

}  // namespace

int main(int argc, char** argv) {
  std::string table;
  int samples = 1 << 20;
  bool quick = false;
  std::vector<std::string> names;
  for (int i = 1; i < argc; i++) {
    const std::string a = argv[i];
    if (a == "--table" && i + 1 < argc) table = argv[++i];
    else if (a == "--samples" && i + 1 < argc) samples = std::atoi(argv[++i]);
    else if (a == "--quick") quick = true;
    else names.push_back(a);
  }
  const Isa isa = gw::isa();
  std::map<std::string, Result> results;
  int over = 0;
  for (const FunctionInfo& f : functions()) {
    if (!names.empty() && std::find(names.begin(), names.end(), f.name) == names.end()) continue;
    const FunctionInfo* wide = f.args == 1 && signature(f).result == Kind::Real ? double_version(f) : nullptr;
    Result r;
    const uint32_t stride = quick ? 241 : 1;
    if (wide && is_fast(f, isa) && is_fast(*wide, isa)) r = sweep(f, *wide, false, stride, isa);
    if (has_approx_version(f)) r.approx_max_ulp = sweep(f, *wide, true, stride, isa).max_ulp;
    if (has_reference(f)) {
      if (f.ty == Ty::F32) sample_type<float>(f, samples, &r);
      else sample_type<double>(f, samples, &r);
    }
    r.cycles = f.ty == Ty::F32 ? measure_cycles<float>(f, isa) : measure_cycles<double>(f, isa);
    const double bound = bound_of(f.name);
    const bool bad = r.max_ulp > bound || r.max_absolute > absolute_bound(f.name);
    over += bad;
    printf("%-16s %s max %9.4g ulp at %-22a bound %4.1f  %7.2f cycles  slack %6.3g  absolute %.3g  approx %.3g%s%s\n", std::string(f.name).c_str(),
           r.exhaustive ? "swept  " : "sampled", r.max_ulp, r.worst_at, bound, r.cycles, r.monotone_slack, r.max_absolute, r.approx_max_ulp, has_reference(f) ? "" : "  NO REFERENCE",
           bad ? "  OVER THE BOUND" : "");
    fflush(stdout);
    results[std::string(f.name)] = r;
  }
  if (!table.empty()) write_table(table, results);
  return over != 0;
}
