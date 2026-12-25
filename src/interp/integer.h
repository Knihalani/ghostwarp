// integer.h - what the integer instructions compute, one C++ function each. Written from the pseudo code of the PTX manual, not from the lowering:
// the two are tested against each other.
#pragma once
#include <algorithm>
#include <bit>
#include <cstdint>
#include <limits>
#include <type_traits>

namespace gw::interp::integer {

template <class T> using U = std::make_unsigned_t<T>;
template <class T> inline constexpr unsigned kBits = 8 * sizeof(T);
// Signed for signed T: the double width, and enough for exact sums.
template <class T> using Wide = std::conditional_t<std::is_signed_v<T>, __int128, unsigned __int128>;

// Arithmetic wraps. uint64_t avoids the promotion of 16-bit types to int, whose overflow is undefined.
template <class T> T add(T a, T b) { return T(uint64_t(a) + uint64_t(b)); }
template <class T> T sub(T a, T b) { return T(uint64_t(a) - uint64_t(b)); }
template <class T> T mul_lo(T a, T b) { return T(uint64_t(a) * uint64_t(b)); }
template <class T> T mul_hi(T a, T b) { return T((Wide<T>(a) * Wide<T>(b)) >> kBits<T>); }
template <class R, class T> R mul_wide(T a, T b) { return R(uint64_t(R(a)) * uint64_t(R(b))); }
template <class T> T mad_lo(T a, T b, T c) { return add(mul_lo(a, b), c); }
template <class T> T mad_hi(T a, T b, T c) { return add(mul_hi(a, b), c); }
template <class R, class T> R mad_wide(T a, T b, R c) { return add(mul_wide<R, T>(a, b), c); }

inline int32_t saturate(int64_t v) { return int32_t(std::clamp<int64_t>(v, INT32_MIN, INT32_MAX)); }
inline int32_t add_sat(int32_t a, int32_t b) { return saturate(int64_t(a) + b); }
inline int32_t sub_sat(int32_t a, int32_t b) { return saturate(int64_t(a) - b); }
inline int32_t mad_hi_sat(int32_t a, int32_t b, int32_t c) { return saturate(int64_t(mul_hi(a, b)) + c); }

// 24-bit operands: bits [47..16] or [31..0] of the 48-bit product.
template <class T> int64_t low24(T v) { return std::is_signed_v<T> ? int64_t(int32_t(uint32_t(v) << 8) >> 8) : int64_t(uint32_t(v) & 0xffffff); }
template <class T> T mul24_lo(T a, T b) { return T(low24(a) * low24(b)); }
template <class T> T mul24_hi(T a, T b) { return T((low24(a) * low24(b)) >> 16); }
template <class T> T mad24_lo(T a, T b, T c) { return add(mul24_lo(a, b), c); }
template <class T> T mad24_hi(T a, T b, T c) { return add(mul24_hi(a, b), c); }
inline int32_t mad24_hi_sat(int32_t a, int32_t b, int32_t c) { return saturate(int64_t(mul24_hi(a, b)) + c); }

template <class T> T sad(T a, T b, T c) { return add(c, a < b ? sub(b, a) : sub(a, b)); }

// Division by zero gives all ones, the remainder the dividend. INT_MIN / -1 wraps.
template <class T> T div(T a, T b) {
  if (b == 0) return T(-1);
  if (std::is_signed_v<T> && b == T(-1)) return T(0 - uint64_t(a));
  return T(a / b);
}
template <class T> T rem(T a, T b) {
  if (b == 0) return a;
  if (std::is_signed_v<T> && b == T(-1)) return 0;
  return T(a % b);
}
template <class T> T abs(T a) { return std::is_signed_v<T> && a < 0 ? T(0 - uint64_t(a)) : a; }
template <class T> T neg(T a) { return T(0 - uint64_t(a)); }
template <class T> T min(T a, T b) { return a < b ? a : b; }
template <class T> T max(T a, T b) { return a < b ? b : a; }
template <class T> T min_relu(T a, T b) { return std::max<T>(min(a, b), 0); }
template <class T> T max_relu(T a, T b) { return std::max<T>(max(a, b), 0); }

// Two halves at a time.
template <class T, T (*F)(T, T)> uint32_t on_halves(uint32_t a, uint32_t b) {
  return uint32_t(uint16_t(F(T(a), T(b)))) | uint32_t(uint16_t(F(T(a >> 16), T(b >> 16)))) << 16;
}

// ---- bits ----

template <class T> uint32_t popc(T a) { return uint32_t(std::popcount(a)); }
template <class T> uint32_t clz(T a) { return uint32_t(std::countl_zero(a)); }
template <class T> uint32_t bfind(T a) {
  const U<T> v = a < 0 ? U<T>(~a) : U<T>(a);
  return v ? kBits<T> - 1 - uint32_t(std::countl_zero(v)) : ~0u;
}
template <class T> uint32_t bfind_shift(T a) {
  const uint32_t d = bfind(a);
  return d == ~0u ? d : kBits<T> - 1 - d;
}
template <class T> T brev(T a) {
  T r = 0;
  for (unsigned i = 0; i < kBits<T>; i++) r |= T(a >> i & 1) << (kBits<T> - 1 - i);
  return r;
}
inline uint32_t fns(uint32_t mask, uint32_t base, int32_t offset) {
  if (base > 31) return ~0u;
  if (offset == 0) return mask >> base & 1 ? base : ~0u;
  int64_t count = offset > 0 ? int64_t(offset) - 1 : -int64_t(offset) - 1;
  for (int pos = int(base); pos >= 0 && pos < 32; pos += offset > 0 ? 1 : -1) {
    if ((mask >> pos & 1) && count-- == 0) return uint32_t(pos);
  }
  return ~0u;
}
template <class T> T bfe(T a, uint32_t b, uint32_t c) {
  const int msb = int(kBits<T>) - 1, pos = int(b & 0xff), len = int(c & 0xff);
  const U<T> v = U<T>(a);
  const bool sign = std::is_signed_v<T> && len && (v >> std::min(pos + len - 1, msb) & 1);
  U<T> d = 0;
  for (int i = 0; i <= msb; i++) d |= U<T>(i < len && pos + i <= msb ? v >> (pos + i) & 1 : sign) << i;
  return T(d);
}
template <class T> T bfi(T a, T b, uint32_t c, uint32_t d) {
  const int msb = int(kBits<T>) - 1, pos = int(c & 0xff), len = int(d & 0xff);
  for (int i = 0; i < len && pos + i <= msb; i++) b = T((b & ~(T(1) << (pos + i))) | (a >> i & 1) << (pos + i));
  return b;
}
template <bool Clamp> uint32_t bmsk(uint32_t a, uint32_t b) {
  if (Clamp && a >= 32) return 0;
  const uint32_t from = a & 31, width = Clamp ? b : b & 31;
  return width >= 32 ? ~0u << from : ((1u << width) - 1) << from;
}
template <class T, bool Clamp> T szext(T a, uint32_t b) {
  if (Clamp && b >= 32) return a;
  const uint32_t n = b & 31;
  if (n == 0) return 0;
  return std::is_signed_v<T> ? T(int32_t(uint32_t(a) << (32 - n)) >> (32 - n)) : T(uint32_t(a) << (32 - n) >> (32 - n));
}
template <class A, class B> uint32_t dp4a(uint32_t a, uint32_t b, uint32_t c) {
  for (int i = 0; i < 4; i++) c += uint32_t(int32_t(A(a >> 8 * i)) * int32_t(B(b >> 8 * i)));
  return c;
}
template <class A, class B, int First> uint32_t dp2a(uint32_t a, uint32_t b, uint32_t c) {
  for (int i = 0; i < 2; i++) c += uint32_t(int32_t(A(a >> 16 * i)) * int32_t(B(b >> 8 * (First + i))));
  return c;
}
template <bool High> uint64_t clmad(uint64_t a, uint64_t b, uint64_t c) {
  unsigned __int128 product = 0;
  for (int i = 0; i < 64; i++) if (a >> i & 1) product ^= static_cast<unsigned __int128>(b) << i;
  return uint64_t(High ? product >> 64 : product) ^ c;
}

// ---- logic and shifts ----

template <class T> T bit_and(T a, T b) { return a & b; }
template <class T> T bit_or(T a, T b) { return a | b; }
template <class T> T bit_xor(T a, T b) { return a ^ b; }
template <class T> T bit_not(T a) { return T(~a); }
inline bool logical_not(bool a) { return !a; }
template <class T> T cnot(T a) { return a == 0; }
template <class T> T shl(T a, uint32_t b) { return b >= kBits<T> ? T(0) : T(uint64_t(a) << b); }
template <class T> T shr(T a, uint32_t b) { return T(a >> std::min(b, kBits<T> - 1) >> (b >= kBits<T>)); }
template <bool Left, bool Clamp> uint32_t shf(uint32_t a, uint32_t b, uint32_t c) {
  const uint32_t n = Clamp ? std::min(c, 32u) : c & 31;
  const uint64_t both = uint64_t(b) << 32 | a;
  return uint32_t(Left ? both << n >> 32 : both >> n);
}
inline uint32_t lop3(uint32_t a, uint32_t b, uint32_t c, uint32_t lut) {
  uint32_t r = 0;
  for (int i = 0; i < 32; i++) r |= (lut >> ((a >> i & 1) << 2 | (b >> i & 1) << 1 | (c >> i & 1)) & 1) << i;
  return r;
}
inline uint32_t prmt(uint32_t a, uint32_t b, uint32_t c) {
  const uint64_t source = uint64_t(b) << 32 | a;
  uint32_t r = 0;
  for (int i = 0; i < 4; i++) {
    const uint32_t select = c >> 4 * i & 15;
    const uint8_t byte = uint8_t(source >> 8 * (select & 7));
    r |= uint32_t(select & 8 ? uint8_t(int8_t(byte) >> 7) : byte) << 8 * i;
  }
  return r;
}
// The modes of prmt: which source byte goes into d.b0 .. d.b3 for each value of c[1:0], as in the manual's table (written there from b3 to b0).
enum class PrmtMode : uint8_t { F4e, B4e, Rc8, Ecl, Ecr, Rc16 };
template <PrmtMode M> uint32_t prmt_mode(uint32_t a, uint32_t b, uint32_t c) {
  static constexpr uint8_t kTable[6][4][4] = {
      {{3, 2, 1, 0}, {4, 3, 2, 1}, {5, 4, 3, 2}, {6, 5, 4, 3}},
      {{5, 6, 7, 0}, {6, 7, 0, 1}, {7, 0, 1, 2}, {0, 1, 2, 3}},
      {{0, 0, 0, 0}, {1, 1, 1, 1}, {2, 2, 2, 2}, {3, 3, 3, 3}},
      {{3, 2, 1, 0}, {3, 2, 1, 1}, {3, 2, 2, 2}, {3, 3, 3, 3}},
      {{0, 0, 0, 0}, {1, 1, 1, 0}, {2, 2, 1, 0}, {3, 2, 1, 0}},
      {{1, 0, 1, 0}, {3, 2, 3, 2}, {1, 0, 1, 0}, {3, 2, 3, 2}},
  };
  const uint64_t source = uint64_t(b) << 32 | a;
  uint32_t r = 0;
  for (int i = 0; i < 4; i++) r |= uint32_t(uint8_t(source >> 8 * kTable[int(M)][c & 3][3 - i])) << 8 * i;
  return r;
}

template <class To, class From> To resize(From v) { return To(v); }
template <class T> T select(T a, T b, bool p) { return p ? a : b; }
template <class T> T select_sign(T a, T b, int32_t c) { return c >= 0 ? a : b; }

}  // namespace gw::interp::integer
