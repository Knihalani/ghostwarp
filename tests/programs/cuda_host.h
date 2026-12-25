// The CUDA subset that the programs in this directory use, in plain C++. It gives the reference result: the same .cu file is compiled once with gwcc and
// once with the host compiler and this header, without any part of ghostwarp. Blocks run one after another; the threads of a block are fibers that
// switch only at barriers and warp operations.
#pragma once
#include <math.h>
#include <setjmp.h>
#include <ucontext.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <vector>

#define __global__
#define __device__
#define __host__
#define __constant__ static
#define __shared__ static  // one block at a time, so one copy is enough
#define __forceinline__ inline __attribute__((always_inline))
#define __noinline__ __attribute__((noinline))

struct uint2 { unsigned x, y; };
struct int2 { int x, y; };
struct int3 { int x, y, z; };
struct float2 { float x, y; };
struct float3 { float x, y, z; };
struct float4 { float x, y, z, w; };
struct double2 { double x, y; };
struct uint3 { unsigned x, y, z; };
struct uchar4 { unsigned char x, y, z, w; };
struct dim3 {
  unsigned x, y, z;
  dim3(unsigned x = 1, unsigned y = 1, unsigned z = 1) : x(x), y(y), z(z) {}
};
static inline int2 make_int2(int x, int y) { return {x, y}; }
static inline float2 make_float2(float x, float y) { return {x, y}; }
static inline float3 make_float3(float x, float y, float z) { return {x, y, z}; }
static inline float4 make_float4(float x, float y, float z, float w) { return {x, y, z, w}; }
static inline uchar4 make_uchar4(unsigned char x, unsigned char y, unsigned char z, unsigned char w) { return {x, y, z, w}; }

