// types.h - PTX types and state spaces. Private to src/ptx and src/interp.
#pragma once
#include <cstdint>
#include <string_view>

namespace gw::ptx {

enum class Type : uint8_t {
  None, Pred,
  B8, B16, B32, B64, B128,
  U8, U16, U32, U64,
  S8, S16, S32, S64,
  F16, BF16, F32, F64,
  U8x4, S8x4, U16x2, S16x2, F16x2, BF16x2, F32x2,  // packed: several elements in one register
};
inline constexpr int kTypeCount = int(Type::F32x2) + 1;

enum class TypeClass : uint8_t { None, Pred, Bits, Unsigned, Signed, Float };

struct TypeInfo {
  std::string_view name;
  uint8_t bits;                      // of the whole value; a predicate has 1
  TypeClass cls;                     // of one element
  Type element;                      // the type itself unless it is packed
};

const TypeInfo& info(Type t);

inline unsigned bits(Type t) { return info(t).bits; }
inline unsigned bytes(Type t) { return (info(t).bits + 7) / 8; }
inline std::string_view name(Type t) { return info(t).name; }
inline bool is_float(Type t) { return info(t).cls == TypeClass::Float; }
inline bool is_signed(Type t) { return info(t).cls == TypeClass::Signed; }
inline Type element(Type t) { return info(t).element; }
inline bool is_packed(Type t) { return element(t) != t; }
inline unsigned lanes(Type t) { return is_packed(t) ? bits(t) / bits(element(t)) : 1; }

// The untyped, unsigned or signed type of a given width.
Type bit_type(unsigned bits);
Type unsigned_type(unsigned bits);
Type signed_type(unsigned bits);
// The type of the double-width result of mul.wide: s16 -> s32, u32 -> u64.
Type wide_type(Type t);

enum class Space : uint8_t { Generic, Const, Global, Local, Param, Shared, Reg };
std::string_view name(Space s);

constexpr uint64_t align_up(uint64_t v, uint64_t align) { return (v + align - 1) / align * align; }

}  // namespace gw::ptx
