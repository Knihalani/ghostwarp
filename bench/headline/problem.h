// problem.h - inputs, references and timing shared by all programs of the headline table: the CUDA programs (engine.h), the CPU baselines (cpu.cpp), the
// OpenCL twins (pocl.cpp) and the reference results (reference.cpp). Every program gets its input from here and has its result checked here.
//
//   PROGRAM --size N --seconds S --references DIR [--variant NAME] [--reports 1]    prints one JSON line
#pragma once
#include <sys/mman.h>
#include <time.h>

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <string>
#include <vector>

namespace headline {

[[noreturn]] inline void fail(const std::string& why) {
  std::fprintf(stderr, "%s\n", why.c_str());
  std::exit(1);
}

inline double now() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return double(t.tv_sec) + double(t.tv_nsec) * 1e-9;
}

// Zeroed memory on huge pages. Consecutive arrays start at different offsets within a page: stencils on arrays that alias modulo 4 KB are much slower,
// and the baselines shall not suffer from that.
struct Array {
  char* p = nullptr;
  size_t bytes = 0;
  Array() = default;
  explicit Array(size_t n) : bytes(n) {
    static size_t colour = 0;
    constexpr size_t kHuge = 2 << 20;
    const size_t offset = 1088 * (colour++ % 32), whole = (n + offset + 2 * kHuge - 1) / kHuge * kHuge;
    void* base = std::aligned_alloc(kHuge, whole);
    if (!base) fail("out of memory");
    madvise(base, whole, MADV_HUGEPAGE);
    std::memset(base, 0, whole);
    p = static_cast<char*>(base) + offset;
  }
  template <class T>
  T* as() const { return reinterpret_cast<T*>(p); }
};

enum class Compare { kBits, kFloats, kPixels };

struct Problem {
  std::string name;
  long n = 0;          // the size: see make_problem
  int width = 0, height = 0, steps = 1;
  std::vector<Array> in;
  Array out;           // where a program puts its result for the check
  Compare compare = Compare::kBits;
  double tolerance = 0;  // kFloats: largest error / largest value. kPixels: share of values that may differ
};

constexpr int kJacobiSteps = 100, kMandelbrotLimit = 1000;
constexpr float kTimeStep = 0.01f;

inline Problem make_problem(const std::string& name, long n) {
  Problem p;
  p.name = name, p.n = n;
  uint32_t seed = 12345;
  auto bits = [&] { return (seed = seed * 1664525u + 1013904223u) >> 8; };        // 24 random bits
  auto real = [&] { return float(bits()) / float(1 << 23) - 1.0f; };              // [-1, 1)
  if (name == "matmul") {  // n x n
    for (int k = 0; k < 2; k++) {
      p.in.emplace_back(size_t(n * n) * 4);
      for (long i = 0; i < n * n; i++) p.in[size_t(k)].as<float>()[i] = real();
    }
    p.out = Array(size_t(n * n) * 4);
    p.compare = Compare::kFloats, p.tolerance = 1e-5;
  } else if (name == "jacobi") {  // n x n points, kJacobiSteps steps
    p.width = p.height = int(n), p.steps = kJacobiSteps;
    p.in.emplace_back(size_t(n * n) * 4);
    for (long i = 0; i < n * n; i++) p.in[0].as<float>()[i] = real();
    p.out = Array(size_t(n * n) * 4);
  } else if (name == "dft") {  // n complex numbers
    p.in.emplace_back(size_t(n) * 8);
    for (long i = 0; i < 2 * n; i++) p.in[0].as<float>()[i] = real();
    p.out = Array(size_t(n) * 8);
    p.compare = Compare::kFloats, p.tolerance = 1e-5;
  } else if (name == "nbody") {  // n bodies, their velocities after one time step from rest
    p.in.emplace_back(size_t(n) * 16);
    for (long i = 0; i < n; i++) {
      float* q = p.in[0].as<float>() + 4 * i;
      q[0] = real(), q[1] = real(), q[2] = real(), q[3] = 1.0f / float(n);
    }
    p.out = Array(size_t(n) * 16);
    p.compare = Compare::kFloats, p.tolerance = 1e-4;
  } else if (name == "mandelbrot") {  // n pixels wide, 16:9
    p.width = int(n), p.height = int(n * 9 / 16);
    p.out = Array(size_t(p.width) * size_t(p.height) * 4);
    p.compare = Compare::kPixels, p.tolerance = 0.005;  // a fused multiply-add moves orbits at the edge of the set
  } else if (name == "histogram") {  // n bytes, far from uniform
    p.in.emplace_back(size_t(n));
    for (long i = 0; i < n; i++) {
      const uint32_t r = bits();
      p.in[0].as<uint8_t>()[i] = uint8_t((r >> 16) & (r >> 8));
    }
    p.out = Array(256 * 4);
  } else if (name == "scan") {  // n integers
    p.in.emplace_back(size_t(n) * 4);
    for (long i = 0; i < n; i++) p.in[0].as<int>()[i] = int(bits() % 101) - 40;
    p.out = Array(size_t(n) * 4);
  } else if (name == "sort") {  // n unsigned integers
    p.in.emplace_back(size_t(n) * 4);
    for (long i = 0; i < n; i++) p.in[0].as<uint32_t>()[i] = bits() << 8 ^ bits();
    p.out = Array(size_t(n) * 4);
  } else if (name == "reduction") {  // n integers, 64-bit sum
    p.in.emplace_back(size_t(n) * 4);
    for (long i = 0; i < n; i++) p.in[0].as<int>()[i] = int(bits() << 4) - (1 << 27);
    p.out = Array(8);
  } else {
    fail("unknown problem " + name);
  }
  return p;
}

