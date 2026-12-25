#include "ptx/types.h"

#include "base/status.h"

namespace gw::ptx {
namespace {

using C = TypeClass;
constexpr TypeInfo kTypes[] = {
    {"none", 0, C::None, Type::None},
    {"pred", 1, C::Pred, Type::Pred},
    {"b8", 8, C::Bits, Type::B8},
    {"b16", 16, C::Bits, Type::B16},
    {"b32", 32, C::Bits, Type::B32},
    {"b64", 64, C::Bits, Type::B64},
    {"b128", 128, C::Bits, Type::B128},
    {"u8", 8, C::Unsigned, Type::U8},
    {"u16", 16, C::Unsigned, Type::U16},
    {"u32", 32, C::Unsigned, Type::U32},
    {"u64", 64, C::Unsigned, Type::U64},
    {"s8", 8, C::Signed, Type::S8},
    {"s16", 16, C::Signed, Type::S16},
    {"s32", 32, C::Signed, Type::S32},
    {"s64", 64, C::Signed, Type::S64},
    {"f16", 16, C::Float, Type::F16},
    {"bf16", 16, C::Float, Type::BF16},
    {"f32", 32, C::Float, Type::F32},
    {"f64", 64, C::Float, Type::F64},
    {"u8x4", 32, C::Unsigned, Type::U8},
    {"s8x4", 32, C::Signed, Type::S8},
    {"u16x2", 32, C::Unsigned, Type::U16},
    {"s16x2", 32, C::Signed, Type::S16},
    {"f16x2", 32, C::Float, Type::F16},
    {"bf16x2", 32, C::Float, Type::BF16},
    {"f32x2", 64, C::Float, Type::F32},
};
static_assert(sizeof kTypes / sizeof kTypes[0] == size_t(kTypeCount));

Type by_width(unsigned bits, Type b8, Type b16, Type b32, Type b64) {
  switch (bits) {
    case 8: return b8;
    case 16: return b16;
    case 32: return b32;
    case 64: return b64;
  }
  GW_CHECK_INTERNAL(!"width of an integer type");
}

}  // namespace

const TypeInfo& info(Type t) { return kTypes[size_t(t)]; }

Type bit_type(unsigned bits) { return bits == 128 ? Type::B128 : by_width(bits, Type::B8, Type::B16, Type::B32, Type::B64); }
Type unsigned_type(unsigned bits) { return by_width(bits, Type::U8, Type::U16, Type::U32, Type::U64); }
Type signed_type(unsigned bits) { return by_width(bits, Type::S8, Type::S16, Type::S32, Type::S64); }
Type wide_type(Type t) { return is_signed(t) ? signed_type(2 * bits(t)) : unsigned_type(2 * bits(t)); }

std::string_view name(Space s) {
  switch (s) {
    case Space::Generic: return "generic";
    case Space::Const: return "const";
    case Space::Global: return "global";
    case Space::Local: return "local";
    case Space::Param: return "param";
    case Space::Shared: return "shared";
    case Space::Reg: return "reg";
  }
  return "?";
}

}  // namespace gw::ptx
