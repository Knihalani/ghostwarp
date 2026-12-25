// Hand-tuned CPU code for the same problems: OpenMP across cores, vectors of the native width within them. Compiled with -march=native -ffast-math and
// a vector math library, so it is allowed more than the engine, whose default is bit-exact.
#include "baselines.h"

#include <immintrin.h>
#include <omp.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <utility>

namespace bench::tuned {

namespace {
constexpr int kLanes = 16;
typedef float Floats __attribute__((ext_vector_type(kLanes)));
typedef int Ints __attribute__((ext_vector_type(kLanes)));
typedef unsigned Unsigneds __attribute__((ext_vector_type(kLanes)));

constexpr Ints kIota = {0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15};
Floats to_float(Ints v) { return __builtin_convertvector(v, Floats); }
void store(int* p, Ints v) { std::memcpy(p, &v, sizeof v); }

Floats reciprocal_sqrt(Floats x) {
#ifdef __AVX512F__
  Floats y = Floats(_mm512_rsqrt14_ps(__m512(x)));
  return y * (1.5f - 0.5f * x * y * y);  // one Newton step: full single precision
#else
  return 1.0f / __builtin_elementwise_sqrt(x);
#endif
}

// The sum keeps the order of the kernel, so that all versions give the same bits.
#pragma float_control(push)
#pragma float_control(precise, on)
inline void stencil_row(float* __restrict to, const float* __restrict c, int w) {
  to[0] = c[0];
#pragma omp simd
  for (int x = 1; x < w - 1; ++x) to[x] = 0.25f * (c[x - 1] + c[x + 1] + c[x - w] + c[x + w]);
  to[w - 1] = c[w - 1];
}
// The same with stores that bypass the cache.
inline void stencil_row_streaming(float* __restrict to, const float* __restrict c, int w) {
  to[0] = c[0];
  int x = 1;
  for (; x < w - 1 && reinterpret_cast<uintptr_t>(to + x) % 64; ++x) to[x] = 0.25f * (c[x - 1] + c[x + 1] + c[x - w] + c[x + w]);
#ifdef __AVX512F__
  const __m512 quarter = _mm512_set1_ps(0.25f);
  for (; x + 16 <= w - 1; x += 16) {
    __m512 sum = _mm512_add_ps(_mm512_add_ps(_mm512_loadu_ps(c + x - 1), _mm512_loadu_ps(c + x + 1)), _mm512_loadu_ps(c + x - w));
    _mm512_stream_ps(to + x, _mm512_mul_ps(quarter, _mm512_add_ps(sum, _mm512_loadu_ps(c + x + w))));
  }
#endif
  for (; x < w - 1; ++x) to[x] = 0.25f * (c[x - 1] + c[x + 1] + c[x - w] + c[x + w]);
  to[w - 1] = c[w - 1];
}
#pragma float_control(pop)
}  // namespace

void empty_region() {
#pragma omp parallel
  asm volatile("" ::: "memory");
}

void triad(float* __restrict a, const float* __restrict b, const float* __restrict c, float s, int n) {
#pragma omp parallel for simd schedule(static)
  for (int i = 0; i < n; ++i) a[i] = b[i] + s * c[i];
}

void triad_streaming(float* __restrict a, const float* __restrict b, const float* __restrict c, float s, int n) {
#pragma omp parallel
  {
#pragma omp for simd schedule(static) nontemporal(a) aligned(a : 64)
    for (int i = 0; i < n; ++i) a[i] = b[i] + s * c[i];
    _mm_sfence();
  }
}

void mandelbrot(int* out, int w, int h, int limit) {
  constexpr int kBatch = 2, kCheck = 8;  // two vectors hide the latency of the additions; looking for the end every time would cost more than it saves
#pragma omp parallel for schedule(dynamic, 4)
  for (int row = 0; row < h; ++row) {
    float cy = -1.25f + 2.5f * float(row) / float(h);
    for (int column = 0; column < w; column += kBatch * kLanes) {
      Floats cx[kBatch], x[kBatch] = {}, y[kBatch] = {};
      Ints n[kBatch] = {}, active[kBatch];
      for (int k = 0; k < kBatch; ++k) cx[k] = -2.0f + 3.0f * to_float(kIota + column + k * kLanes) / float(w), active[k] = -1;
      for (int step = 0; step < limit;) {
        for (int stop = std::min(limit, step + kCheck); step < stop; ++step)
          for (int k = 0; k < kBatch; ++k) {
            Floats x2 = x[k] * x[k], y2 = y[k] * y[k];
            active[k] &= x2 + y2 <= 4.0f;
            n[k] -= active[k];
            y[k] = 2 * x[k] * y[k] + cy;
            x[k] = x2 - y2 + cx[k];
          }
        if (!__builtin_reduce_or(active[0] | active[1])) break;
      }
      int results[kBatch * kLanes];
      for (int k = 0; k < kBatch; ++k) store(results + k * kLanes, n[k]);
      std::copy_n(results, std::min(kBatch * kLanes, w - column), out + row * w + column);
    }
  }
}

void nbody(const float* p, float* f, int n) {
  constexpr int kBatch = 2, kStep = kBatch * kLanes;
#pragma omp parallel for schedule(static)
  for (int first = 0; first < n; first += kStep) {
    Floats px[kBatch], py[kBatch], pz[kBatch], ax[kBatch] = {}, ay[kBatch] = {}, az[kBatch] = {};
    const int count = std::min(kStep, n - first);
    for (int k = 0; k < kStep; ++k) {
      const float* q = p + 4 * (first + std::min(k, count - 1));
      px[k / kLanes][k % kLanes] = q[0], py[k / kLanes][k % kLanes] = q[1], pz[k / kLanes][k % kLanes] = q[2];
    }
    for (int j = 0; j < n; ++j) {
      const float *q = p + 4 * j, mass = q[3];
      for (int k = 0; k < kBatch; ++k) {
        Floats dx = q[0] - px[k], dy = q[1] - py[k], dz = q[2] - pz[k];
        Floats inverse = reciprocal_sqrt(dx * dx + dy * dy + dz * dz + 0.01f), s = mass * inverse * inverse * inverse;
        ax[k] += dx * s, ay[k] += dy * s, az[k] += dz * s;
      }
    }
    for (int k = 0; k < count; ++k) {
      float* r = f + 4 * (first + k);
      r[0] = ax[k / kLanes][k % kLanes], r[1] = ay[k / kLanes][k % kLanes], r[2] = az[k / kLanes][k % kLanes], r[3] = 0;
    }
  }
}

void jacobi(float* u, float* v, int w, int h, int steps) {
#pragma omp parallel
  {
    float *from = u, *to = v;
    for (int s = 0; s < steps; ++s, std::swap(from, to)) {
#pragma omp for schedule(static)
      for (int y = 0; y < h; ++y) {
        const float* c = from + size_t(y) * size_t(w);
        float* o = to + size_t(y) * size_t(w);
        if (y == 0 || y == h - 1) std::copy_n(c, w, o);
        else stencil_row(o, c, w);
      }
    }
  }
}

void jacobi_tiled(float* u, float* v, int w, int h, int steps) {
  // Overlapped tiles: each tile computes `depth` steps for its rows alone, starting with `depth` more rows on both sides. Nothing is exchanged.
  constexpr size_t kCache = 1200 << 10;  // of the 2 MB of L2
  const int depth_wanted = 8;
  const int rows = std::max(4 * depth_wanted, int(kCache / (2 * sizeof(float) * size_t(w))) - 2 * depth_wanted);
  float *from = u, *to = v;
  for (int done = 0; done < steps;) {
    // The result has to end in the same buffer as with single steps: an odd number of rounds for an odd number of steps.
    int depth = std::min(depth_wanted - 1, steps - done);
    if (depth % 2 == 0) --depth;
#pragma omp parallel
    {
      const size_t stride = size_t(w) + 32;
      std::unique_ptr<float[]> storage(new float[2 * stride * size_t(rows + 2 * depth) + 64]);
#pragma omp for schedule(dynamic, 1)
      for (int first = 0; first < h; first += rows) {
        const int last = std::min(h, first + rows), low = std::max(0, first - depth), high = std::min(h, last + depth);
        const float* input = from + size_t(low) * size_t(w);
        float *a = nullptr, *b = storage.get();
        for (int s = 1; s <= depth; ++s) {
          const bool final_step = s == depth;
          const int begin = std::max(low == 0 ? 0 : low + s, first - (depth - s)), end = std::min(high == h ? h : high - s, last + (depth - s));
          float* output = final_step ? to + size_t(low) * size_t(w) : b;
          for (int y = begin; y < end; ++y) {
            const float* c = (s == 1 ? input : a) + size_t(y - low) * size_t(w);
            float* o = output + size_t(y - low) * size_t(w);
            if (y == 0 || y == h - 1) std::copy_n(c, w, o);
            else stencil_row(o, c, w);
          }
          if (s == 1) a = b, b = storage.get() + size_t(w) * size_t(rows + 2 * depth) + 32;
          else std::swap(a, b);
        }
      }
    }
    done += depth;
    std::swap(from, to);
  }
}

void jacobi_streaming(float* u, float* v, int w, int h, int steps) {
#pragma omp parallel
  {
    float *from = u, *to = v;
    for (int s = 0; s < steps; ++s, std::swap(from, to)) {
#pragma omp for schedule(static)
      for (int y = 0; y < h; ++y) {
        const float* c = from + size_t(y) * size_t(w);
        float* o = to + size_t(y) * size_t(w);
        if (y == 0 || y == h - 1) std::copy_n(c, w, o);
        else stencil_row_streaming(o, c, w);
      }
      _mm_sfence();
    }
  }
}

void matmul(const float* __restrict a, const float* __restrict b, float* __restrict c, int n) {
#pragma omp parallel for schedule(static)
  for (int y = 0; y < n; ++y) {
    float* o = c + size_t(y) * size_t(n);
    std::fill_n(o, n, 0.0f);
    for (int k = 0; k < n; ++k) {
      const float s = a[size_t(y) * size_t(n) + size_t(k)], *q = b + size_t(k) * size_t(n);
#pragma omp simd
      for (int x = 0; x < n; ++x) o[x] += s * q[x];
    }
  }
}

static inline float normal_distribution(float d) {
  float k = 1.0f / (1.0f + 0.2316419f * std::fabs(d));
  float c = 0.39894228f * std::exp(-0.5f * d * d) * (k * (0.31938153f + k * (-0.356563782f + k * (1.781477937f + k * (-1.821255978f + k * 1.330274429f)))));
  return d > 0 ? 1.0f - c : c;
}
void black_scholes(const float* __restrict S, const float* __restrict X, const float* __restrict T, float* __restrict call, float* __restrict put, int n) {
#pragma omp parallel for simd schedule(static)
  for (int i = 0; i < n; ++i) {
    float root = std::sqrt(T[i]), d1 = (std::log(S[i] / X[i]) + (0.02f + 0.5f * 0.3f * 0.3f) * T[i]) / (0.3f * root), d2 = d1 - 0.3f * root;
    float a = normal_distribution(d1), b = normal_distribution(d2), discount = std::exp(-0.02f * T[i]);
    call[i] = S[i] * a - X[i] * discount * b;
    put[i] = X[i] * discount * (1.0f - b) - S[i] * (1.0f - a);
  }
}

void collatz(int* out, int n) {
  // A finished lane takes the next number: the walks differ in length by a factor of ten.
#pragma omp parallel for schedule(dynamic, 1)
  for (int first = 0; first < n; first += 4096) {
    const int last = std::min(n, first + 4096);
    int next = first;
    Unsigneds v = 1u;
    Ints count = 0, owner = -1;
    auto refill = [&](Ints finished) {
      for (int k = 0; k < kLanes; ++k) {
        if (!finished[k]) continue;
        if (owner[k] >= 0) out[owner[k]] = count[k];
        owner[k] = next < last ? next : -1;
        count[k] = 0;
        v[k] = next < last ? unsigned(next) * 2654435761u >> 8 | 1u : 1u;
        if (next < last) ++next;
      }
    };
    refill(Ints(-1));
    while (true) {
      Ints active = (v != 1u) & (count < 1000);
      Ints finished = ~active & (owner >= 0);
      if (__builtin_reduce_or(finished)) {
        refill(finished);
        if (!__builtin_reduce_or(owner >= 0)) break;
        continue;
      }
      if (!__builtin_reduce_or(active)) break;
      v = active ? ((v & 1u) != 0u ? 3u * v + 1u : v >> 1) : v;
      count -= active;
    }
  }
}

void spmv(const int* row, const int* column, const float* value, const float* __restrict x, float* __restrict y, int n) {
#pragma omp parallel for schedule(static)
  for (int i = 0; i < n; ++i) {
    float s = 0;
#pragma omp simd reduction(+ : s)
    for (int k = row[i]; k < row[i + 1]; ++k) s += value[k] * x[column[k]];
    y[i] = s;
  }
}

void histogram(const unsigned* data, unsigned* bins, int n) {
  constexpr int kTables = 4;  // equal neighbours go to different tables: no waiting for the store of the previous increment
#pragma omp parallel
  {
    alignas(64) unsigned table[kTables][256] = {};
#pragma omp for schedule(static) nowait
    for (int i = 0; i < n / 4; ++i)
      for (int k = 0; k < kTables; ++k) ++table[k][data[4 * i + k] & 255u];
#pragma omp critical
    for (int b = 0; b < 256; ++b) bins[b] += table[0][b] + table[1][b] + table[2][b] + table[3][b];
  }
  for (int i = n / 4 * 4; i < n; ++i) ++bins[data[i] & 255u];
}

void reduce(const int* data, int* sum, int n) {
  unsigned s = 0;
#pragma omp parallel for simd schedule(static) reduction(+ : s)
  for (int i = 0; i < n; ++i) s += unsigned(data[i]);
  *sum = int(unsigned(*sum) + s);
}

void axpy(float* __restrict y, const float* __restrict x, const float* a, int n, int steps) {
#pragma omp parallel
  for (int s = 0; s < steps; ++s) {
#pragma omp for simd schedule(static)
    for (int i = 0; i < n; ++i) y[i] += a[s] * x[i];
  }
}
void axpy_one_thread(float* __restrict y, const float* __restrict x, const float* a, int n, int steps) {
  for (int s = 0; s < steps; ++s)
#pragma omp simd
    for (int i = 0; i < n; ++i) y[i] += a[s] * x[i];
}

void affine(float* y, const float* x, const float* a, const float* b, int n, int steps) {
  for (int s = 0; s < steps; ++s) {
    const float* from = s ? y : x;
#pragma omp parallel for simd schedule(static)
    for (int i = 0; i < n; ++i) y[i] = from[i] * a[s] + b[s];
  }
}
void affine_fused(float* __restrict y, const float* __restrict x, const float* a, const float* b, int n, int steps) {
  constexpr int kBlock = 4096;
#pragma omp parallel for schedule(static)
  for (int first = 0; first < n; first += kBlock) {
    const int last = std::min(n, first + kBlock);
#pragma omp simd
    for (int i = first; i < last; ++i) y[i] = x[i] * a[0] + b[0];
    for (int s = 1; s < steps; ++s)
#pragma omp simd
      for (int i = first; i < last; ++i) y[i] = y[i] * a[s] + b[s];
  }
}

void decay(float* x, int n, int steps) {
  for (int s = 0; s < steps; ++s) {
#pragma omp parallel for simd schedule(static)
    for (int i = 0; i < n; ++i) x[i] *= 0.5f;
  }
}

void decay_ftz(float* x, int n, int steps) {
#pragma omp parallel
  {
    const unsigned saved = _mm_getcsr();
    _mm_setcsr(saved | 0x8040);  // flush to zero, denormals are zero
    for (int s = 0; s < steps; ++s) {
#pragma omp for simd schedule(static)
      for (int i = 0; i < n; ++i) x[i] *= 0.5f;
    }
    _mm_setcsr(saved);
  }
}

}  // namespace bench::tuned
