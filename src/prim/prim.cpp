// Stub. Prototypes: scratchpad mathprim/{sort,fft,prim}.
#include "ghostwarp/prim.h"

namespace gw::prim {
constexpr gwResult kTodo = GW_ERROR_NOT_IMPLEMENTED;

template <class T> gwResult reduce(const Ctx&, const T*, size_t, Op, T, T*) { return kTodo; }
template <class T> size_t scan_scratch(size_t) { return 0; }
template <class T> gwResult scan(const Ctx&, const T*, T*, size_t, Op, T, bool) { return kTodo; }
template <class T> gwResult compress(const Ctx&, const T*, const uint8_t*, T*, size_t, size_t*) { return kTodo; }
template <class T> gwResult partition(const Ctx&, const T*, const uint8_t*, T*, size_t, size_t*) { return kTodo; }
template <class K> gwResult sort_keys(const Ctx&, K*, K*, size_t, int, int, bool) { return kTodo; }
template <class K, class V> gwResult sort_pairs(const Ctx&, K*, V*, K*, V*, size_t, int, int, bool) { return kTodo; }
template <class T> gwResult topk(const Ctx&, const T*, size_t, uint32_t, T*, uint32_t*) { return kTodo; }
template <class T> gwResult histogram_even(const Ctx&, const T*, size_t, T, T, uint32_t, uint32_t*) { return kTodo; }
template <class T> gwResult transpose(const Ctx&, const T*, size_t, T*, size_t, size_t, size_t) { return kTodo; }
size_t select_scratch(size_t) { return 0; }
size_t sort_scratch(size_t, size_t, size_t) { return 0; }
size_t topk_scratch(size_t, uint32_t) { return 0; }
gwResult histogram_u8(const Ctx&, const uint8_t*, size_t, uint32_t*) { return kTodo; }
gwResult histogram_index(const Ctx&, const uint32_t*, size_t, uint32_t, uint32_t*) { return kTodo; }
size_t histogram_scratch(uint32_t) { return 0; }
size_t sell_bytes(const CsrView&, uint32_t) { return 0; }
gwResult csr_to_sell(const Ctx&, const CsrView&, uint32_t, void*, size_t, SellView*) { return kTodo; }
gwResult spmv(const Ctx&, const CsrView&, const float*, float*, float, float) { return kTodo; }
gwResult spmv(const Ctx&, const SellView&, const float*, float*, float, float) { return kTodo; }
gwResult rng_bits(const Ctx&, Philox, uint64_t, uint32_t*, size_t) { return kTodo; }
gwResult rng_uniform(const Ctx&, Philox, uint64_t, float*, size_t) { return kTodo; }
gwResult rng_normal(const Ctx&, Philox, uint64_t, float*, size_t) { return kTodo; }
gwResult fft_plan(FftPlan**, uint32_t, const int64_t*, FftType, int64_t, int64_t, int64_t, int64_t, int64_t) { return kTodo; }
void fft_destroy(FftPlan*) {}
size_t fft_scratch(const FftPlan*) { return 0; }
gwResult fft_exec(const Ctx&, const FftPlan*, const void*, void*, bool) { return kTodo; }
double estimate_ns(const char*, size_t, size_t) { return -1; }

// The set of instantiations is part of the contract (prim.h).
#define GW_VALUE(T) \
  template gwResult reduce(const Ctx&, const T*, size_t, Op, T, T*); \
  template size_t scan_scratch<T>(size_t); \
  template gwResult scan(const Ctx&, const T*, T*, size_t, Op, T, bool); \
  template gwResult compress(const Ctx&, const T*, const uint8_t*, T*, size_t, size_t*); \
  template gwResult partition(const Ctx&, const T*, const uint8_t*, T*, size_t, size_t*); \
  template gwResult topk(const Ctx&, const T*, size_t, uint32_t, T*, uint32_t*); \
  template gwResult histogram_even(const Ctx&, const T*, size_t, T, T, uint32_t, uint32_t*); \
  template gwResult transpose(const Ctx&, const T*, size_t, T*, size_t, size_t, size_t);
#define GW_KEY(K) \
  template gwResult sort_keys(const Ctx&, K*, K*, size_t, int, int, bool); \
  template gwResult sort_pairs(const Ctx&, K*, uint32_t*, K*, uint32_t*, size_t, int, int, bool); \
  template gwResult sort_pairs(const Ctx&, K*, uint64_t*, K*, uint64_t*, size_t, int, int, bool);
GW_VALUE(int32_t) GW_VALUE(uint32_t) GW_VALUE(int64_t) GW_VALUE(uint64_t) GW_VALUE(float) GW_VALUE(double)
GW_KEY(uint8_t) GW_KEY(uint16_t) GW_KEY(int32_t) GW_KEY(uint32_t) GW_KEY(int64_t) GW_KEY(uint64_t) GW_KEY(float) GW_KEY(double)
}  // namespace gw::prim