namespace host {

enum class Wait { None, Block, Warp };
struct Fiber;
struct Thread {
  uint3 tid;
  unsigned index;
  bool done = false;
  Wait wait = Wait::None;
  unsigned long long slot = 0;  // what this thread offers to its warp
  bool predicate = false;
  Fiber* fiber = nullptr;
};
inline dim3 grid, block;
inline uint3 block_index;
inline std::vector<Thread> threads;
inline Thread* self;
inline void (*body)(void*);
inline void* body_arguments;
inline std::vector<double> dynamic_shared;

struct Fiber {
  ucontext_t start;  // for the first switch to it; the others use setjmp, which needs no system call
  jmp_buf here;
  bool entered = false;
  std::unique_ptr<char[]> stack{new char[256 << 10]};
};
inline std::vector<std::unique_ptr<Fiber>> fibers;
inline std::vector<Fiber*> idle;
inline Fiber* starting;
inline jmp_buf scheduler;
inline size_t next_thread;

inline void to_scheduler(Fiber* f) {
  if (!_setjmp(f->here)) _longjmp(scheduler, 1);
}
inline void to_fiber(Fiber* f) {
  if (_setjmp(scheduler)) return;
  if (f->entered) _longjmp(f->here, 1);
  f->entered = true;
  setcontext(&f->start);
}

// A fiber runs threads that have not started yet, one after another. When one of them waits, the scheduler starts another fiber for the rest.
inline void fiber_main() {
  Fiber* mine = starting;
  for (;;) {
    while (next_thread < threads.size()) {
      Thread* t = self = &threads[next_thread++];
      t->fiber = mine;
      body(body_arguments);
      t->done = true;
    }
    idle.push_back(mine);
    to_scheduler(mine);
  }
}
inline void wait(Wait w) {
  Thread* t = self;
  t->wait = w;
  to_scheduler(t->fiber);
}
inline bool released(const Thread& t) {
  const size_t first = t.wait == Wait::Warp ? t.index / 32 * 32 : 0;
  const size_t last = t.wait == Wait::Warp ? std::min<size_t>(first + 32, threads.size()) : threads.size();
  for (size_t i = first; i < last; i++) {
    if (!threads[i].done && threads[i].wait != t.wait) return false;
  }
  return true;
}
inline void run_block() {
  threads.assign(size_t(block.x) * block.y * block.z, {});
  for (unsigned i = 0; i < threads.size(); i++) {
    threads[i].index = i;
    threads[i].tid = {i % block.x, i / block.x % block.y, i / block.x / block.y};
  }
  next_thread = 0;
  while (next_thread < threads.size()) {
    if (idle.empty()) {
      fibers.push_back(std::make_unique<Fiber>());
      Fiber* f = fibers.back().get();
      getcontext(&f->start);
      f->start.uc_stack.ss_sp = f->stack.get();
      f->start.uc_stack.ss_size = 256 << 10;
      f->start.uc_link = nullptr;
      makecontext(&f->start, fiber_main, 0);
      idle.push_back(f);
    }
    starting = idle.back();
    idle.pop_back();
    to_fiber(starting);
  }
  for (;;) {
    std::vector<Thread*> go;
    bool all_done = true;
    for (Thread& t : threads) {
      all_done &= t.done;
      if (!t.done && released(t)) go.push_back(&t);
    }
    if (all_done) return;
    if (go.empty()) { std::puts("host: deadlock"); std::exit(3); }
    for (Thread* t : go) t->wait = Wait::None;
    for (Thread* t : go) {
      self = t;
      to_fiber(t->fiber);
    }
  }
}
template <class F>
void launch(dim3 g, dim3 b, F f) {
  grid = g, block = b;
  body = [](void* p) { (*static_cast<F*>(p))(); };
  body_arguments = &f;
  for (unsigned z = 0; z < g.z; z++)
    for (unsigned y = 0; y < g.y; y++)
      for (unsigned x = 0; x < g.x; x++) block_index = {x, y, z}, run_block();
}

// Every thread of the warp offers a value; then each may read the values of the others.
template <class T>
T exchange(T value, int source, bool valid) {
  Thread* t = self;
  t->slot = 0;
  std::memcpy(&t->slot, &value, sizeof value);
  wait(Wait::Warp);
  T r = value;
  const size_t s = t->index / 32 * 32 + size_t(source);
  if (valid && s < threads.size()) std::memcpy(&r, &threads[s].slot, sizeof r);
  wait(Wait::Warp);
  return r;
}
inline unsigned ballot(bool p) {
  Thread* t = self;
  t->predicate = p;
  wait(Wait::Warp);
  unsigned mask = 0;
  const size_t first = t->index / 32 * 32;
  for (size_t i = first; i < std::min<size_t>(first + 32, threads.size()); i++) {
    if (!threads[i].done && threads[i].predicate) mask |= 1u << (i - first);
  }
  wait(Wait::Warp);
  return mask;
}
template <class T>
T swap(T* p, T v) { T old = *p; *p = v; return old; }

}  // namespace host

#define threadIdx (host::self->tid)
#define blockIdx (host::block_index)
#define blockDim (host::block)
#define gridDim (host::grid)
#define warpSize 32
#define __syncthreads() host::wait(host::Wait::Block)
#define LAUNCH(kernel, grid, block, ...) host::launch(grid, block, [&] { kernel(__VA_ARGS__); })

#define LAUNCH_SHARED(bytes, kernel, grid, block, ...) \
  host::dynamic_shared.resize((bytes) / 8 + 1), host::launch(grid, block, [&] { kernel(__VA_ARGS__); })
#define DYNAMIC_SHARED(type, name) type* const name = reinterpret_cast<type*>(host::dynamic_shared.data())

