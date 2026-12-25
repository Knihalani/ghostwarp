// identity_test.cpp - f(x) is one function: vector code gives the bits of eval() for every lane count, instruction set and floating-point mode, and the lanes do not
// influence each other.
#include <xmmintrin.h>

#include <cmath>
#include <cstring>
#include <map>
#include <memory>

#include "mathlib/check/inputs.h"
#include "mathlib/check/vector_code.h"
#include "mathlib/signature.h"
#include "support/gw_test.h"

using namespace gw;
using namespace gw::mathlib;
using namespace gw::mathlib::check;

namespace {

constexpr uint32_t kIeee = 0x1F80, kFlushDenormals = 0x9FC0;

struct ScopedMxcsr {
  explicit ScopedMxcsr(uint32_t v) : saved(_mm_getcsr()) { _mm_setcsr(v); }
  ~ScopedMxcsr() { _mm_setcsr(saved); }
  uint32_t saved;
};

// Equal bits, or both NaN: which of two NaN operands an instruction passes on is up to the compiler.
template <class T> bool same(const char* a, const char* b) {
  T x, y;
  std::memcpy(&x, a, sizeof x);
  std::memcpy(&y, b, sizeof y);
  return std::memcmp(a, b, sizeof(T)) == 0 || (x != x && y != y);
}
bool same(Ty t, const char* a, const char* b) {
  switch (t) {
    case Ty::F32: return same<float>(a, b);
    case Ty::F64: return same<double>(a, b);
    default: return std::memcmp(a, b, size_of(t)) == 0;
  }
}

struct Arguments { alignas(64) char bytes[4 * kStride]; };

template <class T> void fill(const FunctionInfo& f, const Signature& s, Values<T>& values, uint32_t lanes, Arguments* a) {
  for (int k = 0; k < s.args; k++) {
    for (uint32_t l = 0; l < lanes; l++) {
      if (s.arg[k] == Kind::I32) {
        const int32_t v = values.next_int(f.name);
        std::memcpy(a->bytes + k * kStride + l * 4, &v, 4);
      } else {
        const T v = values.next();
        std::memcpy(a->bytes + k * kStride + l * sizeof(T), &v, sizeof v);
      }
    }
  }
}

std::string describe(const FunctionInfo& f, const Signature& s, const Arguments& a, uint32_t lane) {
  std::string r = std::string(f.name) + "(";
  char text[64];
  for (int k = 0; k < s.args; k++) {
    const char* p = a.bytes + k * kStride;
    if (s.arg[k] == Kind::I32) { int32_t v; std::memcpy(&v, p + lane * 4, 4); snprintf(text, sizeof text, "%d", v); }
    else if (f.ty == Ty::F32) { float v; std::memcpy(&v, p + lane * 4, 4); snprintf(text, sizeof text, "%a", double(v)); }
    else { double v; std::memcpy(&v, p + lane * 8, 8); snprintf(text, sizeof text, "%a", v); }
    r += (k ? ", " : "") + std::string(text);
  }
  return r + ") lane " + std::to_string(lane);
}

// Compares active lanes with eval(). Returns false after the first difference.
bool agrees(const FunctionInfo& f, const Signature& s, VectorCall call, uint32_t lanes, const Arguments& a, uint64_t mask) {
  alignas(64) char results[2 * kStride] = {};
  call(a.bytes, results, mask);
  const Ty result_type = type_of(s.result, f.ty);
  const size_t slot = size_of(f.ty);
  for (uint32_t l = 0; l < std::max(lanes, 1u); l++) {
    if (!(mask >> l & 1)) continue;
    char args[4 * 8] = {}, expected[16] = {};
    for (int k = 0; k < s.args; k++) {
      const size_t size = size_of(type_of(s.arg[k], f.ty));
      std::memcpy(args + k * slot, a.bytes + k * kStride + l * size, size);
    }
    if (!eval(f, args, expected)) return ADD_FAILURE() << "no eval", false;
    for (int k = 0; k < s.results; k++) {
      const char* got = results + k * kStride + l * size_of(result_type);
      const char* want = expected + k * size_of(result_type);
      if (!same(result_type, got, want)) {
        uint64_t g = 0, w = 0;
        std::memcpy(&g, got, size_of(result_type));
        std::memcpy(&w, want, size_of(result_type));
        ADD_FAILURE() << describe(f, s, a, l) << " result " << k << std::hex << ": vector " << g << ", eval " << w;
        return false;
      }
    }
  }
  return true;
}

template <class T> void check_function(const FunctionInfo& f, VectorCall call, uint32_t lanes, uint32_t mxcsr, int rounds) {
  const Signature s = signature(f);
  Values<T> values(lanes * 977 + mxcsr);
  const uint64_t all = lanes ? (uint64_t(1) << lanes) - 1 : 1;
  const ScopedMxcsr mode(mxcsr);
  for (int round = 0; round < rounds; round++) {
    Arguments a = {};
    fill(f, s, values, std::max(lanes, 1u), &a);
    const uint64_t mask = round % 4 == 3 && lanes ? values.bits() & all : all;
    if (!agrees(f, s, call, lanes, a, mask)) return;
  }
}

class MathIdentity : public ::testing::TestWithParam<Isa> {};

TEST_P(MathIdentity, VectorCodeGivesTheBitsOfEval) {
  if (GetParam() > cpu().best) GTEST_SKIP() << "this CPU has no " << isa_name(GetParam());
  std::vector<Variant> variants;
  for (const FunctionInfo& f : functions()) {
    for (uint32_t lanes : {0, 1, 2, 4, 8, 16}) {
      if (lanes * size_of(f.ty) > 64 || (f.ty == Ty::F32 && lanes == 2)) continue;
      variants.push_back({&f, lanes});
    }
  }
  VectorCode code(variants, GetParam());
  ASSERT_EQ(code.error(), "");
  for (const Variant& v : variants) {
    VectorCall call = code.get(v);
    ASSERT_NE(call, nullptr) << v.wrapper_name();
    for (uint32_t mxcsr : {kIeee, kFlushDenormals}) {
      SCOPED_TRACE(v.wrapper_name() + (mxcsr == kIeee ? "" : " with FTZ and DAZ"));
      const int rounds = 2048 / int(std::max(v.lanes, 1u));
      if (v.info->ty == Ty::F32) check_function<float>(*v.info, call, v.lanes, mxcsr, rounds);
      else check_function<double>(*v.info, call, v.lanes, mxcsr, rounds);
    }
  }
}
// Generic and Avx2 first: Avx512 and Amx differ from Avx512Base only in name here.
INSTANTIATE_TEST_SUITE_P(Isa, MathIdentity, ::testing::Values(Isa::Generic, Isa::Avx2, Isa::Avx512Base, Isa::Amx),
                         [](const auto& info) { return std::string(isa_name(info.param)); });

TEST(MathNames, EveryFunctionResolvesUnderBothPrefixes) {
  EXPECT_GT(functions().size(), 150u);
  for (const FunctionInfo& f : functions()) {
    EXPECT_EQ(lookup("__gw_" + std::string(f.name)), &f);
    EXPECT_EQ(lookup("__nv_" + std::string(f.name)), &f);
  }
  EXPECT_EQ(lookup("gw.approx.sin.f32"), lookup("__gw_sinf"));
  EXPECT_EQ(lookup("__nv_fast_expf"), lookup("__gw_expf"));
  for (const char* unknown : {"", "expf", "__gw_", "__gw_expff", "__nv_foo", "gw.approx.sin.f64", "malloc"}) EXPECT_EQ(lookup(unknown), nullptr) << unknown;
}

}  // namespace
