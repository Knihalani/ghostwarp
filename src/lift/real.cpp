// See real.h.
#include "lift/real.h"

#include <cmath>
#include <sstream>

#include "lift/patterns.h"

namespace gw::lift {

constexpr int kMaxPower = 1 << 20;
constexpr size_t kMostKept = 100000;  // terms, of all expressions of a kernel together: some 20 MB

static void add_term(RealPoly& r, const std::map<int, int>& k, long double c) {
  auto it = r.terms.emplace(k, 0.0L).first;
  it->second += c;
  if (!std::isfinite(it->second)) refuse("coefficient too large");
  if (it->second == 0) r.terms.erase(it);
}
RealPoly Real::multiply(const RealPoly& a, const RealPoly& b) {
  if (a.terms.size() * b.terms.size() > 4096) refuse("real normal form too large");
  RealPoly r;
  for (const auto& x : a.terms)
    for (const auto& y : b.terms) {
      auto k = x.first;
      for (const auto& z : y.first)
        if (int& power = k[z.first]; (power += z.second) == 0) k.erase(z.first);
        else if (std::abs(power) > kMaxPower) refuse("power too large");  // squaring a number 32 times must not wrap around to its power 0
      add_term(r, k, x.second * y.second);
    }
  return r;
}
RealPoly Real::add(RealPoly a, const RealPoly& b, long double f) {
  for (const auto& y : b.terms) add_term(a, y.first, y.second * f);
  return a;
}
std::string Real::key(const RealPoly& p) const {
  std::ostringstream o;
  o.precision(17);
  for (const auto& x : p.terms) {
    o << x.second;
    for (const auto& y : x.first) o << "*" << y.first << "^" << y.second;
    o << "+";
  }
  return o.str();
}
RealPoly Real::atom_of(Kind kind, E e, const RealPoly& arg, int exponent) {
  const std::string k = std::to_string(kind) + ":" + (kind ? key(arg) : std::to_string(e->id));
  auto it = known_.find(k);
  if (it == known_.end()) {
    it = known_.emplace(k, int(atoms.size())).first;
    atoms.push_back({kind, e, arg});
  }
  RealPoly r;
  r.terms[{{kAtoms + it->second, exponent}}] = 1;
  return r;
}
static RealPoly of_integer(const Poly& p) {
  RealPoly r;
  for (const auto& x : p.terms) {
    std::map<int, int> k;
    for (int i = 0; i < 4; i++)
      if (int s = factor(x.first, i)) k[s]++;
    add_term(r, k, x.second);
  }
  return r;
}
RealPoly Real::of(E e) {
  if (const auto it = done_.find(e); it != done_.end()) return it->second;
  count_visit();
  RealPoly r = expand(e);
  if ((kept_ += r.terms.size()) > kMostKept) refuse("real normal form too large");
  done_.emplace(e, r);
  return r;
}
RealPoly Real::expand(E e) {
  switch (e->k) {
    case lift::Kind::FloatConst: {
      RealPoly r;
      if (!std::isfinite(e->c)) refuse("infinite constant");
      if (e->c != 0) r.terms[{}] = e->c;
      return r;
    }
    case lift::Kind::IntToFloat: return of_integer(e->p);
    case lift::Kind::Load:
    case lift::Kind::Fold:
    case lift::Kind::Recurrence:
    case lift::Kind::Select: return atom_of(Opaque, e, {}, 1);
    case lift::Kind::Op: break;
    default: refuse("not a real expression");
  }
  switch (e->op) {
    case Op::FAdd: return add(of(e->a[0]), of(e->a[1]), 1);
    case Op::FSub: return add(of(e->a[0]), of(e->a[1]), -1);
    case Op::FMul: return multiply(of(e->a[0]), of(e->a[1]));
    case Op::Fma: return add(multiply(of(e->a[0]), of(e->a[1])), of(e->a[2]), 1);
    case Op::FNeg: return add(RealPoly(), of(e->a[0]), -1);
    case Op::FCast: return of(e->a[0]);
    case Op::FDiv: {
      const RealPoly a = of(e->a[0]), b = of(e->a[1]);
      if (b.terms.size() != 1) refuse("division by a sum");
      const auto& q = *b.terms.begin();
      std::map<int, int> k;
      for (const auto& z : q.first) {
        if (z.first < kAtoms || atom(z.first).kind != RSqrt) refuse("division by a variable");
        k[z.first] = -z.second;
      }
      RealPoly inv;
      inv.terms[k] = 1 / q.second;
      return multiply(a, inv);
    }
    case Op::Sqrt: case Op::ApproxSqrt: return atom_of(RSqrt, nullptr, of(e->a[0]), -1);
    case Op::RSqrt: return atom_of(RSqrt, nullptr, of(e->a[0]), 1);
    case Op::Sin:
    case Op::Cos: {  // canonical sign of the argument
      RealPoly a = of(e->a[0]);
      const bool flip = !a.terms.empty() && a.terms.rbegin()->second < 0;
      if (flip) a = add(RealPoly(), a, -1);
      const RealPoly r = atom_of(e->op == Op::Sin ? Sin : Cos, nullptr, a, 1);
      return flip && e->op == Op::Sin ? add(RealPoly(), r, -1) : r;
    }
    default: return atom_of(Opaque, e, {}, 1);
  }
}
RealPoly Real::sum_of(const std::vector<Step>& v) {
  RealPoly r;
  for (const auto& n : v) {
    if (n.loop || n.guard) refuse("nested loop in summand");
    switch (n.op) {
      case StepOp::Add: r = add(r, of(n.x), 1); break;
      case StepOp::Sub: r = add(r, of(n.x), -1); break;
      case StepOp::Fma: r = add(r, multiply(of(n.x), of(n.y)), 1); break;
      case StepOp::Fnma: r = add(r, multiply(of(n.x), of(n.y)), -1); break;
      default: refuse("not a sum");
    }
  }
  return r;
}
}  // namespace gw::lift
