// See program.h.
#include "lift/program.h"

#include <algorithm>
#include <bit>

#include "base/cpu.h"

namespace gw::lift {

static Instruction blank(Code code) {
  Instruction o{};
  o.code = code;
  o.a = o.b = o.c = -1;
  o.bytes = 4;
  return o;
}
int Program::push(const Instruction& o, const std::vector<std::pair<int, int64_t>>& outer, int slot) {
  code_.push_back(o);
  outer_strides_.push_back(outer);
  slots_.push_back(slot);
  return int(code_.size()) - 1;
}
int Program::constant_register(uint32_t bits) {
  Instruction o = blank(Code::Const);
  o.bits = bits;
  return push(o);
}
int Program::apply(Code code, int a, int b, int c) {
  Instruction o = blank(code);
  o.a = a, o.b = b, o.c = c;
  return push(o);
}
bool Program::is_plain_load(int reg, int bytes) const {
  const Instruction& o = code_[size_t(reg)];
  return o.code == Code::Load && o.bytes == bytes && o.step == bytes;
}
bool Program::is_product_of_loads(int reg, int& a, int& b) const {
  const Instruction& o = code_[size_t(reg)];
  a = o.a, b = o.b;
  return o.code == Code::FMul && is_plain_load(a, 4) && is_plain_load(b, 4);
}
bool Program::has_streams() const {
  return std::any_of(code_.begin(), code_.end(), [](const Instruction& o) { return o.code == Code::Load; });
}
double Program::ns_per_element() const {
  double ns = 0;
  for (const Instruction& o : code_) switch (o.code) {
      case Code::Const: case Code::Outer: case Code::Input: break;
      case Code::LoadAt: ns += 1.5; break;
      case Code::FDiv: case Code::Sqrt: ns += 0.3; break;
      case Code::Floor: ns += (o.step & (o.step - 1)) ? 3 : 0.6; break;
      case Code::PolyInt: case Code::PolyAtLeastZero: case Code::PolyIsZero: case Code::PolyFloat: ns += 0.3 + 0.3 * o.terms; break;
      default: ns += 0.04;
    }
  return ns;
}

int Program::load(E e) {
  const LoadRef l = load_ref(e);
  if (size_of(e) > 4) refuse("64-bit data in an elementwise expression");
  Instruction o = blank(Code::Load);
  o.bytes = uint8_t(size_of(e));
  o.sign_extend = e->aux == 2;
  std::vector<int> allowed = outer_;
  allowed.push_back(axis_);
  if (!linear(l.addr, allowed)) {  // a table lookup
    o.code = Code::LoadAt;
    polynomial(l.addr, o, true);
    return push(o, {}, l.slot);
  }
  o.k = l.addr.constant_term();
  o.step = stride(l.addr, axis_);
  std::vector<std::pair<int, int64_t>> outer;
  for (size_t i = 0; i < outer_.size(); i++)
    if (const int64_t c = stride(l.addr, outer_[i])) outer.push_back({int(i), c});
  return push(o, outer, l.slot);
}
// The register of an integer symbol. If `exact`, its value must be recoverable from 32 bits.
int Program::integer_symbol(int s, bool exact) {
  const Symbol S = symbol_info(s);
  const bool fits = S.lo >= 0 ? S.hi < (Int128(1) << 32) : S.lo >= -(Int128(1) << 31) && S.hi < (Int128(1) << 31);
  if (exact && !fits) refuse("a wide integer in an elementwise expression");
  if (S.k == SymbolKind::Atom) return add(S.e);
  if (const auto it = known_symbols_.find(s); it != known_symbols_.end()) return it->second;
  Instruction o = blank(Code::Outer);
  if (S.k == SymbolKind::Quotient) {
    o.code = Code::Floor;
    o.step = S.d;
    polynomial(S.P, o, true);
  } else {
    const auto at = std::find(outer_.begin(), outer_.end(), s);
    if (at == outer_.end()) refuse("an integer in an elementwise expression that is no function of the index");
    o.aux = int(at - outer_.begin());
  }
  return known_symbols_[s] = push(o);
}
void Program::polynomial(const Poly& p, Instruction& o, bool exact) {
  if (exact) {
    const Bounds r = range(p);
    if (!r.known() || r.hi >= (Int128(1) << 62) || r.lo <= -(Int128(1) << 62)) refuse("a wide integer in an elementwise expression");
  }
  std::vector<Term> terms;  // the registers they need may push terms of their own first
  for (const auto& t : p.terms) {
    if (!t.first) { o.k += t.second; continue; }
    if (!exact && t.second % (int64_t(1) << 32) == 0) continue;  // only the low half matters
    Term m{t.second, {-1, -1, -1, -1}, {}, 0};
    int used = 0;
    for (int i = 0; i < 4 && factor(t.first, i); i++) {
      const int s = factor(t.first, i);
      if (s == axis_) { m.power++; continue; }
      m.reg[used] = integer_symbol(s, exact);
      m.zero_extend[used++] = symbol_info(s).lo >= 0;
    }
    terms.push_back(m);
  }
  o.first_term = uint32_t(terms_.size());
  o.terms = uint32_t(terms.size());
  terms_.insert(terms_.end(), terms.begin(), terms.end());
}
// 8- and 16-bit logic: compilers narrow `x >> 4` to the width of x. Computed in 32 bits from operands that are right in their low bits, then extended the way the
// rest of the expression expects it: like the atom of this value, whose bounds say signed or unsigned.
int Program::narrow(E e) {
  const int bits = bits_of(e->ty);
  const auto operand = [this](E x) {
    if (x->k != Kind::Int || sole(x) != x) return add(sole(x));
    Instruction o = blank(Code::PolyInt);
    polynomial(x->p, o, false);
    return push(o);
  };
  Code code;
  switch (e->op) {
    case Op::IAnd: code = Code::And; break;
    case Op::IOr: code = Code::Or; break;
    case Op::IXor: code = Code::IXor; break;
    case Op::IShl: code = Code::IShl; break;
    case Op::ILShr: code = Code::ILShr; break;
    default: refuse("a narrow operation in an elementwise expression");
  }
  const int mask = constant_register((1u << bits) - 1);
  int a = operand(e->a[0]);
  const int b = apply(Code::And, operand(e->a[1]), mask);
  if (code == Code::ILShr) a = apply(Code::And, a, mask);
  const int r = apply(code, a, b);
  if (range(poly_of(e)).lo >= 0) return apply(Code::And, r, mask);
  const int shift = constant_register(uint32_t(32 - bits));
  return apply(Code::IAShr, apply(Code::IShl, r, shift), shift);
}
int Program::add_operation(E e) {
  if (e->ty == Ty::F64 || (is_float(e->ty) && e->ty != Ty::F32)) refuse("double or half precision in an elementwise expression");
  if (!is_float(e->ty) && bits_of(e->ty) < 32) return narrow(e);
  if (e->ty == Ty::I64) {  // the low half of these does not depend on the high halves of the operands
    const Bounds v = e->op == Op::ILShr ? range(poly_of(e->a[0])) : Bounds{0, 0}, n = e->op == Op::ILShr || e->op == Op::IShl ? range(poly_of(e->a[1])) : Bounds{0, 0};
    const bool low = e->op == Op::IAnd || e->op == Op::IOr || e->op == Op::IXor || ((e->op == Op::IShl || e->op == Op::ILShr) && n.lo >= 0 && n.hi < 32);
    if (!low || v.lo < 0 || v.hi >= (Int128(1) << 32)) refuse("a 64-bit operation in an elementwise expression");
  }
  for (E x : e->a)
    if (is_float(x->ty) && x->ty != Ty::F32) refuse("double or half precision in an elementwise expression");
  Code code;
  switch (e->op) {
    case Op::FAdd: code = Code::FAdd; break;
    case Op::FSub: code = Code::FSub; break;
    case Op::FMul: code = Code::FMul; break;
    case Op::FDiv: code = Code::FDiv; break;
    case Op::FMin: code = Code::FMin; break;
    case Op::FMax: code = Code::FMax; break;
    case Op::Fma: code = Code::Fma; break;
    case Op::FNeg: code = Code::FNeg; break;
    case Op::FAbs: code = Code::FAbs; break;
    case Op::Sqrt: code = Code::Sqrt; break;
    case Op::IMin: code = Code::IMin; break;
    case Op::IMax: code = Code::IMax; break;
    case Op::UMin: code = Code::UMin; break;
    case Op::UMax: code = Code::UMax; break;
    case Op::IAnd: code = Code::And; break;
    case Op::IOr: code = Code::Or; break;
    case Op::IXor: code = Code::IXor; break;
    case Op::IShl: code = Code::IShl; break;
    case Op::ILShr: code = Code::ILShr; break;
    case Op::IAShr: code = Code::IAShr; break;
    default: refuse("an operation that elementwise expressions do not have");
  }
  int r[3] = {-1, -1, -1};
  for (size_t i = 0; i < e->a.size(); i++) r[i] = add(e->a[i]);
  return apply(code, r[0], r[1], r[2]);
}
int Program::add(E e) {
  if (const auto it = known_.find(e); it != known_.end()) return it->second;
  const auto of_polynomial = [&](Code code, bool exact) {
    Instruction o = blank(code);
    polynomial(e->p, o, exact);
    return push(o);
  };
  int r = -1;
  if (const auto it = inputs_.find(e); it != inputs_.end()) {
    Instruction o = blank(Code::Input);
    o.aux = it->second;
    r = push(o);
  } else switch (e->k) {
      case Kind::FloatConst:
        if (e->ty != Ty::F32) refuse("double or half precision in an elementwise expression");
        r = constant_register(std::bit_cast<uint32_t>(float(e->c)));
        break;
      case Kind::Load: r = load(e); break;
      case Kind::Int:
        if (sole(e) != e) r = add(sole(e));
        else if (bits_of(e->ty) < 32) refuse("narrow arithmetic in an elementwise expression");
        else r = of_polynomial(Code::PolyInt, false);
        break;
      case Kind::IntToFloat:
        if (e->ty != Ty::F32) refuse("double or half precision in an elementwise expression");
        r = of_polynomial(Code::PolyFloat, true);
        break;
      case Kind::AtLeastZero: r = of_polynomial(Code::PolyAtLeastZero, true); break;
      case Kind::IsZero: r = of_polynomial(Code::PolyIsZero, true); break;
      case Kind::True: r = constant_register(~0u); break;
      case Kind::False: r = constant_register(0); break;
      case Kind::FCmp: {
        if (e->a[0]->ty != Ty::F32) refuse("double or half precision in an elementwise expression");
        Instruction o = blank(Code::Compare);
        o.aux = e->aux;
        o.a = add(e->a[0]), o.b = add(e->a[1]);
        r = push(o);
        break;
      }
      case Kind::Not: r = apply(Code::Not, add(e->a[0])); break;
      case Kind::And: case Kind::Or:
        r = add(e->a[0]);
        for (size_t i = 1; i < e->a.size(); i++) {
          const int next = add(e->a[i]);
          r = apply(e->k == Kind::And ? Code::And : Code::Or, r, next);
        }
        break;
      case Kind::Select: {
        if (bits_of(e->ty) != 32) refuse("a select of another width in an elementwise expression");
        const int c = add(e->a[0]), a = add(e->a[1]), b = add(e->a[2]);
        r = apply(Code::Select, c, a, b);
        break;
      }
      case Kind::Op: r = add_operation(e); break;
      default: refuse("an accumulation inside an elementwise expression");
    }
  return known_[e] = r;
}

Program::Run::Run(const Program& p)
    : p_(p), memory_(new float[(p.size() + 1) * kPadded]), registers_(nullptr), value_(p.size()), base_(p.size()) {
  registers_ = reinterpret_cast<float*>((reinterpret_cast<uintptr_t>(memory_.get()) + 63) & ~uintptr_t(63));
  for (size_t i = 0; i < p.size(); i++) {
    float* r = registers_ + i * kPadded;
    value_[i] = r;
    if (p.code_[i].code == Code::Const) std::fill(r, r + kPadded, std::bit_cast<float>(p.code_[i].bits));
  }
}
void Program::Run::bind(const Pointers& pointers, const int64_t* outer) {
  for (size_t i = 0; i < p_.size(); i++) {
    const Instruction& o = p_.code_[i];
    if (o.code == Code::Outer) {
      float* r = registers_ + i * kPadded;
      std::fill(r, r + kPadded, std::bit_cast<float>(uint32_t(outer[o.aux])));
    } else if (o.code == Code::Load || o.code == Code::LoadAt) {
      base_[i] = pointers(p_.slots_[i]) + (o.code == Code::Load ? o.k : 0);
      for (const auto& [symbol, bytes] : p_.outer_strides_[i]) base_[i] += outer[symbol] * bytes;
    }
  }
}
void Program::Run::block(int64_t first, int n, const float* const* inputs, int64_t stride) {
  static const auto run = isa() >= Isa::Avx512Base ? run_block_avx512 : run_block_baseline;
  run({p_.code_.data(), p_.terms_.data(), uint32_t(p_.size()), registers_, value_.data(), base_.data(), inputs}, first, stride, n);
}
std::shared_ptr<std::vector<Program::Run>> Program::runs(std::shared_ptr<const Program> program) {
  struct Owner {
    std::shared_ptr<const Program> program;
    std::vector<Run> runs;
  };
  const auto owner = std::make_shared<Owner>();
  owner->program = std::move(program);
  owner->runs.reserve(rt::num_slots());
  for (uint32_t i = 0; i < rt::num_slots(); i++) owner->runs.emplace_back(*owner->program);
  return {owner, &owner->runs};
}

}  // namespace gw::lift
