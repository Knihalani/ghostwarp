// prim.h - parallel primitives: reduce, scan, sort, select, histogram, sparse, random numbers, FFT. FROZEN CONTRACT. Module: mathprim.
//
// Rules for every function
//   - Runs on the ghostwarp pool; inside a region it runs on that slot alone. No allocation on the hot path: temporary memory is Ctx::scratch, sized by
//     *_scratch() functions (0 is a legal answer). Calls from several host threads, and launches, take turns: rt::Lead is held for the whole call.
//   - Touches no byte outside the described arrays, not even to read.
//   - Errors are returned: GW_OK, GW_ERROR_INVALID_VALUE (bad argument or too little scratch), GW_ERROR_NOT_SUPPORTED.
//   - Integer results are exact. Floating-point sums: with kStrictOrder the left-to-right sum; otherwise a fixed tree that depends on n only, never on the
//     number of slots, so runs are reproducible.
//   - In-place use (in == out) only where stated.
//   - T: int32_t, uint32_t, int64_t, uint64_t, float, double; K adds uint8_t and uint16_t; V: any trivially copyable type of 4 or 8 bytes. Explicitly
//     instantiated in the library.
#pragma once
#include <cstddef>
#include <cstdint>

#include "ghostwarp.h"

#pragma GCC visibility push(default)
namespace gw::prim {

enum Flags : uint32_t { kStrictOrder = 1, kSerial = 2, kNoStreaming = 4 };
struct Ctx { void* scratch = nullptr; size_t scratch_bytes = 0; uint32_t flags = 0; };
enum class Op : uint8_t { Add, Mul, Min, Max, And, Or, Xor };

template <class T> gwResult reduce(const Ctx&, const T* in, size_t n, Op op, T init, T* out);
template <class T> size_t scan_scratch(size_t n);
template <class T> gwResult scan(const Ctx&, const T* in, T* out, size_t n, Op op, T init, bool exclusive);  // in == out allowed

size_t select_scratch(size_t n);
template <class T> gwResult compress(const Ctx&, const T* in, const uint8_t* flags, T* out, size_t n, size_t* kept);   // stable; out has room for n
template <class T> gwResult partition(const Ctx&, const T* in, const uint8_t* flags, T* out, size_t n, size_t* kept);  // kept first, both parts stable

// Stable. Compares bits [bit_lo, bit_hi) of the key's order-preserving image. tmp has room for n; the result is in keys / vals.
template <class K> gwResult sort_keys(const Ctx&, K* keys, K* tmp, size_t n, int bit_lo, int bit_hi, bool descending);
template <class K, class V> gwResult sort_pairs(const Ctx&, K* keys, V* vals, K* tmp_keys, V* tmp_vals, size_t n, int bit_lo, int bit_hi, bool descending);
size_t sort_scratch(size_t n, size_t key_bytes, size_t value_bytes);

template <class T> gwResult topk(const Ctx&, const T* in, size_t n, uint32_t k, T* val, uint32_t* idx);  // largest first, ties by lower index; NaN last
size_t topk_scratch(size_t n, uint32_t k);

gwResult histogram_u8(const Ctx&, const uint8_t* in, size_t n, uint32_t out[256]);
template <class T> gwResult histogram_even(const Ctx&, const T* in, size_t n, T lo, T hi, uint32_t bins, uint32_t* out);  // out of range is dropped
gwResult histogram_index(const Ctx&, const uint32_t* bin, size_t n, uint32_t bins, uint32_t* out);                        // adds to out; bin >= bins is dropped
size_t histogram_scratch(uint32_t bins);

template <class T> gwResult transpose(const Ctx&, const T* in, size_t ld_in, T* out, size_t ld_out, size_t rows, size_t cols);  // out[c*ld_out + r]

struct CsrView { int64_t rows, cols; const int32_t *rowptr, *col; const float* val; };
struct SellView { int64_t rows; const int64_t* chunk_off; const int32_t *col, *perm; const float* val; };  // 16 rows per chunk, column-major, perm -1 = padding
size_t sell_bytes(const CsrView& a, uint32_t sigma);
gwResult csr_to_sell(const Ctx&, const CsrView& a, uint32_t sigma, void* mem, size_t mem_bytes, SellView* out);
gwResult spmv(const Ctx&, const CsrView& a, const float* x, float* y, float alpha, float beta);  // y = alpha*A*x + beta*y
gwResult spmv(const Ctx&, const SellView& a, const float* x, float* y, float alpha, float beta);

struct Philox { uint64_t key = 0, counter_hi = 0; };                    // Philox4x32-10; word w of the stream does not depend on how it is cut up
gwResult rng_bits(const Ctx&, Philox g, uint64_t first_word, uint32_t* out, size_t n);
gwResult rng_uniform(const Ctx&, Philox g, uint64_t first_word, float* out, size_t n);  // (w >> 8) * 2^-24, in [0,1)
gwResult rng_normal(const Ctx&, Philox g, uint64_t first_word, float* out, size_t n);   // Box-Muller on consecutive pairs; first_word even

// cuFFT conventions: unnormalised, sign -1 forward, interleaved complex, advanced layout.
enum class FftType : uint8_t { C2C, R2C, C2R, Z2Z, D2Z, Z2D };
struct FftPlan;
gwResult fft_plan(FftPlan** out, uint32_t rank, const int64_t* n, FftType type, int64_t istride, int64_t idist, int64_t ostride, int64_t odist, int64_t batch);
void fft_destroy(FftPlan* p);
size_t fft_scratch(const FftPlan* p);
gwResult fft_exec(const Ctx&, const FftPlan* p, const void* in, void* out, bool inverse);  // plan immutable, shareable; in == out allowed when layouts match

// Expected wall time with all slots, for the planner. op: "sort_keys", "scan", ... ; negative if unknown.
double estimate_ns(const char* op, size_t n, size_t element_bytes);

}  // namespace gw::prim
#pragma GCC visibility pop
