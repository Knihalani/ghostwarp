// The competition on the same CPU. --variant PROBLEM:NAME, where NAME is
//   omp...    the algorithm of the CUDA program, tuned by hand: OpenMP over 4 cores, AVX-512 within them, compiled with -march=native -ffast-math
//   others    the best library for the task, or a better algorithm
// The Jacobi loops are those of ../baselines_tuned.cpp.
#include <cblas.h>
#include <dnnl.h>
#include <fftw3.h>
#include <immintrin.h>
#include <omp.h>
#include <oneapi/tbb/parallel_sort.h>

#include <algorithm>
#include <execution>
#include <map>
#include <memory>
#include <numeric>

#include "../baselines.h"
#include "problem.h"
using namespace headline;

namespace {

// Three nested loops, blocked for L2, with 6 rows x 32 columns of the result in registers.
void matmul(const float* a, const float* b, float* c, long n) {
  constexpr long kDepth = 256, kRows = 6, kColumns = 32;
#pragma omp parallel for schedule(dynamic, 1)
  for (long top = 0; top < n; top += 8 * kRows) {
    const long bottom = std::min(n, top + 8 * kRows);
    std::fill(c + top * n, c + bottom * n, 0.0f);
    alignas(64) float packed[kDepth * kColumns];
    for (long k0 = 0; k0 < n; k0 += kDepth) {
      const long k1 = std::min(n, k0 + kDepth);
      for (long j = 0; j < n; j += kColumns) {
        const long width = std::min(kColumns, n - j);
        const __mmask16 m0 = __mmask16(width >= 16 ? 0xffff : (1u << width) - 1), m1 = __mmask16(width >= 32 ? 0xffff : width > 16 ? (1u << (width - 16)) - 1 : 0);
        for (long k = k0; k < k1; k++) {  // a strip of b, dense, so that the inner loop touches few pages
          _mm512_store_ps(packed + (k - k0) * kColumns, _mm512_maskz_loadu_ps(m0, b + k * n + j));
          _mm512_store_ps(packed + (k - k0) * kColumns + 16, _mm512_maskz_loadu_ps(m1, b + k * n + j + 16));
        }
        for (long i = top; i < bottom; i += kRows) {
          const long rows = std::min(kRows, bottom - i);
          __m512 s[kRows][2];
          for (auto& r : s) r[0] = r[1] = _mm512_setzero_ps();
          for (long k = k0; k < k1; k++) {
            const __m512 b0 = _mm512_load_ps(packed + (k - k0) * kColumns), b1 = _mm512_load_ps(packed + (k - k0) * kColumns + 16);
#pragma clang loop unroll(full)
            for (long r = 0; r < kRows; r++) {
              const __m512 v = _mm512_set1_ps(a[(i + std::min(r, rows - 1)) * n + k]);
              s[r][0] = _mm512_fmadd_ps(v, b0, s[r][0]), s[r][1] = _mm512_fmadd_ps(v, b1, s[r][1]);
            }
          }
          for (long r = 0; r < rows; r++) {
            float* o = c + (i + r) * n + j;
            _mm512_mask_storeu_ps(o, m0, _mm512_add_ps(s[r][0], _mm512_maskz_loadu_ps(m0, o)));
            _mm512_mask_storeu_ps(o + 16, m1, _mm512_add_ps(s[r][1], _mm512_maskz_loadu_ps(m1, o + 16)));
          }
        }
      }
    }
  }
}

// n sums of n terms, 16 frequencies at a time. The factors come from a table instead of cosf and sinf.
void dft_table(const float* x, float* y, long n, const float* cosines, const float* sines) {
#pragma omp parallel for schedule(static)
  for (long first = 0; first < n; first += 16) {
    alignas(64) int step[16], index[16] = {};
    const long count = std::min(16l, n - first);
    for (int l = 0; l < 16; l++) step[l] = int(std::min(first + l, n - 1));
    __m512i t = _mm512_load_si512(index), d = _mm512_load_si512(step), whole = _mm512_set1_epi32(int(n));
    __m512 re = _mm512_setzero_ps(), im = re;
    for (long k = 0; k < n; k++) {
      const __m512 c = _mm512_i32gather_ps(t, cosines, 4), s = _mm512_i32gather_ps(t, sines, 4), xr = _mm512_set1_ps(x[2 * k]), xi = _mm512_set1_ps(x[2 * k + 1]);
      re = _mm512_fmadd_ps(xr, c, _mm512_fnmadd_ps(xi, s, re)), im = _mm512_fmadd_ps(xr, s, _mm512_fmadd_ps(xi, c, im));
      t = _mm512_add_epi32(t, d);
      t = _mm512_mask_sub_epi32(t, _mm512_cmpge_epi32_mask(t, whole), t, whole);
    }
    alignas(64) float r[16], i[16];
    _mm512_store_ps(r, re), _mm512_store_ps(i, im);
    for (long l = 0; l < count; l++) y[2 * (first + l)] = r[l], y[2 * (first + l) + 1] = i[l];
  }
}

// The kernel's loop as it is, with the vector math library.
void dft_plain(const float* x, float* y, long n) {
#pragma omp parallel for schedule(static)
  for (long i = 0; i < n; i++) {
    float re = 0, im = 0;
#pragma omp simd reduction(+ : re, im)
    for (int k = 0; k < int(n); k++) {
      const float angle = -2.0f * float(M_PI) * float(unsigned(i) * unsigned(k) % unsigned(n)) / float(n), c = std::cos(angle), s = std::sin(angle);
      re += x[2 * k] * c - x[2 * k + 1] * s, im += x[2 * k] * s + x[2 * k + 1] * c;
    }
    y[2 * i] = re, y[2 * i + 1] = im;
  }
}

// 32 bodies at a time; the reciprocal root from the estimate and one Newton step.
void nbody(const float* p, float* velocity, long n, float dt) {
#pragma omp parallel for schedule(static)
  for (long first = 0; first < n; first += 32) {
    alignas(64) float q[4][32];
    const long count = std::min(32l, n - first);
    for (long l = 0; l < 32; l++)
      for (int d = 0; d < 3; d++) q[d][l] = p[4 * (first + std::min(l, count - 1)) + d];
    __m512 x[3][2], a[3][2];
    for (int d = 0; d < 3; d++)
      for (int u = 0; u < 2; u++) x[d][u] = _mm512_load_ps(q[d] + 16 * u), a[d][u] = _mm512_setzero_ps();
    const __m512 softening = _mm512_set1_ps(0.01f), half = _mm512_set1_ps(0.5f), three_halves = _mm512_set1_ps(1.5f);
    for (long j = 0; j < n; j++) {
      const __m512 xj = _mm512_set1_ps(p[4 * j]), yj = _mm512_set1_ps(p[4 * j + 1]), zj = _mm512_set1_ps(p[4 * j + 2]), mass = _mm512_set1_ps(p[4 * j + 3]);
#pragma clang loop unroll(full)
      for (int u = 0; u < 2; u++) {
        const __m512 dx = _mm512_sub_ps(xj, x[0][u]), dy = _mm512_sub_ps(yj, x[1][u]), dz = _mm512_sub_ps(zj, x[2][u]);
        const __m512 d2 = _mm512_fmadd_ps(dx, dx, _mm512_fmadd_ps(dy, dy, _mm512_fmadd_ps(dz, dz, softening)));
        __m512 r = _mm512_rsqrt14_ps(d2);
        r = _mm512_mul_ps(r, _mm512_fnmadd_ps(_mm512_mul_ps(half, d2), _mm512_mul_ps(r, r), three_halves));
        const __m512 s = _mm512_mul_ps(_mm512_mul_ps(mass, r), _mm512_mul_ps(r, r));
        a[0][u] = _mm512_fmadd_ps(dx, s, a[0][u]), a[1][u] = _mm512_fmadd_ps(dy, s, a[1][u]), a[2][u] = _mm512_fmadd_ps(dz, s, a[2][u]);
      }
    }
    for (int d = 0; d < 3; d++)
      for (int u = 0; u < 2; u++) _mm512_store_ps(q[d] + 16 * u, a[d][u]);
    for (long l = 0; l < count; l++)
      for (int d = 0; d < 3; d++) velocity[4 * (first + l) + d] += q[d][l] * dt;
  }
}

// 4 x 8 pixels at a time; every 8 iterations it looks whether all have left.
void mandelbrot(int* image, int width, int height, int limit) {
  constexpr int kBatch = 4;
#pragma omp parallel for schedule(dynamic, 2)
  for (int row = 0; row < height; row++) {
    const __m512d cy = _mm512_set1_pd(-1.2 + 2.4 * row / height), four = _mm512_set1_pd(4), iota = _mm512_setr_pd(0, 1, 2, 3, 4, 5, 6, 7);
    for (int column = 0; column < width; column += 8 * kBatch) {
      __m512d cx[kBatch], x[kBatch], y[kBatch];
      __m512i n[kBatch];
      __mmask8 active[kBatch];
      for (int b = 0; b < kBatch; b++) {
        const __m512d px = _mm512_add_pd(iota, _mm512_set1_pd(column + 8 * b));
        cx[b] = _mm512_add_pd(_mm512_set1_pd(-2.2), _mm512_div_pd(_mm512_mul_pd(_mm512_set1_pd(3.2), px), _mm512_set1_pd(width)));
        x[b] = y[b] = _mm512_setzero_pd(), n[b] = _mm512_setzero_si512(), active[b] = 0xff;
      }
      for (int step = 0; step < limit && (active[0] | active[1] | active[2] | active[3]);) {
        for (const int stop = std::min(limit, step + 8); step < stop; step++) {
#pragma clang loop unroll(full)
          for (int b = 0; b < kBatch; b++) {
            const __m512d x2 = _mm512_mul_pd(x[b], x[b]), y2 = _mm512_mul_pd(y[b], y[b]);
            active[b] = _mm512_mask_cmp_pd_mask(active[b], _mm512_add_pd(x2, y2), four, _CMP_LE_OQ);
            n[b] = _mm512_mask_add_epi64(n[b], active[b], n[b], _mm512_set1_epi64(1));
            y[b] = _mm512_fmadd_pd(_mm512_add_pd(x[b], x[b]), y[b], cy), x[b] = _mm512_add_pd(_mm512_sub_pd(x2, y2), cx[b]);
          }
        }
      }
      int found[8 * kBatch];
      for (int b = 0; b < kBatch; b++) _mm256_storeu_si256(reinterpret_cast<__m256i*>(found + 8 * b), _mm512_cvtepi64_epi32(n[b]));
      std::copy_n(found, std::min(8 * kBatch, width - column), image + long(row) * width + column);
    }
  }
}

// Eight tables per core, eight bytes per load: equal neighbours do not wait for each other.
void histogram(const uint8_t* data, unsigned* bins, long n) {
#pragma omp parallel
  {
    alignas(64) unsigned table[8][256] = {};
#pragma omp for schedule(static) nowait
    for (long i = 0; i < n / 8; i++) {
      uint64_t v;
      std::memcpy(&v, data + 8 * i, 8);
#pragma clang loop unroll(full)
      for (int k = 0; k < 8; k++) table[k][v >> (8 * k) & 255]++;
    }
#pragma omp critical
    for (int b = 0; b < 256; b++)
      for (auto& t : table) bins[b] += t[b];
  }
  for (long i = n / 8 * 8; i < n; i++) bins[data[i]]++;
}

// Exclusive prefix sums. Per chunk of L2 size: first the sums of all chunks, then the prefix sums within registers.
void scan(const int* in, int* out, long n) {
  const int cores = omp_get_max_threads();
  std::vector<int> start(size_t(cores) + 1);
  const long part = (n / cores + 16) / 16 * 16;
#pragma omp parallel num_threads(cores)
  {
    const int core = omp_get_thread_num();
    const long begin = std::min(n, core * part), end = std::min(n, begin + part);
    int sum = 0;
#pragma omp simd reduction(+ : sum)
    for (long i = begin; i < end; i++) sum += in[i];
    start[size_t(core) + 1] = sum;
#pragma omp barrier
#pragma omp single
    for (int c = 0; c < cores; c++) start[size_t(c) + 1] += start[size_t(c)];
    __m512i carry = _mm512_set1_epi32(start[size_t(core)]);
    const __m512i zero = _mm512_setzero_si512(), last = _mm512_set1_epi32(15);
    long i = begin;
    for (; i + 16 <= end; i += 16) {
      const __m512i v = _mm512_loadu_si512(in + i);
      __m512i s = _mm512_add_epi32(v, _mm512_alignr_epi32(v, zero, 15));
      s = _mm512_add_epi32(s, _mm512_alignr_epi32(s, zero, 14)), s = _mm512_add_epi32(s, _mm512_alignr_epi32(s, zero, 12));
      s = _mm512_add_epi32(_mm512_add_epi32(s, _mm512_alignr_epi32(s, zero, 8)), carry);
      _mm512_storeu_si512(out + i, _mm512_sub_epi32(s, v));
      carry = _mm512_permutexvar_epi32(last, s);
    }
    int running = _mm512_cvtsi512_si32(carry);
    for (; i < end; i++) out[i] = running, running += in[i];
  }
}

// The launches of the example, one parallel loop each: pairs at one distance, in runs that the compiler can vectorise.
void bitonic(uint32_t* v, long n) {
#pragma omp parallel
  for (long length = 2; length <= n; length *= 2) {
    for (long distance = length / 2; distance > 0; distance /= 2) {
      if (distance >= 16) {
        const long run = std::min(distance, 4096l), runs = n / 2 / run;
#pragma omp for schedule(static)
        for (long r = 0; r < runs; r++) {
          const long pair = r * run, base = pair / distance * 2 * distance + pair % distance;
          uint32_t *a = v + base, *b = a + distance;
          const bool ascending = (base & length) == 0;
#pragma omp simd
          for (long i = 0; i < run; i++) {
            const uint32_t low = std::min(a[i], b[i]), high = std::max(a[i], b[i]);
            a[i] = ascending ? low : high, b[i] = ascending ? high : low;
          }
        }
      } else {  // both partners are in one register
        const int shuffle = int(distance);
        __mmask16 upper = 0;
        alignas(64) int partner[16];
        for (int l = 0; l < 16; l++) partner[l] = l ^ shuffle, upper = __mmask16(upper | (l & shuffle ? 1 << l : 0));
        __mmask16 descending = 0;
        for (int l = 0; l < 16; l++) descending = __mmask16(descending | (l & length ? 1 << l : 0));
#pragma omp for schedule(static)
        for (long i = 0; i < n; i += 16) {
          const __m512i x = _mm512_loadu_si512(v + i), y = _mm512_permutexvar_epi32(_mm512_load_si512(partner), x);
          const __mmask16 high = __mmask16(upper ^ (length >= 16 ? (i & length ? 0xffff : 0) : descending));
          _mm512_storeu_si512(v + i, _mm512_mask_max_epu32(_mm512_min_epu32(x, y), high, x, y));
        }
      }
    }
  }
}

// Four passes over 8 bits, least significant first.
void radix_sort(uint32_t* v, uint32_t* other, long n) {
  const int cores = omp_get_max_threads();
  std::vector<std::array<long, 256>> place(static_cast<size_t>(cores));
  for (int shift = 0; shift < 32; shift += 8, std::swap(v, other)) {
#pragma omp parallel num_threads(cores)
    {
      const int core = omp_get_thread_num();
      const long begin = n * core / cores, end = n * (core + 1) / cores;
      auto& mine = place[size_t(core)];
      mine.fill(0);
      for (long i = begin; i < end; i++) mine[v[i] >> shift & 255]++;
#pragma omp barrier
#pragma omp single
      {
        long sum = 0;
        for (size_t d = 0; d < 256; d++)
          for (auto& p : place) sum += std::exchange(p[d], sum);
      }
      std::array<long, 256> to = mine;
      for (long i = begin; i < end; i++) other[to[v[i] >> shift & 255]++] = v[i];
    }
  }
}

void launches(const Options& o) {  // what waking and joining the threads costs with OpenMP, for comparison with a launch
  Timing t;
  for (double end = now() + 2 * o.seconds; now() < end;) {
    const double start = now();
    for (int i = 0; i < 1000; i++) bench::tuned::empty_region();
    t.samples.push_back((now() - start) / 1000);
  }
  t.first = t.samples[0];
  std::printf("{");
  print_samples(t);
  std::printf(", \"error\": 0, \"same_bits\": true}\n");
}

}  // namespace

