// expand_test.cpp - gw.* arithmetic, scalar and vector, with and without AVX-512, against the same operation done one element at a time by the CPU.
#include <immintrin.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <bit>
#include <cmath>
#include <cstring>
#include <random>

#include "base/cpu.h"
#include "jit/canon/scattered.h"
#include "jit/canonical.h"
#include "support/gw_test.h"
#include "support/mini_jit.h"

using namespace gw;

namespace {

constexpr const char* kAvx512 = "+avx512f,+avx512cd,+avx512bw,+avx512dq,+avx512vl";

// void f(ptr out, ptr a, ptr b, ptr c): out[0..lanes) = callee(a, b, c)
void* compile(gwt::MiniJit& jit, const std::string& callee, const std::string& out, const std::string& in, unsigned args, unsigned lanes, bool avx512) {
  auto ty = [&](const std::string& e) { return lanes == 1 ? e : "<" + std::to_string(lanes) + " x " + e + ">"; };
  const std::string name = lanes == 1 ? callee : callee + ".v" + std::to_string(lanes);
  std::string ir = "define void @f(ptr %o, ptr %p0, ptr %p1, ptr %p2) #0 {\n", list, types;
  for (unsigned a = 0; a < args; a++) {
    ir += "  %a" + std::to_string(a) + " = load " + ty(in) + ", ptr %p" + std::to_string(a) + ", align 1\n";
    list += (a ? ", " : "") + ty(in) + " %a" + std::to_string(a);
    types += (a ? ", " : "") + ty(in);
  }
  ir += "  %r = call " + ty(out) + " @" + name + "(" + list + ")\n  store " + ty(out) + " %r, ptr %o, align 1\n  ret void\n}\n";
  ir += "declare " + ty(out) + " @" + name + "(" + types + ")\n";
  ir += avx512 ? std::string("attributes #0 = { \"target-cpu\"=\"x86-64-v4\" \"target-features\"=\"") + kAvx512 + "\" \"min-legal-vector-width\"=\"512\" }\n"
               : "attributes #0 = { \"target-cpu\"=\"x86-64-v3\" \"target-features\"=\"+avx2,+fma,+f16c\" }\n";
  auto ctx = std::make_unique<llvm::LLVMContext>();
  auto m = gwt::parse_ir(ir, *ctx);
  jit::expand_arithmetic_intrinsics(*m);
  EXPECT_EQ(m->getFunction(name), nullptr) << name << " was not expanded";
  if (m->getFunction(name)) return nullptr;
  jit.add(std::move(m), std::move(ctx));
  return jit.lookup("f");
}
using Fn = void (*)(void*, const void*, const void*, const void*);

template <class T> std::vector<T> interesting(size_t n, uint64_t seed) {
  using U = std::conditional_t<sizeof(T) == 4, uint32_t, uint64_t>;
  std::vector<T> v;
  const T limits[] = {T(0), -T(0), T(1), T(-1), std::numeric_limits<T>::infinity(), -std::numeric_limits<T>::infinity(), std::numeric_limits<T>::quiet_NaN(),
                      std::numeric_limits<T>::signaling_NaN(), std::numeric_limits<T>::denorm_min(), -std::numeric_limits<T>::denorm_min(), std::numeric_limits<T>::min(),
                      -std::numeric_limits<T>::min(), std::numeric_limits<T>::max(), std::numeric_limits<T>::lowest(), T(0.1), T(3)};
  for (T l : limits) v.push_back(l);
  std::mt19937_64 rng(seed);
  while (v.size() < n) {
    if (rng() % 3) v.push_back(std::ldexp(T(rng() % 2000001) - T(1000000), int(rng() % 40) - 20) / T(3));
    else v.push_back(std::bit_cast<T>(U(rng())));
  }
  return v;
}

std::vector<bool> isas() { return isa() >= Isa::Avx512Base ? std::vector<bool>{false, true} : std::vector<bool>{false}; }

template <class T> T reference_min_max(T a, T b, bool max, bool flush) {
  auto f = [&](T x) { return flush && std::fpclassify(x) == FP_SUBNORMAL ? std::copysign(T(0), x) : x; };
  a = f(a); b = f(b);
  if (std::isnan(a)) return b;
  if (std::isnan(b)) return a;
  if (a == b) return std::signbit(a) == max ? b : a;
  return (a < b) != max ? a : b;
}
template <class T> bool same(T a, T b) { return (std::isnan(a) && std::isnan(b)) || std::memcmp(&a, &b, sizeof a) == 0; }

template <class T> void check_min_max(const char* type, const char* suffix, uint32_t mode, bool flush) {
  const std::vector<T> x = interesting<T>(4096, 1);
  std::vector<T> y(x.size());
  for (bool max : {false, true}) for (bool avx512 : isas()) for (unsigned lanes : {1u, 5u, 8u, 16u, 32u}) {
    gwt::MiniJit jit;
    auto f = Fn(compile(jit, std::string(max ? "gw.fmax." : "gw.fmin.") + suffix, type, type, 2, lanes, avx512));
    ASSERT_NE(f, nullptr);
    for (size_t shift = 0; shift < 40; shift++) {
      for (size_t i = 0; i < x.size(); i++) y[i] = x[(i * 7 + shift) % (shift < 20 ? 16 : x.size())];
      T out[32];
      for (size_t i = 0; i + lanes <= x.size(); i += lanes) {
        const uint32_t old = _mm_getcsr();
        _mm_setcsr(mode);
        f(out, &x[i], &y[i], nullptr);
        _mm_setcsr(old);
        for (unsigned l = 0; l < lanes; l++) {
          const T want = reference_min_max(x[i + l], y[i + l], max, flush);
          ASSERT_TRUE(same(out[l], want)) << (max ? "max " : "min ") << x[i + l] << " " << y[i + l] << " gives " << out[l] << ", lanes " << lanes << ", avx512 " << avx512;
        }
      }
    }
  }
}

}  // namespace

