#include "ptx/opcodes.h"

#include <array>
#include <string>
#include <unordered_map>

#include "base/status.h"

namespace gw::ptx {
namespace {

struct ModName {
  std::string_view text;
  Mod mod;
};
constexpr ModName kMods[] = {
    {"rn", Mod::Rn}, {"rna", Mod::Rna}, {"rz", Mod::Rz}, {"rm", Mod::Rm}, {"rp", Mod::Rp},
    {"rni", Mod::Rni}, {"rzi", Mod::Rzi}, {"rmi", Mod::Rmi}, {"rpi", Mod::Rpi},
    {"ftz", Mod::Ftz}, {"noftz", Mod::Noftz}, {"sat", Mod::Sat}, {"cc", Mod::Cc}, {"NaN", Mod::NaN},
    {"lo", Mod::Lo}, {"hi", Mod::Hi}, {"wide", Mod::Wide}, {"approx", Mod::Approx}, {"full", Mod::Full},
    {"xorsign", Mod::Xorsign}, {"abs", Mod::Abs}, {"relu", Mod::Relu}, {"pzo", Mod::Pzo}, {"satfinite", Mod::Satfinite},
    {"po", Mod::Po}, {"shr7", Mod::Shr7}, {"shr15", Mod::Shr15},
    {"eq", Mod::Eq}, {"ne", Mod::Ne}, {"lt", Mod::Lt}, {"le", Mod::Le}, {"gt", Mod::Gt}, {"ge", Mod::Ge},
    {"ls", Mod::Ls}, {"hs", Mod::Hs}, {"equ", Mod::Equ}, {"neu", Mod::Neu}, {"ltu", Mod::Ltu}, {"leu", Mod::Leu},
    {"gtu", Mod::Gtu}, {"geu", Mod::Geu}, {"num", Mod::Num}, {"nan", Mod::Nan},
    {"and", Mod::And}, {"or", Mod::Or}, {"xor", Mod::Xor}, {"add", Mod::Add}, {"inc", Mod::Inc}, {"dec", Mod::Dec},
    {"min", Mod::Min}, {"max", Mod::Max}, {"exch", Mod::Exch}, {"cas", Mod::Cas}, {"popc", Mod::Popc},
    {"finite", Mod::Finite}, {"infinite", Mod::Infinite}, {"number", Mod::Number}, {"notanumber", Mod::Notanumber},
    {"normal", Mod::Normal}, {"subnormal", Mod::Subnormal},
    {"shiftamt", Mod::Shiftamt}, {"l", Mod::Left}, {"r", Mod::Right}, {"clamp", Mod::Clamp}, {"wrap", Mod::Wrap},
    {"f4e", Mod::F4e}, {"b4e", Mod::B4e}, {"rc8", Mod::Rc8}, {"ecl", Mod::Ecl}, {"ecr", Mod::Ecr}, {"rc16", Mod::Rc16},
    {"sync", Mod::Sync}, {"arrive", Mod::Arrive}, {"red", Mod::Reduce}, {"up", Mod::Up}, {"down", Mod::Down},
    {"bfly", Mod::Bfly}, {"idx", Mod::Idx}, {"all", Mod::All}, {"any", Mod::Any}, {"uni", Mod::Uni}, {"ballot", Mod::Ballot},
    {"weak", Mod::Weak}, {"volatile", Mod::Volatile}, {"relaxed", Mod::Relaxed}, {"acquire", Mod::Acquire},
    {"release", Mod::Release}, {"acq_rel", Mod::AcqRel}, {"sc", Mod::Sc}, {"cta", Mod::ScopeCta},
    {"cluster", Mod::ScopeCluster}, {"gpu", Mod::ScopeGpu}, {"sys", Mod::ScopeSys}, {"gl", Mod::ScopeGl},
    {"const", Mod::Const}, {"global", Mod::Global}, {"local", Mod::Local}, {"param", Mod::Param},
    {"param::entry", Mod::ParamEntry}, {"param::func", Mod::ParamFunc}, {"shared", Mod::Shared}, {"shared::cta", Mod::Shared},
    {"v2", Mod::V2}, {"v4", Mod::V4}, {"v8", Mod::V8}, {"to", Mod::To},
    {"ca", Mod::Hint}, {"cg", Mod::Hint}, {"cs", Mod::Hint}, {"lu", Mod::Hint}, {"cv", Mod::Hint}, {"wb", Mod::Hint},
    {"wt", Mod::Hint}, {"L1", Mod::Hint}, {"L2", Mod::Hint}, {"unified", Mod::Hint}, {"proxy::readonly", Mod::Hint}, {"nc", Mod::Nc}, {"aligned", Mod::Aligned},
};

// One row per opcode. Operand counts include the destination; `d|p` and `{a, b}` count as one operand. A type list with a '/'
// describes instructions with two types: the ones before the slash are accepted first, the ones behind it second.
struct Row {
  std::string_view name;
  Op op;
  uint8_t min, max;
  const char* mods;
  const char* types;
};
#define ROUNDING "rn rna rz rm rp "
#define COMPARE "eq ne lt le gt ge lo ls hi hs equ neu ltu leu gtu geu num nan and or xor "
#define SPACES "const global local param param::entry param::func shared "
#define SCOPES "cta cluster gpu sys "
#define HINTS "ca nc aligned "
#define INTS "u16 u32 u64 s16 s32 s64 "
#define SMALL "u8 s8 b8 "
#define BITS "b16 b32 b64 "
#define FLOATS "f16 bf16 f32 f64 "
#define WORDS "u32 s32"
constexpr Row kRows[] = {
    {"add", Op::Add, 3, 3, ROUNDING "ftz sat cc", INTS FLOATS "u16x2 s16x2 f16x2 bf16x2 f32x2 / f16 bf16"},
    {"sub", Op::Sub, 3, 3, ROUNDING "ftz sat cc", INTS FLOATS "u16x2 s16x2 f16x2 bf16x2 f32x2 / f16 bf16"},
    {"mul", Op::Mul, 3, 3, ROUNDING "ftz sat lo hi wide", INTS FLOATS "f16x2 bf16x2 f32x2"},
    {"mad", Op::Mad, 4, 4, ROUNDING "ftz sat lo hi wide cc", INTS "f32 f64"},
    {"mul24", Op::Mul24, 3, 3, "lo hi", "u32 s32"},
    {"mad24", Op::Mad24, 4, 4, "lo hi sat", "u32 s32"},
    {"sad", Op::Sad, 4, 4, "", INTS},
    {"div", Op::Div, 3, 3, ROUNDING "ftz sat approx full", INTS "f32 f64"},
    {"rem", Op::Rem, 3, 3, "", INTS},
    {"abs", Op::Abs, 2, 2, "ftz", INTS FLOATS "f16x2 bf16x2"},
    {"neg", Op::Neg, 2, 2, "ftz", INTS FLOATS "f16x2 bf16x2"},
    {"min", Op::Min, 3, 4, "ftz NaN xorsign abs relu", INTS FLOATS "u16x2 s16x2 f16x2 bf16x2"},
    {"max", Op::Max, 3, 4, "ftz NaN xorsign abs relu", INTS FLOATS "u16x2 s16x2 f16x2 bf16x2"},
    {"popc", Op::Popc, 2, 2, "", "b32 b64"},
    {"clz", Op::Clz, 2, 2, "", "b32 b64"},
    {"bfind", Op::Bfind, 2, 2, "shiftamt", "u32 u64 s32 s64"},
    {"fns", Op::Fns, 4, 4, "", "b32"},
    {"brev", Op::Brev, 2, 2, "", "b32 b64"},
    {"bfe", Op::Bfe, 4, 4, "", "u32 u64 s32 s64"},
    {"bfi", Op::Bfi, 5, 5, "", "b32 b64"},
    {"bmsk", Op::Bmsk, 3, 3, "clamp wrap", "b32"},
    {"szext", Op::Szext, 3, 3, "clamp wrap", "u32 s32"},
    {"dp4a", Op::Dp4a, 4, 4, "", "u32 s32 / u32 s32"},
    {"dp2a", Op::Dp2a, 4, 4, "lo hi", "u32 s32 / u32 s32"},
    {"clmad", Op::Clmad, 4, 4, "lo hi", "u64"},
    {"addc", Op::Addc, 3, 3, "cc", "u32 s32 u64 s64"},
    {"subc", Op::Subc, 3, 3, "cc", "u32 s32 u64 s64"},
    {"madc", Op::Madc, 4, 4, "cc lo hi", "u32 s32 u64 s64"},

    {"testp", Op::Testp, 2, 2, "finite infinite number notanumber normal subnormal", "f32 f64"},
    {"copysign", Op::Copysign, 3, 3, "", "f32 f64"},
    {"fma", Op::Fma, 4, 4, ROUNDING "ftz sat relu", FLOATS "f16x2 bf16x2 f32x2 / f16 bf16"},
    {"rcp", Op::Rcp, 2, 2, ROUNDING "ftz approx", "f32 f64"},
    {"sqrt", Op::Sqrt, 2, 2, ROUNDING "ftz approx", "f32 f64"},
    {"rsqrt", Op::Rsqrt, 2, 2, "ftz approx", "f32 f64"},
    {"sin", Op::Sin, 2, 2, "ftz approx", "f32"},
    {"cos", Op::Cos, 2, 2, "ftz approx", "f32"},
    {"lg2", Op::Lg2, 2, 2, "ftz approx", "f32"},
    {"ex2", Op::Ex2, 2, 2, "ftz approx", "f16 f16x2 f32 bf16 bf16x2"},
    {"tanh", Op::Tanh, 2, 2, "ftz approx", "f16 f16x2 f32 bf16 bf16x2"},

    {"set", Op::Set, 3, 4, COMPARE "ftz", "b32 u32 s32 f32 f16 / " BITS INTS "f32 f64 f16"},
    {"setp", Op::Setp, 3, 4, COMPARE "ftz", BITS INTS FLOATS "f16x2 bf16x2"},
    {"selp", Op::Selp, 4, 4, "", BITS INTS "f32 f64 f16 bf16"},
    {"slct", Op::Slct, 4, 4, "ftz", BITS INTS "f32 f64 / s32 f32"},

    {"and", Op::And, 3, 3, "", "pred " BITS},
    {"or", Op::Or, 3, 3, "", "pred " BITS},
    {"xor", Op::Xor, 3, 3, "", "pred " BITS},
    {"not", Op::Not, 2, 2, "", "pred " BITS},
    {"cnot", Op::Cnot, 2, 2, "", BITS},
    {"lop3", Op::Lop3, 5, 6, "and or", "b32"},
    {"shf", Op::Shf, 4, 4, "l r clamp wrap", "b32"},
    {"shl", Op::Shl, 3, 3, "", BITS},
    {"shr", Op::Shr, 3, 3, "", BITS INTS},
    {"prmt", Op::Prmt, 4, 4, "f4e b4e rc8 ecl ecr rc16", "b32"},

    {"mov", Op::Mov, 2, 2, "v2 v4", "pred b8 b128 " BITS INTS FLOATS},
    {"ld", Op::Ld, 2, 3, SPACES SCOPES HINTS "weak volatile relaxed acquire v2 v4 v8", SMALL "b128 " BITS INTS FLOATS},
    {"ldu", Op::Ld, 2, 3, SPACES HINTS "v2 v4 v8", SMALL "b128 " BITS INTS FLOATS},
    {"st", Op::St, 2, 3, SPACES SCOPES HINTS "weak volatile relaxed release v2 v4 v8", SMALL "b128 " BITS INTS FLOATS},
    {"isspacep", Op::Isspacep, 2, 2, "const global local param shared", ""},
    {"cvta", Op::Cvta, 2, 2, "const global local param shared to", "u32 u64"},
    {"cvt", Op::Cvt, 2, 3, ROUNDING "rni rzi rmi rpi ftz sat relu pzo satfinite",
     SMALL INTS FLOATS "f16x2 bf16x2 / " SMALL INTS FLOATS},

    {"bra", Op::Bra, 1, 1, "uni", ""},
    {"brx", Op::Brx, 2, 2, "idx uni", ""},
    {"call", Op::Call, 1, 4, "uni", ""},
    {"ret", Op::Ret, 0, 0, "uni", ""},
    {"exit", Op::Exit, 0, 0, "", ""},

    {"bar", Op::Bar, 1, 4, "cta sync arrive red popc and or aligned", "u32 pred"},
    {"barrier", Op::Bar, 1, 4, "cta sync arrive red popc and or aligned", "u32 pred"},
    {"bar.warp", Op::BarWarpSync, 1, 1, "sync", ""},
    {"fence", Op::Fence, 0, 0, "sc acq_rel acquire release " SCOPES, ""},
    {"membar", Op::Membar, 0, 0, "gl " SCOPES, ""},
    {"atom", Op::Atom, 3, 5, "relaxed acquire release acq_rel global shared noftz ca and or xor add inc dec min max exch cas " SCOPES,
     "b16 u32 s32 b32 u64 s64 b64 b128 f16 f32 f64"},
    {"red", Op::Red, 2, 3, "relaxed release global shared noftz ca and or xor add inc dec min max " SCOPES,
     "u32 s32 b32 u64 s64 b64 f16 f32 f64"},
    {"shfl", Op::Shfl, 4, 5, "sync up down bfly idx", "b32"},
    {"vote", Op::Vote, 2, 3, "sync all any uni ballot", "pred b32"},
    {"match", Op::Match, 3, 3, "sync all any", "b32 b64"},
    {"activemask", Op::Activemask, 1, 1, "", "b32"},
    {"redux", Op::Redux, 3, 3, "sync add min max and or xor abs NaN", "u32 s32 b32 f32"},

    {"stacksave", Op::StackSave, 1, 1, "", "u32 u64"},
    {"stackrestore", Op::StackRestore, 1, 1, "", "u32 u64"},
    {"alloca", Op::Alloca, 2, 3, "", "u32 u64"},

    {"trap", Op::Trap, 0, 0, "", ""},

    // The types are dtype.atype.btype, for vset atype.btype.
    {"vadd", Op::Video, 3, 4, "sat add min max", WORDS " / " WORDS},
    {"vsub", Op::Video, 3, 4, "sat add min max", WORDS " / " WORDS},
    {"vabsdiff", Op::Video, 3, 4, "sat add min max", WORDS " / " WORDS},
    {"vmin", Op::Video, 3, 4, "sat add min max", WORDS " / " WORDS},
    {"vmax", Op::Video, 3, 4, "sat add min max", WORDS " / " WORDS},
    {"vshl", Op::Video, 3, 4, "sat clamp wrap add min max", WORDS " / " WORDS},
    {"vshr", Op::Video, 3, 4, "sat clamp wrap add min max", WORDS " / " WORDS},
    {"vmad", Op::Video, 4, 4, "po sat shr7 shr15", WORDS " / " WORDS},
    {"vset", Op::Video, 3, 4, "eq ne lt le gt ge add min max", WORDS " / " WORDS},
    {"vadd2", Op::Video, 4, 4, "sat add", WORDS " / " WORDS},
    {"vsub2", Op::Video, 4, 4, "sat add", WORDS " / " WORDS},
    {"vavrg2", Op::Video, 4, 4, "sat add", WORDS " / " WORDS},
    {"vabsdiff2", Op::Video, 4, 4, "sat add", WORDS " / " WORDS},
    {"vmin2", Op::Video, 4, 4, "sat add", WORDS " / " WORDS},
    {"vmax2", Op::Video, 4, 4, "sat add", WORDS " / " WORDS},
    {"vset2", Op::Video, 4, 4, "eq ne lt le gt ge add", WORDS " / " WORDS},
    {"vadd4", Op::Video, 4, 4, "sat add", WORDS " / " WORDS},
    {"vsub4", Op::Video, 4, 4, "sat add", WORDS " / " WORDS},
    {"vavrg4", Op::Video, 4, 4, "sat add", WORDS " / " WORDS},
    {"vabsdiff4", Op::Video, 4, 4, "sat add", WORDS " / " WORDS},
    {"vmin4", Op::Video, 4, 4, "sat add", WORDS " / " WORDS},
    {"vmax4", Op::Video, 4, 4, "sat add", WORDS " / " WORDS},
    {"vset4", Op::Video, 4, 4, "eq ne lt le gt ge add", WORDS " / " WORDS},

    // No observable effect on a CPU.
    {"prefetch", Op::Hint, 1, 1, SPACES HINTS, "*"},
    {"prefetchu", Op::Hint, 1, 1, SPACES HINTS, "*"},
    {"discard", Op::Hint, 2, 2, SPACES HINTS, "*"},
    {"applypriority", Op::Hint, 2, 2, SPACES HINTS, "*"},
    {"nanosleep", Op::Hint, 1, 1, "", "u32"},
    {"pmevent", Op::Hint, 1, 1, "", ""},
    {"brkpt", Op::Hint, 0, 0, "", ""},
};

// Opcodes whose operand 0 is not a register to write.
constexpr bool writes_operand0(Op op) {
  switch (op) {
    case Op::Unsupported: case Op::St: case Op::Hint: case Op::Bra: case Op::Brx: case Op::Call: case Op::Ret: case Op::Exit:
    case Op::BarWarpSync: case Op::Fence: case Op::Membar: case Op::Red: case Op::StackRestore: case Op::Trap: return false;
    case Op::Bar: return false;      // decided by .red, see parser.cpp
    default: return true;
  }
}

template <class F> void for_each_word(std::string_view list, F&& f) {
  size_t at = 0;
  while ((at = list.find_first_not_of(' ', at)) != list.npos) {
    size_t end = list.find(' ', at);
    if (end == list.npos) end = list.size();
    f(list.substr(at, end - at));
    at = end;
  }
}

TypeSet type_set(std::string_view list) {
  TypeSet set = 0;
  for_each_word(list, [&](std::string_view word) {
    if (word == "*") { set = ~TypeSet(0); return; }
    const Type t = find_type(word);
    GW_CHECK_INTERNAL(t != Type::None);
    set |= type_bit(t);
  });
  return set;
}

OpInfo decode(const Row& row) {
  OpInfo r;
  r.name = row.name, r.op = row.op, r.min_operands = row.min, r.max_operands = row.max;
  r.has_dest = writes_operand0(row.op);
  for_each_word(row.mods, [&](std::string_view word) {
    Mod m;
    GW_CHECK_INTERNAL(find_mod(word, &m));
    r.mods.add(m);
  });
  const std::string_view types = row.types;
  const size_t slash = types.find('/');
  r.types = type_set(types.substr(0, slash));
  if (slash != types.npos) r.types2 = type_set(types.substr(slash + 1));
  return r;
}

struct Tables {
  std::unordered_map<std::string_view, Mod> mods;
  std::unordered_map<std::string_view, Type> types;
};
const Tables& tables() {
  static const Tables t = [] {
    Tables r;
    for (const ModName& m : kMods) r.mods.emplace(m.text, m.mod);
    for (int i = 1; i < kTypeCount; i++) r.types.emplace(name(Type(i)), Type(i));
    return r;
  }();
  return t;
}

const std::array<OpInfo, std::size(kRows)>& rows() {
  static const auto table = [] {
    std::array<OpInfo, std::size(kRows)> r;
    for (size_t i = 0; i < r.size(); i++) r[i] = decode(kRows[i]);
    return r;
  }();
  return table;
}

}  // namespace

bool find_mod(std::string_view text, Mod* out) {
  // .L1::evict_last, .L2::cache_hint, .L2::128B: where to cache, never what to compute
  if (text.starts_with("L1::") || text.starts_with("L2::")) return *out = Mod::Hint, true;
  const auto& map = tables().mods;
  const auto it = map.find(text);
  if (it == map.end()) return false;
  *out = it->second;
  return true;
}

Type find_type(std::string_view text) {
  const auto& map = tables().types;
  const auto it = map.find(text);
  return it == map.end() ? Type::None : it->second;
}

const OpInfo* find_opcode(std::string_view name) {
  static const auto map = [] {
    std::unordered_map<std::string_view, const OpInfo*> m;
    for (const OpInfo& r : rows()) m.emplace(r.name, &r);
    return m;
  }();
  const auto it = map.find(name);
  return it == map.end() ? nullptr : it->second;
}

const OpInfo& opcode_info(Op op) {
  static const auto by_op = [] {
    std::array<OpInfo, 256> t{};
    t.fill(OpInfo{.name = "unsupported"});
    for (size_t i = rows().size(); i-- > 0;) t[size_t(rows()[i].op)] = rows()[i];
    return t;
  }();
  return by_op[size_t(op)];
}

}  // namespace gw::ptx
