// product.h - matrix products over several semirings that keep the order of the source loop. Private to lift.
//
// Element (i, j) sees exactly the steps of the scalar loop over k, in the same order and with the same roundings; only i and j are vectorised, blocked and
// threaded. So the result is bit-identical. The accumulator starts from the old content of C or from a constant, never from a private zero.
//
// Only plain data and C headers: included by files that are compiled for a higher instruction set, see base/cpu.h.
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace gw::lift {

// What one step does with the accumulator c and the pair (a, b).
enum class Semiring : uint8_t {
  Fused,                                   // c = fma(a, b, c)
  Rounded,                                 // c = c + a * b with two roundings; integers: modulo 2^32
  MinPlus, MaxPlus,                        // c = min(c, a + b): PTX minimum for floats, signed for integers
  MinPlusX, MinPlusC, MaxPlusX, MaxPlusC,  // floats, spelled with a comparison, s = a + b: X is s < c ? s : c, C is c < s ? c : s
};
enum class Element : uint8_t { F32, F64, I32, I8, U8, I16, U16 };
constexpr int bytes_of(Element e) { return e == Element::F64 ? 8 : e == Element::F32 || e == Element::I32 ? 4 : e == Element::I8 || e == Element::U8 ? 1 : 2; }

struct Matrix {                            // element (i, j) at p + i * rs + j * cs, all in bytes
  char* p;
  int64_t rs, cs;
  Element type;                            // of operands: converted to the type of the accumulator, exactly
};
struct Product {                           // C = start + A * B, A is M x K, B is K x N
  Semiring op;
  bool keep;                               // start from C, else from the constant
  bool negate;                             // -A
  int64_t M, N, K;
  Matrix A, B, C;                          // C: F32, F64 or I32
  union { float f32; double f64; int32_t i32; } start;
};

constexpr int64_t kProductRows = 336;      // most rows per call: a multiple of all micro-kernel heights
constexpr size_t kProductWorkspace = 1200000 / 64 * 64;  // bytes per call, 64-byte aligned
// Rows [first, last) of C. last - first <= kProductRows. No allocation.
void product_baseline(const Product& p, int64_t first, int64_t last, void* workspace);
void product_avx512(const Product& p, int64_t first, int64_t last, void* workspace);

}  // namespace gw::lift