TEST(Expand, MinMaxF32) { check_min_max<float>("float", "f32", 0x1F80, false); }
TEST(Expand, MinMaxF32Flushes) { check_min_max<float>("float", "f32", 0x9FC0, true); }
TEST(Expand, MinMaxF64) { check_min_max<double>("double", "f64", 0x1F80, false); }

namespace {
template <class T> T one_op(const std::string& op, T a, T b, T c) {
  volatile T x = a, y = b, z = c, r;
  if (op == "add") r = x + y;
  else if (op == "sub") r = x - y;
  else if (op == "mul") r = x * y;
  else if (op == "div") r = x / y;
  else if constexpr (sizeof(T) == 4) {
    if (op == "fma") r = _mm_cvtss_f32(_mm_fmadd_ss(_mm_set_ss(x), _mm_set_ss(y), _mm_set_ss(z)));
    else r = _mm_cvtss_f32(_mm_sqrt_ss(_mm_set_ss(x)));
  } else {
    if (op == "fma") r = _mm_cvtsd_f64(_mm_fmadd_sd(_mm_set_sd(x), _mm_set_sd(y), _mm_set_sd(z)));
    else r = _mm_cvtsd_f64(_mm_sqrt_sd(_mm_setzero_pd(), _mm_set_sd(x)));
  }
  return r;
}
struct Mode { const char* name; uint32_t bits; };
constexpr Mode kModes[] = {{"rm", 0x2000}, {"rp", 0x4000}, {"rz", 0x6000}};

template <class T> void check_directed(const char* type, const char* suffix) {
  const std::vector<T> x = interesting<T>(2048, 2), y = interesting<T>(2048, 3), z = interesting<T>(2048, 4);
  for (const char* op : {"add", "sub", "mul", "div", "fma", "sqrt"}) for (const Mode& mode : kModes) for (bool avx512 : isas()) for (unsigned lanes : {1u, 6u, 16u}) {
    gwt::MiniJit jit;
    const unsigned args = !std::strcmp(op, "fma") ? 3 : !std::strcmp(op, "sqrt") ? 1 : 2;
    auto f = Fn(compile(jit, std::string("gw.rnd.") + op + "." + mode.name + "." + suffix, type, type, args, lanes, avx512));
    ASSERT_NE(f, nullptr);
    const uint32_t before = _mm_getcsr();
    for (size_t i = 0; i + lanes <= x.size(); i += lanes) {
      T out[16];
      f(out, &x[i], &y[i], &z[i]);
      ASSERT_EQ(_mm_getcsr() & 0xFFC0u, before & 0xFFC0u);
      for (unsigned l = 0; l < lanes; l++) {
        _mm_setcsr((before & ~0x6000u) | mode.bits);
        const T want = one_op<T>(op, x[i + l], y[i + l], z[i + l]);
        _mm_setcsr(before);
        ASSERT_TRUE(same(out[l], want)) << op << "." << mode.name << " " << x[i + l] << " " << y[i + l] << " " << z[i + l] << ": " << out[l] << " not " << want << ", avx512 " << avx512;
      }
    }
  }
}

template <class To, class From> void check_conversion(const std::string& name, const char* to, const char* from, const std::vector<From>& x) {
  for (const Mode& mode : kModes) for (bool avx512 : isas()) for (unsigned lanes : {1u, 7u, 16u}) {
    gwt::MiniJit jit;
    auto f = Fn(compile(jit, "gw.rnd.cvt." + std::string(mode.name) + "." + name, to, from, 1, lanes, avx512));
    ASSERT_NE(f, nullptr);
    const uint32_t before = _mm_getcsr();
    for (size_t i = 0; i + lanes <= x.size(); i += lanes) {
      To out[16];
      f(out, &x[i], nullptr, nullptr);
      for (unsigned l = 0; l < lanes; l++) {
        _mm_setcsr((before & ~0x6000u) | mode.bits);
        volatile From v = x[i + l];
        volatile To want;
        if constexpr (std::is_same_v<From, uint64_t>) {  // compilers convert large unsigned numbers with tricks that assume nearest rounding
          const From big = v;
          want = big >> 63 ? To(int64_t(big >> 1 | (big & 1))) * To(2) : To(int64_t(big));
        } else {
          want = To(v);
        }
        _mm_setcsr(before);
        ASSERT_TRUE(same<To>(out[l], want)) << name << " " << mode.name << " of " << x[i + l] << ": " << out[l] << " not " << want << ", avx512 " << avx512 << ", lanes " << lanes;
      }
    }
  }
}
template <class T> std::vector<T> integers() {
  std::vector<T> v{0, 1, T(-1), std::numeric_limits<T>::max(), std::numeric_limits<T>::min(), 16777217, 33554435};
  std::mt19937_64 rng(9);
  while (v.size() < 1000) v.push_back(T(rng()) >> (rng() % (sizeof(T) * 8 - 1)));
  return v;
}
}  // namespace

