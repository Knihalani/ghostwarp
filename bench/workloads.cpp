#include "workloads.h"

#include <cblas.h>
#include <sys/mman.h>

#include <algorithm>
#include <memory>
#include <new>
#ifdef BENCH_WITH_ONEDNN
#include <oneapi/dnnl/dnnl.h>
#endif

#include "baselines.h"

namespace bench {

std::shared_ptr<void> allocate_coloured(size_t bytes) {
  constexpr size_t kHuge = 2 << 20, kColour = 640;
  static size_t count = 0;
  const size_t offset = kColour * (count++ % 7), total = (bytes + offset + 64 + kHuge - 1) / kHuge * kHuge;
  auto* base = static_cast<uint8_t*>(mmap(nullptr, total, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0));
  if (base == MAP_FAILED) throw std::bad_alloc();
  madvise(base, total, MADV_HUGEPAGE);
#pragma omp parallel for schedule(static)
  for (size_t i = 0; i < total; i += 4096) base[i] = 0;
  return {base + offset, [base, total](void*) { munmap(base, total); }};
}

namespace {

std::string power_of_two(long n) { return "2^" + std::to_string(63 - __builtin_clzl(uint64_t(n))); }

class Builder {
 public:
  Builder(const char* name, std::string size, const char* item, const Allocator& allocate) : allocate_(allocate) {
    w.name = name;
    w.size = std::move(size);
    w.item = item;
  }
  template <class T>
  T* buffer(size_t count) {
    std::shared_ptr<void> p = allocate_(count * sizeof(T));
    std::memset(p.get(), 0, count * sizeof(T));
    w.buffers.push_back({p, count * sizeof(T)});
    return static_cast<T*>(p.get());
  }
  float* uniform(size_t count, float low, float high) {
    float* p = buffer<float>(count);
    for (size_t i = 0; i < count; ++i) p[i] = low + (high - low) * float(next() >> 8) * (1.0f / 16777216.0f);
    return p;
  }
  uint32_t next() { return state_ = state_ * 1664525u + 1013904223u; }

  // n threads in blocks of at most 256
  Launch& launch(const char* kernel, long n) {
    const uint32_t block = uint32_t(std::min(256l, n));
    w.launches.push_back({kernel, {uint32_t((n + block - 1) / block), 1, 1}, {block, 1, 1}, {}, false});
    return w.launches.back();
  }
  void baseline(const char* name, std::function<void()> run) { w.baselines.push_back({name, std::move(run)}); }
  // Another value in one element before every sample: nobody can return the result of the last time.
  void vary(float* element) {
    w.prepare = [element, turn = 0]() mutable { *element = turn++ % 2 ? 0.75f : 0.5f; };
  }
  Workload w;

