// Loads, stores and atomic operations.
#include "interp/integer.h"
#include "interp/machine.h"
#include "interp/number.h"

namespace gw::interp {
namespace {

using ptx::AtomicOp;
using ptx::Inst;
using ptx::Mod;
using ptx::Op;
using ptx::Type;

struct Wide { uint64_t word[2]; };   // b128

uint64_t address(const Thread& t, const Step& s) {
  uint64_t offset = t.r[s.index] * s.scale + uint64_t(s.displacement);
  switch (s.wrap) {
    case Step::Wrap::None: break;
    case Step::Wrap::Zero32: offset = uint32_t(offset); break;
    case Step::Wrap::Sign32: offset = uint64_t(int64_t(int32_t(offset))); break;
  }
  return t.r[s.base] + offset;
}

// Other OS threads run other blocks at the same time, so every access is an atomic one of its size: a plain mov on x86.
template <class T> void load(Thread& t, const Step& s) {
  const auto* const p = reinterpret_cast<const T*>(address(t, s));
  if constexpr (std::is_same_v<T, Wide>) {
    t.set<Wide>(s.dest, {{__atomic_load_n(&p->word[0], __ATOMIC_ACQUIRE), __atomic_load_n(&p->word[1], __ATOMIC_ACQUIRE)}});
  } else {
    t.set<T>(s.dest, __atomic_load_n(p, __ATOMIC_ACQUIRE));
  }
}
template <class T> void store(Thread& t, const Step& s) {
  auto* const p = reinterpret_cast<T*>(address(t, s));
  const T v = t.get<T>(s.src[0]);
  if constexpr (std::is_same_v<T, Wide>) {
    __atomic_store_n(&p->word[0], v.word[0], __ATOMIC_RELEASE);
    __atomic_store_n(&p->word[1], v.word[1], __ATOMIC_RELEASE);
  } else {
    __atomic_store_n(p, v, __ATOMIC_RELEASE);
  }
}

template <class T> void copy(Thread& t, const Step& s) { t.set<T>(s.dest, t.get<T>(s.src[0])); }

// ---- atomics ----

template <class T> T updated(AtomicOp op, T old, T v) {
  switch (op) {
    case AtomicOp::And: return old & v;
    case AtomicOp::Or: return old | v;
    case AtomicOp::Xor: return old ^ v;
    case AtomicOp::Add: return integer::add(old, v);
    case AtomicOp::Inc: return old >= v ? T(0) : T(old + 1);
    case AtomicOp::Dec: return old == 0 || old > v ? v : T(old - 1);
    case AtomicOp::Min: return std::min(old, v);
    case AtomicOp::Max: return std::max(old, v);
    case AtomicOp::Exchange: case AtomicOp::CompareSwap: break;
  }
  return v;
}

template <class T> void integer_atomic(Thread& t, const Step& s) {
  auto* const p = reinterpret_cast<T*>(address(t, s));
  const auto op = AtomicOp(s.mode);
  const T v = t.get<T>(s.src[0]);
  T old = 0;
  if (op == AtomicOp::CompareSwap) {
    old = v;
    __atomic_compare_exchange_n(p, &old, t.get<T>(s.src[1]), false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST);
  } else if (op == AtomicOp::Exchange) {
    old = __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST);
  } else if (op == AtomicOp::Add) {
    old = __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST);
  } else {
    old = __atomic_load_n(p, __ATOMIC_RELAXED);
    while (!__atomic_compare_exchange_n(p, &old, updated(op, old, v), true, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED)) {}
  }
  t.set<T>(s.dest, old);
}

// Numbers that are swapped in through their bits. Subnormal numbers are kept, as in generated code.
template <class T> void float_atomic(Thread& t, const Step& s) {
  using Bits = typename Format<T>::Bits;
  auto* const p = reinterpret_cast<Bits*>(address(t, s));
  const auto op = AtomicOp(s.mode);
  const auto v = widen(t.get<T>(s.src[0]));
  Bits old = __atomic_load_n(p, __ATOMIC_RELAXED), next;
  do {
    const auto a = widen(std::bit_cast<T>(old));
    auto r = a + v;
    if (op == AtomicOp::Min) r = v != v || a < v ? a : v;
    if (op == AtomicOp::Max) r = v != v || a > v ? a : v;
    if (op != AtomicOp::Add && r != r) r = v;
    if constexpr (sizeof(T) == 2) next = round_to<T>(r, Rounding::Nearest).bits;
    else next = bits_of(r);
  } while (!__atomic_compare_exchange_n(p, &old, next, true, __ATOMIC_SEQ_CST, __ATOMIC_RELAXED));
  t.set<T>(s.dest, std::bit_cast<T>(old));
}

