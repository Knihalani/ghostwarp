// dense.h - matrix kernels: GEMM above and below fp32, linear layers, convolution, attention, activations. FROZEN CONTRACT. Module: dense.
//
// Rules for every function
//   - Runs on the ghostwarp pool. Called from outside a region it uses all slots; called inside a region it runs on that slot alone. Calls from several host
//     threads, and launches, take turns: every function that uses scratch memory or opens a region holds rt::Lead from beginning to end.
//   - Touches no byte outside the described operands, not even to read: they may be NumPy arrays or mapped files. Memory it packed itself, and scratch, may be
//     over-read.
//   - No allocation, no locks: shared workspace comes from the caller, per-slot packing buffers from the slot's scratch memory.
//   - Errors are returned, never thrown. Strides are in elements. Outputs must not overlap inputs: BAD_ARG.
//   - Reentrant. The result does not depend on the number of slots, the chunking or the ISA tier, except under the contracts that say so below.
#pragma once
#include <cstddef>
#include <cstdint>

#include "ghostwarp.h"

#pragma GCC visibility push(default)
namespace gw::dense {

enum class Dtype : uint8_t { F32, F64, F16, BF16, S32, S8, U8 };
enum class Contract : uint8_t {
  EXACT,               // C(i,j) accumulates k = 0..K-1 in order with the given Rounding: bit-identical to the scalar loop
  FP32_FAITHFUL_BF16X3, // operands split into 3 bf16 parts, products summed on AMX: normwise error like fp32 with a different summation order
  FP32_FAITHFUL_INT8,  // int8 digits scaled per (row, K chunk), outliers added in fp64; blocks with too many outliers use BF16X3. Same normwise error
  BF16X2, BF16,        // operands rounded to 2 or 1 bf16 parts
};
enum class Accum : uint8_t { INTO_C, SUM_THEN_ADD };  // EXACT: accumulate in C's old value, or sum from 0 and add beta*C at the end
enum class Rounding : uint8_t { FMA, MUL_ADD };       // EXACT: one or two roundings per step; must match the source kernel
enum class Tier : uint8_t { GENERIC, AVX2, AVX512, AMX };
enum class Status : int { OK = 0, BAD_ARG, WORKSPACE_TOO_SMALL, UNSUPPORTED, FAULT, NOT_IMPLEMENTED };
gwResult to_result(Status s);

struct Mat { const void* p; int64_t rs, cs; };        // element (i,j) at p + i*rs + j*cs
struct MatW { void* p; int64_t rs, cs; };
struct Term { Mat m; float coef; };
struct Sink { MatW m; float coef; };
struct SrcSum { uint32_t n; Term t[8]; };             // operand = sum coef_i * X_i, formed while packing (Strassen, residual sums)
struct DstSum { uint32_t n; Sink t[8]; };             // every finished block is added to each target
inline SrcSum src(const void* p, int64_t rs, int64_t cs) { SrcSum s{}; s.n = 1; s.t[0] = {{p, rs, cs}, 1.0f}; return s; }
inline DstSum dst(void* p, int64_t rs, int64_t cs) { DstSum s{}; s.n = 1; s.t[0] = {{p, rs, cs}, 1.0f}; return s; }

// An operand converted once and reused. Storage is the caller's; immutable after pack(), shareable between threads. The layout is private to
// the module and may change between versions: do not persist it.
struct PackedMatrix {
  void* data = nullptr; size_t bytes = 0;
  int64_t rows = 0, cols = 0;
  Dtype src = Dtype::F32; Contract contract = Contract::EXACT; bool is_a = false;
  Tier tier = Tier::GENERIC;
  uint64_t opaque[12] = {};
};
size_t packed_bytes(bool is_a, int64_t rows, int64_t cols, Dtype src, Contract c);
Status pack(PackedMatrix* out, void* storage, size_t storage_bytes, bool is_a, int64_t rows, int64_t cols, const SrcSum& x, Dtype src, Contract c);

// Called once per finished block, on the slot that computed it, while the block is in L1 and before it is stored. m, n <= 32; `block` is row-major with
// 32 elements per row. Returns true if it stored the result itself. Blocks arrive in no particular order.
using EpilogueFn = bool (*)(void* ctx, float* block, int64_t i, int64_t j, int32_t m, int32_t n);

// C = epilogue(alpha * A * B + beta * C), A is M x K, B is K x N.
struct GemmDesc {
  int64_t M = 0, N = 0, K = 0;
  Dtype in = Dtype::F32, out = Dtype::F32;
  Contract contract = Contract::EXACT;
  Accum accum = Accum::SUM_THEN_ADD;
  Rounding rounding = Rounding::FMA;
  SrcSum A{}, B{};
  const PackedMatrix *pA = nullptr, *pB = nullptr;    // override the sources
  DstSum C{};
  double alpha = 1, beta = 0;                         // beta == 0: C is not read. EXACT with INTO_C requires alpha == 1
  EpilogueFn epilogue = nullptr; void* epilogue_ctx = nullptr;
  uint8_t strassen_levels = 0;                        // needs GW_CONTRACT_ALGEBRAIC from the caller; ignored under EXACT
};
struct Report { Tier tier; Contract used; uint32_t blocks, fallback_blocks; };
size_t gemm_workspace(const GemmDesc& d);             // bytes, 64-byte aligned; 2 MB pages help (rt::ScratchLease)
Status gemm(const GemmDesc& d, void* workspace, size_t workspace_bytes, Report* r = nullptr);
double gemm_estimate_ns(const GemmDesc& d);           // all slots, for the planner

// count independent small products with constant strides between them (elements). EXACT only.
struct BatchDesc { int32_t m, n, k; Rounding rounding; Accum accum; float beta; const float *A, *B; float* C; int64_t lda, ldb, ldc, strideA, strideB, strideC, count; };
Status gemm_batch(const BatchDesc& d);

// Exact products mod 2^32.
Status gemm_u32(int64_t M, int64_t N, int64_t K, const uint32_t* A, int64_t rsA, int64_t csA, const uint32_t* B, int64_t rsB, int64_t csB, uint32_t* C, int64_t rsC, int64_t csC, bool add, void* workspace, size_t workspace_bytes);
size_t gemm_u32_workspace(int64_t M, int64_t N, int64_t K);

// y[batch x O] = epilogue(x[batch x K] * W^T * scale + bias)
struct QuantRow { float scale; int32_t zero; };        // u8 activation a = round(x / scale) + zero, one per batch row
void quantize_u8(const float* x, int64_t n, uint8_t* out, QuantRow* q);
Status pack_weights_s8(PackedMatrix* out, void* storage, size_t storage_bytes, int64_t O, int64_t K, const int8_t* w, int64_t ldw, const float* scale, const float* bias);
size_t packed_weights_s8_bytes(int64_t O, int64_t K);
Status linear_bf16(const PackedMatrix& W, const uint16_t* x, int64_t ldx, float* y, int64_t ldy, int64_t batch, EpilogueFn e, void* e_ctx);
Status linear_u8s8(const PackedMatrix& W, const uint8_t* x, int64_t ldx, const QuantRow* q, float* y, int64_t ldy, int64_t batch, EpilogueFn e, void* e_ctx);

// NHWC, weights OIHW as f32 (packed with pack_conv). EXACT for f32 input; bf16 and u8 variants by `in`.
struct ConvDesc { int64_t ic, oc, kh, kw, sh, sw, ph, pw, dh, dw, groups; Dtype in; Contract contract; };
size_t packed_conv_bytes(const ConvDesc& d);
Status pack_conv(PackedMatrix* out, void* storage, size_t storage_bytes, const ConvDesc& d, const float* w, const float* bias);
size_t conv2d_workspace(const ConvDesc& d, int64_t H, int64_t W);
Status conv2d(const ConvDesc& d, const PackedMatrix& W, const void* src, int64_t N, int64_t H, int64_t Wd, float* dst, void* workspace, size_t workspace_bytes, EpilogueFn e, void* e_ctx);

// Attention over a bf16 key/value cache in tile layout.
struct KVCache { int64_t heads, d, cap; void* data; size_t bytes; };
size_t kv_bytes(int64_t heads, int64_t d, int64_t cap);
Status kv_append(KVCache& kv, int64_t head, int64_t pos, const float* k, const float* v);
struct AttnDesc { int64_t qheads, kvheads, d, m, n; float scale; bool causal; const float* mask; };  // m queries over the first n positions
Status attention(const AttnDesc& a, const KVCache& kv, const float* q, int64_t ldq, float* out, int64_t ldo);

// Whole-array operations on the calling thread. Errors: max 2 ulp for exp/tanh/silu/gelu against the exact function of the f32 input.
void exp_f32(const float* x, float* y, int64_t n);
void tanh_f32(const float* x, float* y, int64_t n);
void silu_f32(const float* x, float* y, int64_t n);
void gelu_erf_f32(const float* x, float* y, int64_t n);
void gelu_tanh_f32(const float* x, float* y, int64_t n);
void softmax_f32(const float* x, float* y, int64_t n);
void rmsnorm_f32(const float* x, const float* g, float* y, int64_t n, float eps);
void layernorm_f32(const float* x, const float* g, const float* b, float* y, int64_t n, float eps);

}  // namespace gw::dense
#pragma GCC visibility pop
