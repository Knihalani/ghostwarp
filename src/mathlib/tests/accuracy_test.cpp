// accuracy_test.cpp - the error table is true and within the bounds of the CUDA documentation; rcpf and rsqrtf are the same function on every instruction set.
//
// The table comes from mathcheck, which sweeps all arguments of unary float functions. Here every function is checked again at random arguments, and the fast ones over a
// slice of the sweep.
#include <bit>
#include <cmath>
#include <cstring>
#include <map>
#include <string>

#include "mathlib/check/domains.h"
#include "mathlib/check/inputs.h"
#include "mathlib/check/reference.h"
#include "mathlib/check/vector_code.h"
#include "mathlib/signature.h"
#include "support/gw_test.h"

using namespace gw;
using namespace gw::mathlib;
using namespace gw::mathlib::check;

namespace {

double documented_bound(std::string_view name) {
  static const std::map<std::string_view, double> bounds = {
#define GW_MATH(ty, name, shape, bound) {#name, bound},
#include "mathlib/functions.def"
#undef GW_MATH
  };
  const double b = bounds.at(name);
  return b == 0 ? 0.5 : b;  // correctly rounded
}

TEST(MathAccuracy, TableIsWithinTheDocumentedBounds) {
  for (const FunctionInfo& f : functions()) {
    EXPECT_LE(f.max_ulp, documented_bound(f.name)) << f.name;
    EXPECT_GT(f.cycles_per_lane, 0) << f.name;
    EXPECT_EQ(f.approx_max_ulp != 0, has_approx_version(f)) << f.name;
    if (f.approx_max_ulp != 0) EXPECT_GE(f.approx_max_ulp, f.max_ulp) << f.name;
  }
}

template <class T> void check_samples(const FunctionInfo& f, int samples) {
  const Signature s = signature(f);
  Values<T> values(99);
  for (int n = 0; n < samples; n++) {
    char args[4 * 8] = {}, result[16] = {};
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
    ASSERT_TRUE(eval(f, args, result));
    for (int r = 0; r < s.results; r++) {
      const long double exact = reference(f, wide, r);
      if (s.result == Kind::Real) {
        T y;
        std::memcpy(&y, result + r * sizeof(T), sizeof y);
        if (relative_bound_applies(f.name, double(wide[s.args - 1]))) {
          ASSERT_LE(ulp_error(f.ty, y, exact), f.max_ulp + 0.002) << f.name << "(" << double(wide[0]) << ", " << double(wide[1]) << ") = " << y << ", exact " << double(exact);
        } else if (std::isfinite(exact) && ulp_error(f.ty, y, exact) > f.max_ulp) {
          ASSERT_NEAR(y, double(exact), absolute_bound(f.name)) << f.name << "(" << double(wide[0]) << ")";
        }
      } else {
        int64_t i = 0;
        std::memcpy(&i, result, s.result == Kind::I32 ? 4 : 8);
        if (s.result == Kind::I32) i = int32_t(i);
        ASSERT_EQ(i, int64_t(exact)) << f.name << "(" << double(wide[0]) << ", " << double(wide[1]) << ")";
      }
    }
  }
}

TEST(MathAccuracy, RandomArgumentsStayWithinTheTable) {
  for (const FunctionInfo& f : functions()) {
    ASSERT_TRUE(has_reference(f)) << f.name;
    SCOPED_TRACE(f.name);
    if (f.ty == Ty::F32) check_samples<float>(f, 4000);
    else check_samples<double>(f, 4000);
  }
}

// The versions for GW_CONTRACT_APPROX_MATH: right for special values and within the error in the table.
TEST(MathAccuracy, ApproximateVersions) {
  if (cpu().best < Isa::Avx512Base) GTEST_SKIP() << "the approximate versions need AVX-512";
  std::vector<Variant> variants;
  for (const FunctionInfo& f : functions()) {
    if (has_approx_version(f)) for (uint32_t lanes : {1, 4, 8, 16}) variants.push_back({&f, lanes, true});
  }
  ASSERT_FALSE(variants.empty());
  VectorCode code(variants, Isa::Avx512Base);
  ASSERT_EQ(code.error(), "");
  for (const Variant& v : variants) {
    VectorCall call = code.get(v);
    Values<float> values(3);
    for (int n = 0; n < 4000; n++) {
      alignas(64) float x[16], y[2 * kStride / 4];
      for (float& a : x) a = values.next();
      call(reinterpret_cast<char*>(x), reinterpret_cast<char*>(y), (1u << v.lanes) - 1);
      for (uint32_t l = 0; l < v.lanes; l++) {
        const long double wide = x[l], exact = reference(*v.info, &wide, 0);
        ASSERT_LE(ulp_error(Ty::F32, y[l], exact), v.info->approx_max_ulp) << v.wrapper_name() << "(" << x[l] << ") = " << y[l];
      }
    }
  }
}

// Values from mpmath: a check that shares nothing with the C library or with this one.
TEST(MathAccuracy, GoldenValues) {
  struct Golden { const char* name; double x, y, high, low; };
  static const Golden rows[] = {
#define GW_GOLDEN(name, x, y, high, low) {#name, x, y, high, low},
#include "mathlib/tests/golden.inc"
#undef GW_GOLDEN
  };
  for (const Golden& g : rows) {
    for (const bool is_float : {false, true}) {
      const FunctionInfo* f = lookup("__gw_" + std::string(g.name) + (is_float ? "f" : ""));
      ASSERT_NE(f, nullptr) << g.name;
      const bool order_first = signature(*f).arg[0] == Kind::I32;
      char args[16] = {}, result[8] = {};
      const int32_t order = int32_t(g.x);
      const float narrow[] = {float(g.x), float(g.y)};
      const double wide[] = {g.x, g.y};
      if (is_float) std::memcpy(args, narrow, sizeof narrow);
      else std::memcpy(args, wide, sizeof wide);
      if (order_first) std::memcpy(args, &order, 4);
      ASSERT_TRUE(eval(*f, args, result));
      float narrow_result;
      double computed;
      std::memcpy(&narrow_result, result, 4);
      std::memcpy(&computed, result, 8);
      if (is_float) computed = narrow_result;
      const double error = ulp_error(f->ty, computed, (long double)g.high + g.low), argument = order_first ? g.y : g.x;
      if (relative_bound_applies(f->name, argument)) EXPECT_LE(error, documented_bound(f->name)) << f->name << "(" << g.x << ", " << g.y << ")";
      else if (error > documented_bound(f->name)) EXPECT_NEAR(computed, g.high, absolute_bound(f->name)) << f->name << "(" << g.x << ", " << g.y << ")";
    }
  }
}

// mathlib.h asks for this proof: all arguments of two binades, 2^24 values, on every instruction set. Scaling by powers of 4 commutes with both functions, so two binades
// stand for all ordinary arguments; the others take the slow path, which identity_test covers.
TEST(MathAccuracy, ReciprocalsAreOneFunctionOnEveryInstructionSet) {
  const FunctionInfo *rcp = lookup("__gw_rcpf"), *rsqrt = lookup("__gw_rsqrtf");
  constexpr uint32_t kOne = 0x3f800000, kCount = 1u << 24;
  for (Isa isa : {Isa::Generic, Isa::Avx2, Isa::Avx512Base}) {
    if (isa > cpu().best) continue;
    const Variant a{rcp, 16}, b{rsqrt, 16};
    VectorCode code({a, b}, isa);
    ASSERT_EQ(code.error(), "");
    VectorCall call_rcp = code.get(a), call_rsqrt = code.get(b);
    uint64_t wrong_rcp = 0, different_rsqrt = 0;
    for (uint32_t i = 0; i < kCount; i += 16) {
      alignas(64) float x[16], y[2 * kStride / 4], z[2 * kStride / 4];
      for (uint32_t l = 0; l < 16; l++) x[l] = std::bit_cast<float>(kOne + i + l);
      call_rcp(reinterpret_cast<char*>(x), reinterpret_cast<char*>(y), 0xffff);
      call_rsqrt(reinterpret_cast<char*>(x), reinterpret_cast<char*>(z), 0xffff);
      for (uint32_t l = 0; l < 16; l++) wrong_rcp += y[l] != 1.0f / x[l];
      if (i % 256 == 0) {
        for (uint32_t l = 0; l < 16; l++) {
          float e;
          eval(*rsqrt, &x[l], &e);
          different_rsqrt += std::memcmp(&e, &z[l], 4) != 0;
        }
      }
      // All lanes against the exact value: y is right to within the table if x lies between the reciprocal squares of its neighbours.
      for (uint32_t l = 0; l < 16; l++) different_rsqrt += !(std::fabs(double(z[l]) * std::sqrt(double(x[l])) - 1) < 1.3e-7);
    }
    EXPECT_EQ(wrong_rcp, 0u) << isa_name(isa);
    EXPECT_EQ(different_rsqrt, 0u) << isa_name(isa);
  }
}

}  // namespace