template <class T> T __shfl_sync(unsigned, T v, int lane) { return host::exchange(v, lane & 31, true); }
template <class T> T __shfl_up_sync(unsigned, T v, unsigned n) { const int s = int(host::self->index % 32) - int(n); return host::exchange(v, s, s >= 0); }
template <class T> T __shfl_down_sync(unsigned, T v, unsigned n) { const int s = int(host::self->index % 32 + n); return host::exchange(v, s, s < 32); }
template <class T> T __shfl_xor_sync(unsigned, T v, int m) { return host::exchange(v, int(host::self->index % 32) ^ m, true); }
inline unsigned __ballot_sync(unsigned, bool p) { return host::ballot(p); }
inline int __any_sync(unsigned, bool p) { return host::ballot(p) != 0; }
inline int __all_sync(unsigned, bool p) { return host::ballot(!p) == 0; }

template <class T, class U> T atomicAdd(T* p, U v) { return host::swap(p, T(*p + v)); }
template <class T, class U> T atomicSub(T* p, U v) { return host::swap(p, T(*p - v)); }
template <class T, class U> T atomicMax(T* p, U v) { return host::swap(p, *p > T(v) ? *p : T(v)); }
template <class T, class U> T atomicMin(T* p, U v) { return host::swap(p, *p < T(v) ? *p : T(v)); }
template <class T, class U> T atomicAnd(T* p, U v) { return host::swap(p, T(*p & v)); }
template <class T, class U> T atomicOr(T* p, U v) { return host::swap(p, T(*p | v)); }
template <class T, class U> T atomicXor(T* p, U v) { return host::swap(p, T(*p ^ v)); }
template <class T, class U> T atomicExch(T* p, U v) { return host::swap(p, T(v)); }
template <class T, class U, class V> T atomicCAS(T* p, U c, V v) { return host::swap(p, *p == T(c) ? T(v) : *p); }
inline unsigned atomicInc(unsigned* p, unsigned v) { return host::swap(p, *p >= v ? 0u : *p + 1); }

inline int __popc(unsigned x) { return __builtin_popcount(x); }
inline int __clz(int x) { return x ? __builtin_clz(unsigned(x)) : 32; }
inline int __ffs(int x) { return __builtin_ffs(x); }
inline unsigned __brev(unsigned x) { return __builtin_bitreverse32(x); }
inline unsigned __umulhi(unsigned a, unsigned b) { return unsigned((unsigned long long)a * b >> 32); }
inline int __float_as_int(float x) { int r; std::memcpy(&r, &x, 4); return r; }
inline float __int_as_float(int x) { float r; std::memcpy(&r, &x, 4); return r; }
inline float rsqrtf(float x) { return 1.0f / std::sqrt(x); }
template <class T> T min(T a, T b) { return b < a ? b : a; }
template <class T> T max(T a, T b) { return a < b ? b : a; }

using cudaError_t = int;
constexpr cudaError_t cudaSuccess = 0;
enum { cudaMemcpyHostToDevice, cudaMemcpyDeviceToHost, cudaMemcpyDeviceToDevice };
inline const char* cudaGetErrorName(cudaError_t) { return "?"; }
template <class T> cudaError_t cudaMalloc(T** p, size_t n) { *p = static_cast<T*>(std::malloc(n)); return 0; }
template <class T> cudaError_t cudaMallocPitch(T** p, size_t* pitch, size_t width, size_t height) { *pitch = (width + 511) & ~size_t(511); return cudaMalloc(p, *pitch * height); }
inline cudaError_t cudaFree(void* p) { std::free(p); return 0; }
inline cudaError_t cudaMemcpy(void* d, const void* s, size_t n, int) { std::memcpy(d, s, n); return 0; }
inline cudaError_t cudaMemcpy2D(void* d, size_t dp, const void* s, size_t sp, size_t w, size_t h, int) {
  for (size_t i = 0; i < h; i++) std::memcpy(static_cast<char*>(d) + i * dp, static_cast<const char*>(s) + i * sp, w);
  return 0;
}
inline cudaError_t cudaMemset(void* p, int v, size_t n) { std::memset(p, v, n); return 0; }
inline cudaError_t cudaDeviceSynchronize() { return 0; }
inline cudaError_t cudaGetLastError() { return 0; }
