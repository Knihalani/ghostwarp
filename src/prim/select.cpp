// select.cpp - compress, partition, topk.
#include <limits>
#include <utility>

#include "prim/kernels.h"
#include "prim/parallel.h"

namespace gw::prim {
namespace {

constexpr size_t kBlock = 65536;
size_t blocks_of(size_t n) { return div_ceil(n, kBlock); }

}  // namespace

// ---- compress and partition --------------------------------------------------------------------------------------------------------------------------------------

size_t select_scratch(size_t n) { return std::max(Chain<size_t>::scratch_bytes(blocks_of(n)), scratch_for<size_t>(blocks_of(n) + 1)); }

template <class T> gwResult compress(const Ctx& c, const T* in, const uint8_t* flags, T* out, size_t n, size_t* kept) {
  if (!kept || (n && (!in || !flags || !out))) return GW_ERROR_INVALID_VALUE;
  Run run(c);
  const Kernels& k = kernels();
  const size_t blocks = blocks_of(n);
  Scratch scratch(c);
  Chain<size_t> chain;  // number of elements kept so far
  if (!chain.init(scratch, blocks, 0)) return GW_ERROR_INVALID_VALUE;
  run.ascending_blocks(blocks, kBlock * 0.15, [&](size_t b, uint32_t) {
    const size_t begin = b * kBlock, count = std::min(kBlock, n - begin);
    const size_t here = k.count_flags(flags + begin, count);
    const size_t before = chain.wait(b);
    chain.publish(b + 1, before + here);
    k.of<T>().split(in + begin, flags + begin, count, out + before, nullptr);
  });
  if (run.result() == GW_OK) *kept = chain.last(blocks);
  return run.result();
}

// Two passes: where the rest starts is known only when all flags have been counted.
template <class T> gwResult partition(const Ctx& c, const T* in, const uint8_t* flags, T* out, size_t n, size_t* kept) {
  if (!kept || (n && (!in || !flags || !out))) return GW_ERROR_INVALID_VALUE;
  Run run(c);
  const Kernels& k = kernels();
  const size_t blocks = blocks_of(n);
  Scratch scratch(c);
  size_t* before = scratch.take<size_t>(blocks + 1);  // number of elements kept in earlier blocks
  if (!before) return GW_ERROR_INVALID_VALUE;
  run.blocks(blocks, kBlock * 0.03, [&](size_t b, uint32_t) { before[b] = k.count_flags(flags + b * kBlock, std::min(kBlock, n - b * kBlock)); });
  if (run.result() != GW_OK) return run.result();
  size_t total = 0;
  for (size_t b = 0; b < blocks; b++) total += std::exchange(before[b], total);
  run.blocks(blocks, kBlock * 0.2, [&](size_t b, uint32_t) {
    const size_t begin = b * kBlock;
    k.of<T>().split(in + begin, flags + begin, std::min(kBlock, n - begin), out + before[b], out + total + (begin - before[b]));
  });
  if (run.result() == GW_OK) *kept = total;
  return run.result();
}

// ---- topk ----------------------------------------------------------------------------------------------------------------------------------------------------------
//
// Every slot collects candidates that are not worse than the k-th best it has seen, in a buffer several times larger than k. When the buffer is full it is
// cut down to the best k, and the threshold rises.

namespace {

struct alignas(kCacheLine) Candidates {
  void* images;
  uint32_t* indices;
  size_t count;
  bool full;            // at least k elements seen: (image, index) of the k-th best follow
  int64_t limit_image;
  uint32_t limit_index;
};
size_t candidate_room(uint32_t k) { return std::max<size_t>(4 * size_t(k), 1024) + 16; }

template <class I> struct Candidate { I image; uint32_t index; };
template <class I> bool better(const Candidate<I>& a, const Candidate<I>& b) { return a.image != b.image ? a.image > b.image : a.index < b.index; }

// Keeps the best k, unordered.
template <class I> void shrink(Candidates* s, uint32_t k, Candidate<I>* temporary) {
  I* images = static_cast<I*>(s->images);
  for (size_t i = 0; i < s->count; i++) temporary[i] = {images[i], s->indices[i]};
  std::nth_element(temporary, temporary + k - 1, temporary + s->count, better<I>);
  for (uint32_t i = 0; i < k; i++) {
    images[i] = temporary[i].image;
    s->indices[i] = temporary[i].index;
  }
  s->count = k;
  s->full = true;
  s->limit_image = temporary[k - 1].image;
  s->limit_index = temporary[k - 1].index;
}

}  // namespace

size_t topk_scratch(size_t n, uint32_t k) {
  const size_t room = candidate_room(k), slots = rt::num_slots();
  return scratch_for<Candidates>(slots) + slots * (scratch_for<int64_t>(room) + scratch_for<uint32_t>(room) + scratch_for<Candidate<int64_t>>(room)) +
         scratch_for<Candidate<int64_t>>(slots * room);
}

template <class T> gwResult topk(const Ctx& c, const T* in, size_t n, uint32_t k, T* val, uint32_t* idx) {
  using I = typename ValueKernels<T>::Image;
  if (k > n || (k && (!in || !val || !idx))) return GW_ERROR_INVALID_VALUE;
  if (n > (uint64_t(1) << 32)) return GW_ERROR_NOT_SUPPORTED;  // indices have 32 bits
  if (k == 0) return GW_OK;
  Run run(c);
  const ValueKernels<T>& kernel = kernels().of<T>();
  const size_t room = candidate_room(k);
  // One set of candidates per slot that can take part: inside a region that is the current one only.
  const uint32_t slots = run.slots();
  Scratch scratch(c);
  Candidates* sets = scratch.take<Candidates>(slots);
  if (!sets) return GW_ERROR_INVALID_VALUE;
  Candidate<I>* temporaries[rt::kMaxSlots];
  for (uint32_t s = 0; s < slots; s++) {
    sets[s] = {scratch.take<I>(room), scratch.take<uint32_t>(room), 0, false, 0, 0};
    temporaries[s] = scratch.take<Candidate<I>>(room);
  }
  Candidate<I>* all = scratch.take<Candidate<I>>(slots * room);
  if (!all) return GW_ERROR_INVALID_VALUE;

  run.blocks(blocks_of(n), kBlock * 0.1, [&](size_t b, uint32_t slot) {
    const size_t mine = run.index_of(slot);
    Candidates& s = sets[mine];
    const size_t begin = b * kBlock, end = std::min(n, begin + kBlock);
    for (size_t i = begin; i < end;) {
      I least = std::numeric_limits<I>::min();
      if (s.full) {
        least = I(s.limit_image);
        if (s.limit_index < i) {  // an equal element that comes later is worse
          if (least == std::numeric_limits<I>::max()) break;
          least++;
        }
      }
      i += kernel.select_at_least(in + i, end - i, least, uint32_t(i), static_cast<I*>(s.images), s.indices, room, &s.count);
      if (i < end) shrink<I>(&s, k, temporaries[mine]);
    }
  });
  if (run.result() != GW_OK) return run.result();

  size_t count = 0;
  for (uint32_t s = 0; s < slots; s++)
    for (size_t i = 0; i < sets[s].count; i++) all[count++] = {static_cast<I*>(sets[s].images)[i], sets[s].indices[i]};
  std::nth_element(all, all + k - 1, all + count, better<I>);
  std::sort(all, all + k, better<I>);
  for (uint32_t i = 0; i < k; i++) {
    val[i] = in[all[i].index];
    idx[i] = all[i].index;
  }
  return GW_OK;
}

#define GW_INSTANTIATE(T) \
  template gwResult compress(const Ctx&, const T*, const uint8_t*, T*, size_t, size_t*); \
  template gwResult partition(const Ctx&, const T*, const uint8_t*, T*, size_t, size_t*); \
  template gwResult topk(const Ctx&, const T*, size_t, uint32_t, T*, uint32_t*);
GW_INSTANTIATE(int32_t) GW_INSTANTIATE(uint32_t) GW_INSTANTIATE(int64_t) GW_INSTANTIATE(uint64_t) GW_INSTANTIATE(float) GW_INSTANTIATE(double)

}  // namespace gw::prim
