// a_i = sum_j m_j (x_j - x_i) / (|x_j - x_i|^2 + eps^2)^(3/2), however it is spelled: the summands are compared in real arithmetic.
#include <string.h>

#include "base/cpu.h"
#include "lift/kernels/nbody.h"
#include "lift/patterns.h"
#include "lift/real.h"

namespace gw::lift {
namespace {

// The usual velocity update  old + sum * dt  around an accumulation.
struct Kick {
  bool seen = false, plain = false;      // some component has it, some component has not
  float factor = 0;
};
E without_kick(const Store& n, Kick& kick) {
  const E x = n.val;
  if (x->k == Kind::Fold) {
    kick.plain = true;
    return x;
  }
  E sum = nullptr, factor = nullptr, old = nullptr;
  if (x->k == Kind::Op && x->op == Op::Fma) {
    sum = x->a[0], factor = x->a[1], old = x->a[2];
  } else if (x->k == Kind::Op && x->op == Op::FAdd) {
    for (size_t i = 0; i < 2; i++) {
      const E product = x->a[i];
      if (product->k == Kind::Op && product->op == Op::FMul && x->a[1 - i]->k == Kind::Load) sum = product->a[0], factor = product->a[1], old = x->a[1 - i];
    }
  }
  if (!sum) return x;
  if (sum->k != Kind::Fold) std::swap(sum, factor);
  if (sum->k != Kind::Fold || factor->k != Kind::FloatConst || old->k != Kind::Load) return x;
  const LoadRef l = load_ref(old);
  if (l.base != n.base || !(l.addr == n.addr) || (kick.seen && float(factor->c) != kick.factor)) return x;
  kick.seen = true;
  kick.factor = float(factor->c);
  return sum;
}

// The summand of one component as  +m_j x_j r^-3 - m_j x_i r^-3.
struct Component {
  E source = nullptr, target = nullptr, mass = nullptr;
  int root = 0;                          // atom 1 / sqrt(r^2 + eps^2)
};
bool read_component(const RealPoly& f, const Real& real, int I, int J, Component& c) {
  if (f.terms.size() != 2) return false;
  E mass_of_target_term = nullptr, pair[2] = {};
  long double plus = 0, minus = 0;
  for (const auto& [factors, coefficient] : f.terms) {
    std::vector<E> by_source;            // loads that depend on j
    E own = nullptr;                     // the one that depends on i
    int root = 0;
    for (const auto& [atom, exponent] : factors) {
      if (atom < Real::kAtoms) return false;
      const Real::Atom& a = real.atom(atom);
      if (a.kind == Real::RSqrt && exponent == 3 && !root) {
        root = atom;
      } else if (a.kind == Real::Opaque && exponent == 1 && a.e->k == Kind::Load) {
        const bool j = depends_on(a.e, J), i = depends_on(a.e, I);
        if (i == j || (i && own)) return false;
        if (j) by_source.push_back(a.e);
        else own = a.e;
      } else {
        return false;
      }
    }
    if (!root || (c.root && c.root != root)) return false;
    c.root = root;
    if (own && by_source.size() == 1) c.target = own, minus = coefficient, mass_of_target_term = by_source[0];
    else if (!own && by_source.size() == 2) plus = coefficient, pair[0] = by_source[0], pair[1] = by_source[1];
    else return false;
  }
  if (!mass_of_target_term || !pair[0] || plus != 1 || minus != -1) return false;
  c.mass = mass_of_target_term;
  if (pair[0] != c.mass && pair[1] != c.mass) return false;
  c.source = pair[0] == c.mass ? pair[1] : pair[0];
  return true;
}

struct Nbody {
  int body_slot, out_slot, constant_slot = 0;
  int64_t body_at, body_step, out_at, out_step;
  int64_t targets, sources;
  float eps2;
  bool kicked, has_constant = false;
  float kick = 0, constant = 0;          // the fourth component of the output may be set to a constant
  int64_t constant_at = 0, constant_step = 0;
};
rt::Fault run_nbody(const Nbody& n, const Pointers& p, double ns) {
  constexpr int64_t kTargets = 32;
  const auto forces = isa() >= Isa::Avx512Base ? nbody_avx512 : nbody_baseline;
  const int64_t groups = (n.targets + kTargets - 1) / kTargets, chunks = chunks_for(ns, groups);
  return parallel(chunks, 0x1F80, [&](int64_t chunk, uint32_t) {
    const float* const bodies = reinterpret_cast<const float*>(p(n.body_slot) + n.body_at);
    const Bodies b{bodies, n.body_step / 4, n.sources, bodies, n.body_step / 4, n.eps2};
    float a[kTargets * 3];
    for (int64_t g = groups * chunk / chunks; g < groups * (chunk + 1) / chunks; g++) {
      const int64_t first = g * kTargets, last = std::min(n.targets, first + kTargets);
      forces(b, first, last, a);
      for (int64_t i = first; i < last; i++) {
        float* const out = reinterpret_cast<float*>(p(n.out_slot) + n.out_at + i * n.out_step);
        for (int d = 0; d < 3; d++) out[d] = n.kicked ? out[d] + a[(i - first) * 3 + d] * n.kick : a[(i - first) * 3 + d];
        if (n.has_constant) memcpy(p(n.constant_slot) + n.constant_at + i * n.constant_step, &n.constant, 4);
      }
    }
  });
}

}  // namespace

bool match_nbody(std::vector<Store>& stores, const Terms& terms, Plan& plan) {
  if (stores.size() < 3 || stores.size() > 4) return false;
  std::vector<const Store*> components;
  const Store* constant = nullptr;
  for (const Store& n : stores) {
    if (n.kind != Effect::Set || n.ty != Ty::F32 || n.dims.size() != 1 || !n.guards.empty()) return false;
    if (n.val->k != Kind::FloatConst) components.push_back(&n);
    else if (constant) return false;
    else constant = &n;
  }
  if (components.size() != 3) return false;
  std::sort(components.begin(), components.end(), [](const Store* a, const Store* b) { return a->addr.constant_term() < b->addr.constant_term(); });

  Nbody n{};
  Kick kick;
  Real real;
  int I = 0, J = 0;
  Component c[3];
  for (size_t d = 0; d < 3; d++) {
    const E sum = without_kick(*components[d], kick);
    if (kick.seen && kick.plain) return false;
    if (sum->k != Kind::Fold || sum->a[0]->k != Kind::FloatConst || sum->a[0]->c != 0) return false;
    if (sum->steps.size() != 1 || !sum->steps[0].loop || !sum->steps[0].T.is_constant()) return false;
    const int64_t rounds = sum->steps[0].T.constant_term();
    const Axis targets = components[d]->dims[0];
    if (d == 0) {
      n.sources = rounds, n.targets = targets.extent;
      I = new_symbol(SymbolKind::Free, "i", 0, n.targets - 1);
      J = new_symbol(SymbolKind::Free, "j", 0, n.sources - 1);
    } else if (rounds != n.sources || targets.extent != n.targets) {
      return false;
    }
    Substitution to_common;
    to_common.symbols[sum->steps[0].counter] = symbol(J);
    to_common.symbols[targets.counter] = symbol(I);
    std::vector<Step> body;
    for (const Step& s : sum->steps[0].body) body.push_back(substitute(s, to_common));
    if (!read_component(real.sum_of(body), real, I, J, c[d])) return false;
    if (c[d].root != c[0].root || c[d].mass != c[0].mass) return false;
  }
  RealPoly distance2;
  for (const Component& x : c) {
    const RealPoly delta = Real::add(real.of(x.source), real.of(x.target), -1);
    distance2 = Real::add(distance2, Real::multiply(delta, delta), 1);
  }
  const RealPoly softening = Real::add(real.atom(c[0].root).arg, distance2, -1);
  if (softening.terms.size() != 1 || !softening.terms.begin()->first.empty() || softening.terms.begin()->second <= 0) refuse("not a softened inverse-square law");
  n.eps2 = float(softening.terms.begin()->second);

  // Data layout: x y z m, interleaved with one stride; targets are bodies.
  const LoadRef first = load_ref(c[0].source), mass = load_ref(c[0].mass);
  n.body_slot = first.slot, n.body_at = first.addr.constant_term(), n.body_step = stride(first.addr, J);
  for (int64_t d = 0; d < 3; d++) {
    const LoadRef source = load_ref(c[d].source), target = load_ref(c[d].target);
    if (source.slot != n.body_slot || target.slot != n.body_slot || !linear(source.addr, {J}) || !linear(target.addr, {I})) return false;
    if (source.addr.constant_term() != n.body_at + 4 * d || target.addr.constant_term() != n.body_at + 4 * d) return false;
    if (stride(source.addr, J) != n.body_step || stride(target.addr, I) != n.body_step) return false;
  }
  if (mass.slot != n.body_slot || !linear(mass.addr, {J}) || mass.addr.constant_term() != n.body_at + 12 || stride(mass.addr, J) != n.body_step) return false;
  n.out_slot = components[0]->slot, n.out_at = components[0]->addr.constant_term();
  n.out_step = stride(components[0]->addr, components[0]->dims[0].counter);
  for (int64_t d = 0; d < 3; d++) {
    const Store& s = *components[size_t(d)];
    if (s.slot != n.out_slot || !linear(s.addr, counters_of(s.dims)) || s.addr.constant_term() != n.out_at + 4 * d) return false;
    if (stride(s.addr, s.dims[0].counter) != n.out_step) return false;
  }
  if (n.body_step % 4 || n.out_step % 4) return false;
  if (n.eps2 < 1e-12f) refuse("a softening so small that r^6 may underflow in the kernel");
  if (!terms.allow(GW_CONTRACT_TOLERANCE)) refuse("gravity; a faster summation needs GW_CONTRACT_TOLERANCE");
  if (constant) {
    if (constant->dims[0].extent != n.targets || !linear(constant->addr, counters_of(constant->dims))) return false;
    n.has_constant = true;
    n.constant = float(constant->val->c);
    n.constant_slot = constant->slot, n.constant_at = constant->addr.constant_term(), n.constant_step = stride(constant->addr, constant->dims[0].counter);
  }
  n.kicked = kick.seen, n.kick = kick.factor;

  const double ns = double(n.targets) * double(n.sources) * (isa() >= Isa::Avx512Base ? 0.35 : 0.9);
  plan.kind = "nbody";
  plan.detail = std::to_string(n.targets) + " x " + std::to_string(n.sources) + (n.kicked ? ", velocity update" : "");
  plan.used_contract |= GW_CONTRACT_TOLERANCE;
  plan.est_ns = shared_ns(ns);
  plan.run = [n, ns](const Pointers& p) { return run_nbody(n, p, ns); };
  return true;
}

}  // namespace gw::lift
