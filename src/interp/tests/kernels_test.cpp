// Compiled CUDA programs: every flavour of a kernel (-O0, -O1 -g, -O3, -ffast-math, ...) runs in the interpreter and as machine code, on the same data. The two must
// agree to the bit, and flavours that promise the same arithmetic must agree with each other: what -O0 makes of a program has little in common with -O3.
#include <gtest/gtest.h>

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <random>
#include <sstream>

#include "experiment.h"

namespace {

using gwt::Argument;

// How far flavours may differ. Bits: not at all. F32, F64: numbers of that type in every buffer, up to a relative error, as clang fuses differently.
enum class Agreement { Bits, F32, F64 };

struct Program {
  const char* file;
  const char* kernel;                // begins its name behind _Z<length>
  Agreement agreement;
  gwt::Launch launch;
  std::vector<Argument> arguments;
};

// ---- data ----

std::mt19937& rng() {
  static std::mt19937 r(12345);
  return r;
}
template <class T> std::vector<T> numbers(size_t n, double low, double high) {
  std::vector<T> v(n);
  std::uniform_real_distribution<double> d(low, high);
  for (T& x : v) x = T(d(rng()));
  return v;
}
template <class T> std::vector<T> bits(size_t n) {
  std::vector<T> v(n);
  for (T& x : v) x = T(uint64_t(rng()()) << 32 | rng()());
  return v;
}
std::vector<_Float16> halves(size_t n) {
  std::vector<_Float16> v;
  for (const float x : numbers<float>(n, -20, 20)) v.push_back(_Float16(x));
  return v;
}
template <class T> std::vector<T> with(std::vector<T> v, std::initializer_list<std::pair<size_t, T>> changes) {
  for (const auto& [i, x] : changes) v[i] = x;
  return v;
}
template <class T> Argument in(size_t n, double low, double high) { return Argument::buffer(numbers<T>(n, low, high)); }
template <class T> Argument in(size_t n) { return Argument::buffer(bits<T>(n)); }
template <class T> Argument out(size_t n) { return Argument::buffer(std::vector<T>(n)); }
Argument by_value(Argument a) { return a.is_buffer = false, a; }
template <class T> Argument val(T v) { return Argument::value(v); }

Argument spheres(size_t n) {         // center, radius, color, emission
  std::vector<float> v;
  for (size_t i = 0; i < n; i++) {
    for (const float x : numbers<float>(3, -1.5, 1.5)) v.push_back(x);
    for (const float x : numbers<float>(5, 0.3, 0.9)) v.push_back(x);
  }
  return Argument::buffer(v);
}

// struct Params { int n; float scale; float* data; struct { double d; char c; float3 v; } in[2]; unsigned char tag[5]; int4 q; }, 96 bytes
Argument params_struct(int n, size_t data_argument) {
  std::vector<char> b(96);
  const auto put = [&](size_t at, auto v) { std::memcpy(&b[at], &v, sizeof v); };
  put(0, n), put(4, 1.5f), put(16, 2.25), put(24, 'x'), put(32, 3.5f), put(40, -7.75), put(56, 0.125f);
  for (size_t i = 0; i < 5; i++) put(64 + i, char(10 * i));
  put(92, 1000);
  Argument a;
  a.bytes = b;
  return std::move(a).pointing(8, data_argument);
}

// struct S3 { float a; double b; int c[3]; }: nobody knows what is in the bytes between the members when a struct is copied through a register.
Argument structs_with_holes(size_t n) {
  std::vector<double> v = numbers<double>(4 * n, 0, 1);
  Argument a = Argument::buffer(v);
  for (size_t i = 0; i < n; i++) a.unspecified.push_back({32 * i + 4, 4}), a.unspecified.push_back({32 * i + 28, 4});
  return a;
}

// ---- programs ----

// Kernels whose threads write what others read run with one thread: they are here for their instructions.
std::vector<Program> programs() {
  using A = Agreement;
  using ushort = unsigned short;
  using uchar = unsigned char;
  using ull = unsigned long long;
  using ll = long long;
  const gwt::Launch one{};
  std::vector<Program> r = {
      {"01_matmul", "matmulP", A::F32, {{3, 6, 1}, {8, 4, 1}}, {in<float>(576, -1, 1), in<float>(576, -1, 1), out<float>(576), val(24)}},
      {"01_matmul", "matmul_tiled", A::F32, {{2, 2, 1}, {16, 16, 1}}, {in<float>(1024, -1, 1), in<float>(1024, -1, 1), out<float>(1024), val(32)}},
      {"02_nbody", "nbodyP", A::F32, {{2, 1, 1}, {32, 1, 1}}, {in<float>(256, 0, 1), out<float>(192), val(64)}},
      {"02_nbody", "nbody_tiled", A::F32, {{2, 1, 1}, {32, 1, 1}, 512}, {in<float>(256, 0, 1), in<float>(256, 0, 1), val(64), val(0.01f)}},
      {"03_mandelbrot", "mandel", A::Bits, {{4, 3, 1}, {8, 8, 1}}, {out<uchar>(768), val(32), val(24), val(-2.0f), val(-1.2f), val(0.1f), val(100)}},
      {"04_reduce", "reduce_shared", A::F32, {{3, 1, 1}, {64, 1, 1}}, {in<float>(1000, 0, 1), out<float>(3), val(1000)}},
      {"04_reduce", "reduce_minmax", A::Bits, {{1, 1, 1}, {16, 1, 1}}, {in<double>(500, -5, 5), out<double>(32), val(500)}},
      {"05_histogram", "hist_global", A::Bits, {{4, 1, 1}, {64, 1, 1}}, {in<uchar>(250), out<unsigned>(256), val(250)}},
      {"05_histogram", "hist_shared", A::Bits, {{4, 1, 1}, {64, 1, 1}}, {in<uchar>(1000), out<unsigned>(256), val(1000)}},
      {"05_histogram", "atomics_all", A::Bits, one, {in<int>(101), in<unsigned>(101), in<float>(101, 0, 9), in<ull>(101), in<double>(1, 0, 9), in<ll>(2)}},
      {"06_scan", "scan_blelloch", A::Bits, {{2, 1, 1}, {64, 1, 1}}, {in<int>(256), out<int>(256)}},
      {"07_stencil", "jacobi2d", A::F32, {{3, 2, 1}, {8, 8, 1}}, {in<float>(280, 0, 1), out<float>(280), val(20), val(14)}},
      {"07_stencil", "stencil3d", A::F64, {{2, 2, 1}, {8, 4, 1}}, {in<double>(810, 0, 1), out<double>(810), val(15), val(9), val(6), val(0.4), val(0.1)}},
      {"08_bitonic", "bitonic_step", A::Bits, {{4, 1, 1}, {64, 1, 1}}, {in<int>(256), val(4), val(8)}},
      {"09_pathtrace", "trace", A::F32, {{2, 2, 1}, {8, 8, 1}}, {out<float>(1024), spheres(5), val(5), val(16), val(16), val(2), val(7u)}},
      {"10_int64", "ints", A::Bits, one,
       {in<ull>(130), in<ll>(2), in<int>(70, 1, 30), in<unsigned>(70, 1, 1e9), in<short>(4), in<ushort>(4), in<char>(4), in<uchar>(4)}},
      {"11_double", "dbl", A::F64, one, {in<double>(20, 1, 50), in<float>(4, 1, 50), in<int>(4, 1, 50)}},
      {"12_half", "halfk", A::Bits, one, {Argument::buffer(halves(8)), Argument::buffer(halves(8)), in<float>(8, 0, 9), in<int>(8, 0, 9), in<double>(8, 0, 9)}},
      {"12_half", "half2", A::Bits, {{1, 1, 1}, {4, 1, 1}}, {Argument::buffer(halves(32)), Argument::buffer(halves(8)), in<float>(8, 0, 9)}},
      {"13_vectypes", "vec", A::Bits, one,
       {in<float>(8, 0, 9), in<float>(12, 0, 9), in<float>(16, 0, 9), in<int>(8), in<uchar>(8), in<double>(4, 0, 9), in<short>(4), in<ll>(4), in<char>(12)}},
      {"14_struct", "structs", A::F32, {{1, 1, 1}, {16, 1, 1}},
       {params_struct(12, 8), val('a'), val(short(-300)), val('\0'), val(0.75f), val(true), by_value(in<float>(3, 0, 1)), val(0.0625), out<float>(16)}},
      {"14_struct", "tmplIf", A::Bits, {{1, 1, 1}, {16, 1, 1}}, {by_value(in<float>(7, 0, 1)), out<float>(16)}},
      {"14_struct", "tmplIl", A::Bits, {{1, 1, 1}, {16, 1, 1}}, {by_value(in<ll>(3)), out<ll>(16)}},
      {"15_calls", "calls", A::Bits, one, {in<float>(4, 0, 1), structs_with_holes(2), in<int>(4), val(3)}},
      {"15_calls", "virt", A::Bits, {{1, 1, 1}, {8, 1, 1}}, {in<float>(8, 0, 1), val(0)}},
      {"15_calls", "virt", A::Bits, {{1, 1, 1}, {8, 1, 1}}, {in<float>(8, 0, 1), val(1)}},
      {"17_localarr", "locarr", A::Bits, {{1, 1, 1}, {8, 1, 1}}, {out<int>(8), in<int>(40), val(20)}},
      {"19_warpops", "warp", A::Bits, {{1, 1, 1}, {32, 1, 1}}, {in<int>(33, -9, 9), in<float>(32, 0, 1), out<unsigned>(64), in<ll>(32), in<double>(32, 0, 1)}},
      {"20_bits", "bits", A::Bits, one, {Argument::buffer(with(bits<unsigned>(8), {{1, 13}})), in<ull>(2), in<int>(2)}},
      {"21_constmem", "consts", A::Bits, one, {out<float>(4), val(2)}},
      {"22_mathfn", "mathf", A::F32, {{1, 1, 1}, {8, 1, 1}}, {in<float>(8, 0.1, 0.9), in<float>(8, 0.1, 0.9)}},
      {"22_mathfn", "divs", A::F32, {{1, 1, 1}, {8, 1, 1}}, {in<float>(8, 0.1, 9), in<float>(12, 0.1, 9)}},
      {"23_cvt", "cvts", A::Bits, one,
       {in<float>(80, 0, 100), in<double>(16, 0, 100), in<char>(64, 0, 100), in<uchar>(16, 0, 100), in<short>(16, 0, 100), in<ushort>(16, 0, 100), in<int>(16, 0, 100),
        in<unsigned>(16, 0, 100), in<ll>(16, 0, 100), in<ull>(16, 0, 100)}},
      {"24_dynshared", "dyn", A::Bits, {{1, 1, 1}, {16, 1, 1}, 192}, {in<float>(16, 0, 1), out<float>(16), val(16)}},
      {"24_dynshared", "grid3", A::Bits, {{2, 3, 2}, {2, 2, 3}}, {out<int>(144)}},
      {"25_volatile_ptr", "spin", A::Bits, {{1, 1, 1}, {48, 1, 1}}, {out<int>(1), out<int>(1)}},
      {"26_misc", "restrict_", A::F32, one, {in<float>(30, 0, 1), in<float>(30, 0, 1), val(30)}},
      {"26_misc", "blackscholes", A::F32, {{2, 1, 1}, {32, 1, 1}},
       {out<float>(60), out<float>(60), in<float>(60, 5, 30), in<float>(60, 1, 100), in<float>(60, 0.25, 10), val(0.02f), val(0.3f), val(60)}},
  };
  for (int op = 0; op < 11; op++) {
    r.push_back({"16_switch", "swP", A::F32, one, {Argument::buffer(std::vector<int>{op}), in<float>(2, 1, 2), in<float>(1, 1, 2)}});
  }
  return r;
}

// ---- running them ----

std::string find_kernel(const gw::ptx::Source& source, const std::string& wanted) {
  for (const std::string& name : source.kernels()) {
    const size_t start = name.find_first_not_of("0123456789", 2);  // _Z6matmulPKf...
    if (start != std::string::npos && name.compare(start, wanted.size(), wanted) == 0) return name;
  }
  return "";
}

template <class T> bool close(const std::vector<char>& a, const std::vector<char>& b) {
  for (size_t at = 0; at + sizeof(T) <= a.size(); at += sizeof(T)) {
    T x, y;
    std::memcpy(&x, &a[at], sizeof x), std::memcpy(&y, &b[at], sizeof y);
    if (std::memcmp(&x, &y, sizeof x) && !(std::fabs(x - y) <= T(2e-3) * (std::fabs(x) + std::fabs(y)) + T(1e-5))) return false;
  }
  return true;
}
bool agree(Agreement how, const std::vector<char>& a, const std::vector<char>& b) {
  if (a.size() != b.size()) return false;
  return how == Agreement::Bits ? a == b : how == Agreement::F32 ? close<float>(a, b) : close<double>(a, b);
}

TEST(Kernels, AllFlavoursAgree) {
  const char* const same_arithmetic[] = {"O3_sm70", "O0_sm70", "O1_g", "O3_half"};
  int runs = 0;
  for (const Program& p : programs()) {
    std::vector<gwt::Outcome> outcomes;
    for (const char* flavour : {"O3_sm70", "O0_sm70", "O1_g", "O3_half", "O3_rdc", "O3_fast"}) {
      const std::filesystem::path path = std::filesystem::path(GW_PTX_CORPUS) / flavour / (std::string(p.file) + ".ptx");
      if (!std::filesystem::exists(path)) continue;
      std::ifstream file(path);
      std::stringstream text;
      text << file.rdbuf();
      gwt::Experiment e(text.str());
      ASSERT_TRUE(bool(e)) << path;
      const std::string kernel = find_kernel(e.source(), p.kernel);
      if (kernel.empty()) continue;  // half2 only exists with native fp16
      SCOPED_TRACE(path.parent_path().filename().string() + "/" + p.file);
      gwt::Outcome o = e.compare(kernel, p.launch, p.arguments);
      runs++;
      if (std::find(std::begin(same_arithmetic), std::end(same_arithmetic), std::string_view(flavour)) == std::end(same_arithmetic)) continue;
      if (!outcomes.empty() && o.error.empty()) {
        for (size_t i = 0; i < o.buffers.size(); i++) EXPECT_TRUE(agree(p.agreement, outcomes[0].buffers[i], o.buffers[i])) << kernel << ": argument " << i << " depends on the flavour";
      }
      outcomes.push_back(std::move(o));
    }
    EXPECT_FALSE(outcomes.empty()) << p.file << " has no kernel " << p.kernel;
  }
  std::printf("%d runs\n", runs);
}

TEST(Kernels, SpinLockCountsEveryThread) {
  std::ifstream file(std::filesystem::path(GW_PTX_CORPUS) / "O3_sm70" / "25_volatile_ptr.ptx");
  std::stringstream text;
  text << file.rdbuf();
  gwt::Experiment e(text.str());
  ASSERT_TRUE(bool(e));
  const auto o = e.compare("_Z4spinPiS_", {{3, 1, 1}, {40, 1, 1}}, {out<int>(1), out<int>(1)});
  EXPECT_EQ(o.read<int>(1), std::vector<int>{120});
}

}  // namespace