 private:
  const Allocator& allocate_;
  uint32_t state_ = 1;
};

Workload null_launch(long launches, const Allocator& allocate) {
  Builder b("null launch", launches == 1 ? "1, then wait" : std::to_string(launches) + ", then wait", "launches", allocate);
  for (long i = 0; i < launches; ++i) b.w.launches.push_back({"null_kernel", {1, 1, 1}, {64, 1, 1}, {}, false});
  b.w.items = double(launches);
  b.baseline("scalar", [] {});
  b.baseline("omp region", [launches] {
    for (long i = 0; i < launches; ++i) tuned::empty_region();
  });
  return std::move(b.w);
}

Workload triad(long n, const Allocator& allocate) {
  Builder b("triad", power_of_two(n), "elements", allocate);
  float *a = b.buffer<float>(size_t(n)), *x = b.uniform(size_t(n), 0, 1), *y = b.uniform(size_t(n), 0, 1);
  b.launch("triad", n).arguments << a << x << y << 3.0f;
  b.w.items = double(n), b.w.fp32_operations = 2.0 * double(n), b.w.bytes = 12.0 * double(n);
  b.baseline("scalar", [=] { scalar::triad(a, x, y, 3, int(n)); });
  b.baseline("omp", [=] { tuned::triad(a, x, y, 3, int(n)); });
  b.baseline("omp streaming", [=] { tuned::triad_streaming(a, x, y, 3, int(n)); });
  b.w.outputs = {{a, size_t(n), true, 0}};
  return std::move(b.w);
}

Workload mandelbrot(long side, const Allocator& allocate) {
  const int w = int(side), limit = 256;
  Builder b("mandelbrot", std::to_string(w) + "^2 x 256", "pixels", allocate);
  int* out = b.buffer<int>(size_t(w) * size_t(w));
  b.launch("mandelbrot", long(w) * w).arguments << out << w << w << limit;
  scalar::mandelbrot(out, w, w, limit);
  double steps = 0;
  for (long i = 0; i < long(w) * w; ++i) steps += out[i];
  std::fill_n(out, size_t(w) * size_t(w), 0);
  b.w.items = double(w) * w, b.w.fp32_operations = 8 * steps, b.w.bytes = 4.0 * w * w;
  b.baseline("scalar", [=] { scalar::mandelbrot(out, w, w, limit); });
  b.baseline("omp", [=] { tuned::mandelbrot(out, w, w, limit); });
  b.w.outputs = {{out, size_t(w) * size_t(w), false, 0.02}};  // fused multiply-adds move a few pixels at the border
  return std::move(b.w);
}

Workload nbody(long n, const Allocator& allocate) {
  Builder b("n-body", std::to_string(n), "interactions", allocate);
  float *p = b.uniform(4 * size_t(n), 0, 1), *f = b.buffer<float>(4 * size_t(n));
  b.launch("nbody", n).arguments << p << f << int(n);
  b.w.items = double(n) * double(n), b.w.fp32_operations = 20.0 * double(n) * double(n), b.w.bytes = 32.0 * double(n);
  b.baseline("scalar", [=] { scalar::nbody(p, f, int(n)); });
  b.baseline("omp", [=] { tuned::nbody(p, f, int(n)); });
  b.w.outputs = {{f, 4 * size_t(n), true, 1e-3}};
  b.vary(p);
  return std::move(b.w);
}

Workload jacobi(const char* name, long side, int steps, const Allocator& allocate) {
  const int w = int(side);
  const size_t cells = size_t(w) * size_t(w);
  Builder b(name, std::to_string(w) + "^2" + (steps > 1 ? " x " + std::to_string(steps) : ""), "cell updates", allocate);
  float *u = b.uniform(cells, 0, 1), *v = b.buffer<float>(cells);
  for (int s = 0; s < steps; ++s) b.launch("jacobi", long(cells)).arguments << (s % 2 ? v : u) << (s % 2 ? u : v) << w << w;
  b.w.items = double(cells) * steps, b.w.fp32_operations = 4.0 * b.w.items, b.w.bytes = 8.0 * b.w.items;
  b.baseline("scalar", [=] { scalar::jacobi(u, v, w, w, steps); });
  b.baseline("omp", [=] { tuned::jacobi(u, v, w, w, steps); });
  b.baseline("omp streaming", [=] { tuned::jacobi_streaming(u, v, w, w, steps); });
  if (steps > 1) b.baseline("omp time-tiled", [=] { tuned::jacobi_tiled(u, v, w, w, steps); });
  b.w.outputs = {{steps % 2 ? v : u, cells, true, 0}};
  return std::move(b.w);
}
Workload jacobi_once(long side, const Allocator& allocate) { return jacobi("jacobi", side, 1, allocate); }
Workload jacobi_iterated(long side, const Allocator& allocate) { return jacobi("jacobi iterated", side, 100, allocate); }

Workload matmul(long side, const Allocator& allocate) {
  const int n = int(side);
  const size_t elements = size_t(n) * size_t(n);
  Builder b("naive matmul", std::to_string(n), "multiply-adds", allocate);
  float *x = b.uniform(elements, -1, 1), *y = b.uniform(elements, -1, 1), *z = b.buffer<float>(elements);
  b.launch("matmul", long(elements)).arguments << x << y << z << n;
  b.w.items = double(elements) * n, b.w.fp32_operations = 2 * b.w.items, b.w.bytes = 12.0 * double(elements);
  b.baseline("scalar", [=] { scalar::matmul(x, y, z, n); });
  b.baseline("omp", [=] { tuned::matmul(x, y, z, n); });
  b.baseline("OpenBLAS", [=] { cblas_sgemm(CblasRowMajor, CblasNoTrans, CblasNoTrans, n, n, n, 1, x, n, y, n, 0, z, n); });
#ifdef BENCH_WITH_ONEDNN
  b.baseline("oneDNN", [=] { dnnl_sgemm('N', 'N', n, n, n, 1, x, n, y, n, 0, z, n); });
#endif
  b.w.outputs = {{z, elements, true, 1e-5}};
  b.vary(x);
  return std::move(b.w);
}

Workload black_scholes(long n, const Allocator& allocate) {
  Builder b("Black-Scholes", power_of_two(n), "options", allocate);
  float *S = b.uniform(size_t(n), 5, 30), *X = b.uniform(size_t(n), 1, 100), *T = b.uniform(size_t(n), .25f, 10), *call = b.buffer<float>(size_t(n)), *put = b.buffer<float>(size_t(n));
  b.launch("black_scholes", n).arguments << S << X << T << call << put;
  b.w.items = double(n), b.w.fp32_operations = 53.0 * double(n), b.w.bytes = 20.0 * double(n);  // exp, log, sqrt and / count as one operation
  b.baseline("scalar", [=] { scalar::black_scholes(S, X, T, call, put, int(n)); });
  b.baseline("omp", [=] { tuned::black_scholes(S, X, T, call, put, int(n)); });
  b.w.outputs = {{call, size_t(n), true, 1e-5}, {put, size_t(n), true, 1e-5}};
  return std::move(b.w);
}

Workload collatz(long n, const Allocator& allocate) {
  Builder b("Collatz", power_of_two(n), "numbers", allocate);
  int* out = b.buffer<int>(size_t(n));
  b.launch("collatz", n).arguments << out;
  scalar::collatz(out, int(n));
  double steps = 0;
  for (long i = 0; i < n; ++i) steps += out[i];
  std::fill_n(out, size_t(n), 0);
  b.w.items = double(n), b.w.int32_operations = 5 * steps, b.w.bytes = 4.0 * double(n);
  b.baseline("scalar", [=] { scalar::collatz(out, int(n)); });
  b.baseline("omp", [=] { tuned::collatz(out, int(n)); });
  b.w.outputs = {{out, size_t(n), false, 0}};
  return std::move(b.w);
}

Workload spmv(long n, const Allocator& allocate) {
  constexpr int kPerRow = 16;
  Builder b("sparse matrix-vector", power_of_two(n) + " rows, 16 random", "nonzeros", allocate);
  const size_t entries = size_t(n) * kPerRow;
  int *row = b.buffer<int>(size_t(n) + 1), *column = b.buffer<int>(entries);
  for (long i = 0; i <= n; ++i) row[i] = int(i * kPerRow);
  for (size_t i = 0; i < entries; ++i) column[i] = int((b.next() >> 4) % uint32_t(n));
  float *value = b.uniform(entries, 0, 1), *x = b.uniform(size_t(n), 0, 1), *y = b.buffer<float>(size_t(n));
  b.launch("spmv", n).arguments << row << column << value << x << y;
  b.w.items = double(entries), b.w.fp32_operations = 2.0 * double(entries), b.w.bytes = 8.0 * double(entries) + 12.0 * double(n);
  b.baseline("scalar", [=] { scalar::spmv(row, column, value, x, y, int(n)); });
  b.baseline("omp", [=] { tuned::spmv(row, column, value, x, y, int(n)); });
  b.w.outputs = {{y, size_t(n), true, 1e-5}};
  b.vary(x);
  return std::move(b.w);
}

Workload histogram(long n, const Allocator& allocate) {
  Builder b("histogram", power_of_two(n) + ", 256 bins", "elements", allocate);
  unsigned *data = b.buffer<unsigned>(size_t(n)), *bins = b.buffer<unsigned>(256);
  for (long i = 0; i < n; ++i) data[i] = b.next() >> 7;
  b.launch("histogram", n).arguments << data << bins;
  b.w.items = double(n), b.w.int32_operations = 2.0 * double(n), b.w.bytes = 4.0 * double(n);
  b.baseline("scalar", [=] { scalar::histogram(data, bins, int(n)); });
  b.baseline("omp", [=] { tuned::histogram(data, bins, int(n)); });
  b.w.outputs = {{bins, 256, false, 0}};
  b.w.prepare = [=] { std::fill_n(bins, 256, 0u); };
  return std::move(b.w);
}

Workload reduce(long n, const Allocator& allocate) {
  Builder b("sum by blocks", power_of_two(n), "elements", allocate);
  int *data = b.buffer<int>(size_t(n)), *sum = b.buffer<int>(1);
  for (long i = 0; i < n; ++i) data[i] = int(b.next() >> 20);
  Launch& l = b.launch("reduce", n);
  l.arguments << data << sum;
  l.needs_block = true;
  b.w.items = double(n), b.w.int32_operations = double(n), b.w.bytes = 4.0 * double(n);
  b.baseline("scalar", [=] { scalar::reduce(data, sum, int(n)); });
  b.baseline("omp", [=] { tuned::reduce(data, sum, int(n)); });
  b.w.outputs = {{sum, 1, false, 0}};
  b.w.prepare = [=] { *sum = 0; };
  return std::move(b.w);
}

Workload launch_storm(long n, const Allocator& allocate) {
  constexpr int kLaunches = 1000;
  Builder b("launch storm", "1000 x axpy, n = " + std::to_string(n), "launches", allocate);
  float *y = b.buffer<float>(size_t(n)), *x = b.uniform(size_t(n), 0, 1);
  std::vector<float> a(kLaunches);
  for (int k = 0; k < kLaunches; ++k) {
    a[size_t(k)] = float(k % 16) / 1024;
    b.launch("axpy", n).arguments << y << x << a[size_t(k)];
  }
  b.w.items = kLaunches, b.w.fp32_operations = 2.0 * double(n) * kLaunches, b.w.bytes = 8.0 * double(n) * kLaunches;
  b.baseline("scalar", [=] { scalar::axpy(y, x, a.data(), int(n), kLaunches); });
  b.baseline("omp", [=] { tuned::axpy(y, x, a.data(), int(n), kLaunches); });
  b.baseline("omp one thread", [=] { tuned::axpy_one_thread(y, x, a.data(), int(n), kLaunches); });
  b.w.outputs = {{y, size_t(n), true, 1e-5}};
  b.w.prepare = [=] { std::fill_n(y, n, 0.0f); };
  return std::move(b.w);
}

Workload map_chain(long n, const Allocator& allocate) {
  constexpr int kSteps = 8;
  Builder b("chain of 8 maps", power_of_two(n), "elements", allocate);
  float *y = b.buffer<float>(size_t(n)), *x = b.uniform(size_t(n), 0, 1);
  std::vector<float> scale, offset;
  for (int k = 0; k < kSteps; ++k) {
    scale.push_back(1.0f - float(k) / 16);
    offset.push_back(float(k) / 8);
    b.launch("affine", n).arguments << y << (k ? y : x) << scale.back() << offset.back();
  }
  b.w.items = double(n), b.w.fp32_operations = 2.0 * double(n) * kSteps, b.w.bytes = 4.0 * double(n) * (kSteps + 1);
  b.baseline("scalar", [=] { scalar::affine(y, x, scale.data(), offset.data(), int(n), kSteps); });
  b.baseline("omp", [=] { tuned::affine(y, x, scale.data(), offset.data(), int(n), kSteps); });
  b.baseline("omp fused by hand", [=] { tuned::affine_fused(y, x, scale.data(), offset.data(), int(n), kSteps); });
  b.w.outputs = {{y, size_t(n), true, 1e-6}};
  return std::move(b.w);
}

Workload decay(long n, const Allocator& allocate) {
  // The values pass through the subnormal range on their way to zero. A GPU does not slow down there; this CPU does, by a factor of about 100.
  constexpr int kSteps = 160;
  Builder b("decay into subnormals", power_of_two(n) + " x 160", "updates", allocate);
  float* x = b.uniform(size_t(n), 0.5f, 1);
  std::vector<float> start(x, x + n);
  for (int s = 0; s < kSteps; ++s) b.launch("decay", n).arguments << x;
  b.w.items = double(n) * kSteps, b.w.fp32_operations = b.w.items, b.w.bytes = 4.0 * b.w.items;
  b.baseline("scalar", [=] { scalar::decay(x, int(n), kSteps); });
  b.baseline("omp", [=] { tuned::decay(x, int(n), kSteps); });
  b.baseline("omp flushing subnormals", [=] { tuned::decay_ftz(x, int(n), kSteps); });
  b.w.outputs = {{x, size_t(n), true, 0}};
  b.w.prepare = [x, start = std::move(start)] { std::copy(start.begin(), start.end(), x); };
  return std::move(b.w);
}

}  // namespace

const std::vector<Recipe>& recipes() {
  static const std::vector<Recipe> all = {
      {"null", {1, 1000}, null_launch},
      {"launch_storm", {64, 256, 4096}, launch_storm},
      {"map_chain", {1 << 14, 1 << 25}, map_chain},
      {"triad", {1 << 14, 1 << 24, 1 << 26}, triad},
      {"mandelbrot", {128, 1024}, mandelbrot},
      {"nbody", {512, 8192}, nbody},
      {"jacobi", {128, 512, 4096}, jacobi_once},
      {"jacobi_iterated", {128, 2048}, jacobi_iterated},
      {"matmul", {96, 512, 1024}, matmul},
      {"black_scholes", {1 << 12, 1 << 22}, black_scholes},
      {"collatz", {1 << 12, 1 << 20}, collatz},
      {"spmv", {1 << 12, 1 << 20}, spmv},
      {"histogram", {1 << 14, 1 << 24}, histogram},
      {"reduce", {1 << 14, 1 << 24}, reduce},
      {"decay", {1 << 12, 1 << 20}, decay},
  };
  return all;
}

}  // namespace bench
