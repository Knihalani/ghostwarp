// reduce.cpp - reduce and scan.
//
// The input is cut into blocks of kBlock elements whatever the number of slots. For floating-point sums that fixes the order of operations: a tree inside each block
// (kernels.inl), and the blocks from left to right.
#include "prim/kernels.h"
#include "prim/parallel.h"

namespace gw::prim {
namespace {

constexpr size_t kBlock = 65536;  // of 4 bytes: an eighth of the L2 cache
constexpr double kNsPerElement = 0.1;
size_t blocks_of(size_t n) { return div_ceil(n, kBlock); }

template <class T> constexpr bool kIsFloat = std::is_floating_point_v<T>;
template <class T> bool is_valid(Op op) { return kIsFloat<T> ? op <= Op::Max : op <= Op::Xor; }
// Sums and products of floating-point numbers depend on the order of operations.
template <class T> bool must_be_serial(const Ctx& c, Op op) { return kIsFloat<T> && (c.flags & kStrictOrder) && (op == Op::Add || op == Op::Mul); }

template <class T> T combine(T a, T b, Op op) {
  const T two[2] = {a, b};
  return kernels().of<T>().reduce(two, 2, op);
}
template <class T> T combine_strict(T a, T b, Op op) { return op == Op::Add ? a + b : a * b; }

}  // namespace

template <class T> gwResult reduce(const Ctx& c, const T* in, size_t n, Op op, T init, T* out) {
  if (!out || (n && !in) || !is_valid<T>(op)) return GW_ERROR_INVALID_VALUE;
  Run run(c);
  T result = init;
  if (must_be_serial<T>(c, op)) {
    run.blocks(1, 0, [&](size_t, uint32_t) { for (size_t i = 0; i < n; i++) result = combine_strict(result, in[i], op); });
  } else {
    const ValueKernels<T>& k = kernels().of<T>();
    constexpr size_t kGroup = 1024;  // blocks whose results are kept on the stack: 64 M elements per region
    T partial[kGroup];
    for (size_t first = 0; first < blocks_of(n); first += kGroup) {
      const size_t count = std::min(kGroup, blocks_of(n) - first);
      run.blocks(count, kBlock * kNsPerElement, [&](size_t b, uint32_t) {
        const size_t begin = (first + b) * kBlock;
        partial[b] = k.reduce(in + begin, std::min(kBlock, n - begin), op);
      });
      if (run.result() != GW_OK) return run.result();
      for (size_t b = 0; b < count; b++) result = combine(result, partial[b], op);
    }
  }
  if (run.result() == GW_OK) *out = result;
  return run.result();
}

template <class T> size_t scan_scratch(size_t n) { return Chain<T>::scratch_bytes(blocks_of(n)); }

template <class T> gwResult scan(const Ctx& c, const T* in, T* out, size_t n, Op op, T init, bool exclusive) {
  if ((n && (!in || !out)) || !is_valid<T>(op)) return GW_ERROR_INVALID_VALUE;
  Run run(c);
  if (must_be_serial<T>(c, op)) {
    run.blocks(1, 0, [&](size_t, uint32_t) {
      T sum = init;
      for (size_t i = 0; i < n; i++) {
        const T next = combine_strict(sum, in[i], op);
        out[i] = exclusive ? sum : next;
        sum = next;
      }
    });
    return run.result();
  }
  const ValueKernels<T>& k = kernels().of<T>();
  const size_t blocks = blocks_of(n);
  const bool stream = in != out && use_streaming(c, out, n * sizeof(T));
  if (!kIsFloat<T> && run.slots() == 1) {  // no need to know the sum of a block before its elements are written
    run.blocks(1, 0, [&](size_t, uint32_t) { k.scan(in, out, n, op, init, exclusive, stream); });
  } else {
    Scratch scratch(c);
    Chain<T> chain;
    if (!chain.init(scratch, blocks, init)) return GW_ERROR_INVALID_VALUE;
    run.ascending_blocks(blocks, kBlock * kNsPerElement, [&](size_t b, uint32_t) {
      const size_t begin = b * kBlock, count = std::min(kBlock, n - begin);
      const T sum = k.reduce(in + begin, count, op);  // brings the block into the cache
      const T carry = chain.wait(b);
      chain.publish(b + 1, combine(carry, sum, op));
      k.scan(in + begin, out + begin, count, op, carry, exclusive, stream);
      if (stream) __builtin_ia32_sfence();
    });
  }
  if (stream) __builtin_ia32_sfence();
  return run.result();
}

#define GW_INSTANTIATE(T) \
  template gwResult reduce(const Ctx&, const T*, size_t, Op, T, T*); \
  template size_t scan_scratch<T>(size_t); \
  template gwResult scan(const Ctx&, const T*, T*, size_t, Op, T, bool);
GW_INSTANTIATE(int32_t) GW_INSTANTIATE(uint32_t) GW_INSTANTIATE(int64_t) GW_INSTANTIATE(uint64_t) GW_INSTANTIATE(float) GW_INSTANTIATE(double)

}  // namespace gw::prim