int main(int argc, char** argv) {
  Options o(argc, argv);
  const std::string name = o.variant.substr(0, o.variant.find(':')), variant = o.variant.substr(o.variant.find(':') + 1);
  if (omp_get_num_procs() < omp_get_max_threads()) fail("the threads of OpenMP share cores: no fair baseline");
  if (name == "launch") return launches(o), 0;
  Problem p = make_problem(name, o.size);
  const long n = p.n;
  float *in = p.in.empty() ? nullptr : p.in[0].as<float>(), *out = p.out.as<float>();
  int *ints = p.in.empty() ? nullptr : p.in[0].as<int>(), *results = p.out.as<int>();
  uint32_t* keys = p.out.as<uint32_t>();
  Array other;  // a second buffer where one is needed
  Runner r;
  std::map<std::string, std::function<void()>> runs;
  if (name == "matmul") {
    const float* b = p.in[1].as<float>();
    openblas_set_num_threads(4);
    runs["omp"] = [=] { matmul(in, b, out, n); };
    runs["OpenBLAS"] = [=] { cblas_sgemm(CblasRowMajor, CblasNoTrans, CblasNoTrans, int(n), int(n), int(n), 1, in, int(n), b, int(n), 0, out, int(n)); };
    runs["oneDNN"] = [=] { dnnl_sgemm('N', 'N', n, n, n, 1, in, n, b, n, 0, out, n); };
  } else if (name == "jacobi") {
    static_assert(kJacobiSteps % 2 == 0);  // the result is in the first buffer
    other = Array(p.out.bytes);
    float* second = other.as<float>();
    r.prepare = [&p] { std::memcpy(p.out.p, p.in[0].p, p.out.bytes); };
    const int w = p.width, h = p.height, steps = p.steps;
    runs["omp"] = [=] { bench::tuned::jacobi(out, second, w, h, steps); };
    runs["omp streaming"] = [=] { bench::tuned::jacobi_streaming(out, second, w, h, steps); };
    runs["omp time-tiled"] = [=] { bench::tuned::jacobi_tiled(out, second, w, h, steps); };
  } else if (name == "dft") {
    other = Array(size_t(n) * 8);
    float *cosines = other.as<float>(), *sines = cosines + n;
    for (long i = 0; i < n; i++) cosines[i] = float(std::cos(-2 * M_PI * double(i) / double(n))), sines[i] = float(std::sin(-2 * M_PI * double(i) / double(n)));
    runs["omp"] = [=] { dft_plain(in, out, n); };
    runs["omp table"] = [=] { dft_table(in, out, n, cosines, sines); };
    if (variant == "FFTW") {  // one thread: at this size more threads make it slower
      const std::vector<char> saved(p.in[0].p, p.in[0].p + p.in[0].bytes);
      fftwf_plan plan = fftwf_plan_dft_1d(int(n), reinterpret_cast<fftwf_complex*>(in), reinterpret_cast<fftwf_complex*>(out), FFTW_FORWARD, FFTW_MEASURE | FFTW_UNALIGNED);
      std::memcpy(p.in[0].p, saved.data(), saved.size());  // planning overwrites the arrays
      runs["FFTW"] = [=] { fftwf_execute(plan); };
    }
  } else if (name == "nbody") {
    r.prepare = [&p] { std::memset(p.out.p, 0, p.out.bytes); };
    runs["omp"] = [=] { nbody(in, out, n, kTimeStep); };
  } else if (name == "mandelbrot") {
    const int w = p.width, h = p.height;
    runs["omp"] = [=] { mandelbrot(results, w, h, kMandelbrotLimit); };
  } else if (name == "histogram") {
    const uint8_t* data = p.in[0].as<uint8_t>();
    r.prepare = [&p] { std::memset(p.out.p, 0, p.out.bytes); };
    runs["omp"] = [=] { histogram(data, keys, n); };
  } else if (name == "scan") {
    runs["omp"] = [=] { scan(ints, results, n); };
    runs["TBB"] = [=] { std::exclusive_scan(std::execution::par_unseq, ints, ints + n, results, 0); };
  } else if (name == "sort") {
    other = Array(p.out.bytes);
    uint32_t* second = other.as<uint32_t>();
    r.prepare = [&p] { std::memcpy(p.out.p, p.in[0].p, p.out.bytes); };
    runs["omp"] = [=] { bitonic(keys, n); };
    runs["omp radix"] = [=] { radix_sort(keys, second, n); };
    runs["std::sort"] = [=] { std::sort(keys, keys + n); };
    runs["TBB"] = [=] { tbb::parallel_sort(keys, keys + n); };
  } else if (name == "reduction") {
    int64_t* sum = p.out.as<int64_t>();
    runs["omp"] = [=] {
      int64_t s = 0;
#pragma omp parallel for simd schedule(static) reduction(+ : s)
      for (long i = 0; i < n; i++) s += ints[i];
      *sum = s;
    };
    runs["TBB"] = [=] { *sum = std::reduce(std::execution::par_unseq, ints, ints + n, int64_t(0), [](int64_t a, int64_t b) { return a + b; }); };
  }
  if (!runs.count(variant)) fail("no variant " + o.variant);
  r.run = runs[variant];
  return run_problem(p, o, r);
}