// atom.cas.b128 and atom.exch.b128. The address must be aligned to 16 bytes, as in PTX.
void wide_atomic(Thread& t, const Step& s) {
  auto* const p = reinterpret_cast<Wide*>(address(t, s));
  const bool is_swap = AtomicOp(s.mode) == AtomicOp::CompareSwap;
  const Wide v = t.get<Wide>(s.src[is_swap ? 1 : 0]);
  Wide old = is_swap ? t.get<Wide>(s.src[0]) : *p;
  bool done;
  do {
    asm volatile("lock cmpxchg16b %1" : "=@ccz"(done), "+m"(*p), "+a"(old.word[0]), "+d"(old.word[1]) : "b"(v.word[0]), "c"(v.word[1]) : "memory");
  } while (!done && !is_swap);
  t.set<Wide>(s.dest, old);
}

Handler atomic_handler(const Inst& inst, Step* s) {
  const AtomicOp op = inst.atomic();
  s->mode = uint8_t(op);
  const bool counts = op == AtomicOp::Inc || op == AtomicOp::Dec;
  if (ptx::is_float(inst.type) && op != AtomicOp::Add && op != AtomicOp::Min && op != AtomicOp::Max && op != AtomicOp::Exchange) return nullptr;
  const Type type = ptx::is_float(inst.type) && op == AtomicOp::Exchange ? ptx::bit_type(ptx::bits(inst.type)) : inst.type;
  switch (type) {
    case Type::B16: case Type::U16: return &integer_atomic<uint16_t>;
    case Type::B32: case Type::U32: return &integer_atomic<uint32_t>;
    case Type::B64: case Type::U64: return &integer_atomic<uint64_t>;
    case Type::S32: return counts ? nullptr : &integer_atomic<int32_t>;
    case Type::S64: return counts ? nullptr : &integer_atomic<int64_t>;
    case Type::F16: return &float_atomic<Half>;
    case Type::F32: return &float_atomic<float>;
    case Type::F64: return &float_atomic<double>;
    case Type::B128: return op == AtomicOp::CompareSwap || op == AtomicOp::Exchange ? &wide_atomic : nullptr;
    default: return nullptr;
  }
}

// Calls f with a value of the type whose bits a register of type t holds; signed ones are extended when they are written.
template <class F> Handler with_bits(Type t, F&& f) {
  if (t == Type::S8) return f(int8_t());
  if (t == Type::S16) return f(int16_t());
  if (t == Type::S32) return f(int32_t());
  switch (ptx::bits(t)) {
    case 1: return f(false);
    case 8: return f(uint8_t());
    case 16: return f(uint16_t());
    case 32: return f(uint32_t());
    case 64: return f(uint64_t());
    default: return f(Wide());
  }
}

void address_value(Thread& t, const Step& s) { t.r[s.dest] = address(t, s); }

void insert(Thread& t, const Step& s) {
  std::memcpy(reinterpret_cast<char*>(&t.r[s.dest]) + s.displacement, &t.r[s.src[0]], s.scale);
}
void extract(Thread& t, const Step& s) {
  uint64_t v[2] = {0, 0};
  std::memcpy(v, reinterpret_cast<const char*>(&t.r[s.src[0]]) + s.displacement, s.scale);
  std::memcpy(&t.r[s.dest], v, s.scale > 8 ? 16 : 8);
}

}  // namespace

Handler memory_handler(const Inst& inst, Step* s) {
  if (inst.op == Op::Atom || inst.op == Op::Red) return atomic_handler(inst, s);
  if (inst.op == Op::Ld) return with_bits(inst.type, []<class T>(T) -> Handler { return &load<T>; });
  return with_bits(inst.type, []<class T>(T) -> Handler { return &store<T>; });
}

Handler copy_handler(Type t) {
  return with_bits(t, []<class T>(T) -> Handler { return &copy<T>; });
}
Handler memory_address_handler() { return &address_value; }
Handler insert_handler() { return &insert; }
Handler extract_handler() { return &extract; }

}  // namespace gw::interp