TEST(Expand, DirectedRoundingF32) { check_directed<float>("float", "f32"); }
TEST(Expand, DirectedRoundingF64) { check_directed<double>("double", "f64"); }
// The vector code of a path that no thread takes gathers from addresses that LLVM knows to be undefined. That must do nothing, not trap.
TEST(Expand, GathersFromUndefinedAddresses) {
  if (isa() < Isa::Avx512Base) GTEST_SKIP() << "needs AVX-512";
  const std::string attributes = std::string("attributes #0 = { \"target-cpu\"=\"x86-64-v4\" \"target-features\"=\"") + kAvx512 + "\" \"min-legal-vector-width\"=\"512\" }\n";
  for (const std::string address : {"undef", "poison", "%upper", "%shifted", "%table"}) {
    SCOPED_TRACE(address);
    const std::string ir = R"(@constants = internal constant [4 x float] [float 1.0, float 2.0, float 3.0, float 4.0]
define void @f(ptr %out, ptr %bits, ptr %some) #0 {
  %b = load i16, ptr %bits
  %mask = bitcast i16 %b to <16 x i1>
  %p = load <8 x ptr>, ptr %some, align 8
  %upper = shufflevector <8 x ptr> %p, <8 x ptr> poison, <16 x i32> <i32 0, i32 1, i32 2, i32 3, i32 4, i32 5, i32 6, i32 7, i32 poison, i32 poison, i32 poison, i32 poison, i32 poison, i32 poison, i32 poison, i32 poison>
  %shifted = getelementptr i8, ptr null, <16 x i64> undef
  %table = getelementptr float, ptr @constants, <16 x i64> <i64 0, i64 1, i64 2, i64 3, i64 0, i64 1, i64 2, i64 3, i64 0, i64 1, i64 2, i64 3, i64 0, i64 1, i64 2, i64 3>
  %r = call <16 x float> @llvm.masked.gather.v16f32.v16p0(<16 x ptr> )" + address + R"(, i32 4, <16 x i1> %mask, <16 x float> zeroinitializer)
  store <16 x float> %r, ptr %out, align 4
  ret void
}
declare <16 x float> @llvm.masked.gather.v16f32.v16p0(<16 x ptr>, i32, <16 x i1>, <16 x float>)
)" + attributes;
    gwt::MiniJit jit;
    auto ctx = std::make_unique<llvm::LLVMContext>();
    auto m = gwt::parse_ir(ir, *ctx);
    jit::define_scattered_addresses(*m);
    jit.add(std::move(m), std::move(ctx), /*optimise=*/false);
    float out[16];
    std::fill(std::begin(out), std::end(out), 1.0f);
    const uint16_t nobody = 0;
    const void* pointers[8] = {};
    reinterpret_cast<void (*)(float*, const uint16_t*, const void* const*)>(jit.lookup("f"))(out, &nobody, pointers);
    for (float x : out) EXPECT_EQ(x, 0.0f);
  }
}

TEST(Expand, DirectedConversions) {
  check_conversion<float, double>("f32.f64", "float", "double", interesting<double>(2000, 5));
  check_conversion<float, int32_t>("f32.s32", "float", "i32", integers<int32_t>());
  check_conversion<float, uint32_t>("f32.u32", "float", "i32", integers<uint32_t>());
  check_conversion<float, int64_t>("f32.s64", "float", "i64", integers<int64_t>());
  check_conversion<float, uint64_t>("f32.u64", "float", "i64", integers<uint64_t>());
  check_conversion<double, int64_t>("f64.s64", "double", "i64", integers<int64_t>());
  check_conversion<double, uint64_t>("f64.u64", "double", "i64", integers<uint64_t>());
  check_conversion<double, int32_t>("f64.s32", "double", "i32", integers<int32_t>());
}