struct Verdict {
  bool ok = false, same_bits = false;
  double error = 0;
};

inline Verdict check(const Problem& p, const std::vector<char>& expected) {
  Verdict v;
  if (expected.size() != p.out.bytes) fail("the reference of " + p.name + " has the wrong size");
  v.same_bits = std::memcmp(p.out.p, expected.data(), expected.size()) == 0;
  const size_t count = expected.size() / 4;
  if (p.compare == Compare::kBits) {
    v.ok = v.same_bits;
  } else if (p.compare == Compare::kPixels) {
    const int *got = p.out.as<int>(), *want = reinterpret_cast<const int*>(expected.data());
    size_t different = 0;
    for (size_t i = 0; i < count; i++) different += got[i] != want[i];
    v.error = double(different) / double(count);
    v.ok = v.error <= p.tolerance;
  } else {
    const float *got = p.out.as<float>(), *want = reinterpret_cast<const float*>(expected.data());
    double worst = 0, largest = 0;
    bool finite = true;
    for (size_t i = 0; i < count; i++) {
      worst = std::fmax(worst, std::fabs(double(got[i]) - double(want[i]))), largest = std::fmax(largest, std::fabs(double(want[i])));
      finite = finite && (reinterpret_cast<const uint32_t*>(got)[i] >> 23 & 255) != 255;  // isfinite() is always true with -ffast-math
    }
    v.error = worst / largest;
    v.ok = finite && v.error <= p.tolerance;
  }
  return v;
}

struct Options {
  long size = 0;
  double seconds = 0.4;
  std::string variant, references;
  bool reports = false;  // only for the engine: all launches go through the planner
  Options(int argc, char** argv) {
    for (int i = 1; i + 1 < argc; i += 2) {
      const std::string name = argv[i];
      if (name == "--size") size = std::atol(argv[i + 1]);
      else if (name == "--seconds") seconds = std::atof(argv[i + 1]);
      else if (name == "--variant") variant = argv[i + 1];
      else if (name == "--references") references = argv[i + 1];
      else if (name == "--reports") reports = std::atoi(argv[i + 1]);
      else fail("unknown option " + name);
    }
  }
};

inline std::vector<char> read_reference(const Options& o, const std::string& name) {
  const std::string path = o.references + "/" + name + "-" + std::to_string(o.size);
  FILE* f = std::fopen(path.c_str(), "rb");
  if (!f) fail("no reference " + path);
  std::vector<char> data;
  std::fseek(f, 0, SEEK_END);
  data.resize(size_t(std::ftell(f)));
  std::rewind(f);
  if (std::fread(data.data(), 1, data.size(), f) != data.size()) fail("cannot read " + path);
  std::fclose(f);
  return data;
}

struct Runner {
  std::function<void()> prepare;    // before every run, not timed
  std::function<void()> run;        // timed, returns when the result is there
  std::function<void()> fetch;      // brings the result into Problem::out, not timed
  std::function<void()> settle;     // after the warm-up: waits for background compilation
  std::function<std::string()> describe;  // more JSON fields: ', "name": value'
};

struct Timing {
  double first = 0;
  std::vector<double> samples;
};

inline double timed(const Runner& r) {
  if (r.prepare) r.prepare();
  const double start = now();
  r.run();
  return now() - start;
}

inline void print_samples(const Timing& t) {
  std::printf("\"first_s\": %.9g, \"samples_s\": [", t.first);
  for (size_t i = 0; i < t.samples.size(); i++) std::printf("%s%.6g", i ? ", " : "", t.samples[i]);
  std::printf("]");
}

// The result is checked after the first run, before anything counts, and again after the last one, when other code may be in use.
inline int run_problem(Problem& p, const Options& o, const Runner& r) {
  const std::vector<char> expected = read_reference(o, p.name);
  Timing t;
  t.first = timed(r);
  if (r.fetch) r.fetch();
  const Verdict before = check(p, expected);
  if (!before.ok) fail(p.name + ": wrong result, error " + std::to_string(before.error));
  double slowest = t.first;
  auto warm_up = [&] { slowest = std::fmax(slowest, timed(r)); };
  for (double end = now() + o.seconds; now() < end;) warm_up();
  if (r.settle) r.settle();
  for (int i = 0; i < 3 && slowest < 1; i++) warm_up();
  if (r.settle) r.settle();
  const size_t fewest = slowest > 5 ? 1 : 3;  // runs that take many seconds are not repeated often
  for (double spent = 0; t.samples.size() < fewest || (spent < o.seconds && t.samples.size() < 200);) spent += t.samples.emplace_back(timed(r));
  if (r.fetch) r.fetch();
  const Verdict after = check(p, expected);
  if (!after.ok) fail(p.name + ": wrong result after the timing, error " + std::to_string(after.error));
  std::printf("{");
  print_samples(t);
  std::printf(", \"error\": %.3g, \"same_bits\": %s%s}\n", std::fmax(before.error, after.error), before.same_bits && after.same_bits ? "true" : "false",
              r.describe ? r.describe().c_str() : "");
  return 0;
}

}  // namespace headline
