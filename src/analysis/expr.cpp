// Expression trees: normal form, intervals, printing, encoding.
#include "analysis/expr.h"

#include <algorithm>
#include <cstdio>
#include <limits>

namespace gw::analysis {
namespace {

constexpr int64_t kMin = std::numeric_limits<int64_t>::min(), kMax = std::numeric_limits<int64_t>::max();

// Wrapping arithmetic on the constants of a tree: a tree is evaluated modulo 2^64.
int64_t wrap_add(int64_t a, int64_t b) { return int64_t(uint64_t(a) + uint64_t(b)); }
int64_t wrap_mul(int64_t a, int64_t b) { return int64_t(uint64_t(a) * uint64_t(b)); }

// Total order on trees, for sorting operands. Unknown compares equal to itself here; equal() below does not.
int compare(const Expr& a, const Expr& b) {
  if (a.kind != b.kind) return a.kind < b.kind ? -1 : 1;
  if (a.c != b.c) return a.c < b.c ? -1 : 1;
  if (a.bits != b.bits) return a.bits < b.bits ? -1 : 1;
  if (a.s.size() != b.s.size()) return a.s.size() < b.s.size() ? -1 : 1;
  for (size_t i = 0; i < a.s.size(); i++)
    if (const int c = compare(a.s[i], b.s[i])) return c;
  return 0;
}
bool before(const Expr& a, const Expr& b) { return compare(a, b) < 0; }

// constant * product of atoms
struct Term {
  int64_t c = 1;
  std::vector<Expr> atoms;  // sorted
};
using Sum = std::vector<Term>;
constexpr size_t kMaxTerms = 64;  // products of sums are multiplied out only up to this size

bool same_atoms(const Term& a, const Term& b) {
  return a.atoms.size() == b.atoms.size() && std::equal(a.atoms.begin(), a.atoms.end(), b.atoms.begin(), equal);
}

Term term_of(const Expr& e) {
  Term t;
  if (e.kind == Expr::Const) t.c = e.c;
  else if (e.kind == Expr::Mul)
    for (const Expr& f : e.s) {
      if (f.kind == Expr::Const) t.c = wrap_mul(t.c, f.c);
      else t.atoms.push_back(f);
    }
  else t.atoms.push_back(e);
  return t;
}
Sum sum_of(const Expr& e) {
  Sum s;
  if (e.kind == Expr::Add)
    for (const Expr& x : e.s) s.push_back(term_of(x));
  else s.push_back(term_of(e));
  return s;
}

void add_term(Sum* s, Term t) {
  if (t.c == 0) return;
  for (size_t i = 0; i < s->size(); i++) {
    if (!same_atoms((*s)[i], t)) continue;
    (*s)[i].c = wrap_add((*s)[i].c, t.c);
    if ((*s)[i].c == 0) s->erase(s->begin() + long(i));
    return;
  }
  s->push_back(std::move(t));
}

Expr expr_of(Term t) {
  if (t.atoms.empty() || t.c == 0) return Expr::constant(t.c);
  if (t.c == 1 && t.atoms.size() == 1) return std::move(t.atoms[0]);
  Expr e;
  e.kind = Expr::Mul;
  if (t.c != 1) e.s.push_back(Expr::constant(t.c));
  for (Expr& a : t.atoms) e.s.push_back(std::move(a));
  return e;
}

int find_symbol(const Term& t, int64_t index) {
  for (size_t i = 0; i < t.atoms.size(); i++)
    if (t.atoms[i].kind == Expr::Sym && t.atoms[i].c == index) return int(i);
  return -1;
}

// X*ctaid*ntid + X*tid -> X*gid
void fold_global_ids(Sum* s, int nslots) {
  for (int axis = 0; axis < 3; axis++)
    for (size_t i = 0; i < s->size(); i++) {
      const int at = find_symbol((*s)[i], nslots + kTid + axis);
      if (at < 0) continue;
      Term block = (*s)[i];
      block.atoms.erase(block.atoms.begin() + at);
      Term whole = block;
      block.atoms.push_back(Expr::symbol(nslots + kCtaid + axis, 32));
      block.atoms.push_back(Expr::symbol(nslots + kNtid + axis, 32));
      std::sort(block.atoms.begin(), block.atoms.end(), before);
      for (size_t j = 0; j < s->size(); j++) {
        if ((*s)[j].c != block.c || !same_atoms((*s)[j], block)) continue;
        whole.atoms.push_back(Expr::symbol(nslots + kGid + axis, 32));
        std::sort(whole.atoms.begin(), whole.atoms.end(), before);
        s->erase(s->begin() + long(std::max(i, j)));
        s->erase(s->begin() + long(std::min(i, j)));
        add_term(s, std::move(whole));
        i = size_t(-1);  // start again: the list has changed
        break;
      }
    }
}

Expr expr_of(Sum s, int nslots) {
  for (const Term& t : s)
    for (const Expr& a : t.atoms)
      if (a.kind == Expr::Unknown) return {};
  fold_global_ids(&s, nslots);
  if (s.empty()) return Expr::constant(0);
  if (s.size() == 1) return expr_of(std::move(s[0]));
  std::vector<Expr> terms;
  for (Term& t : s) terms.push_back(expr_of(std::move(t)));
  std::sort(terms.begin(), terms.end(), before);
  Expr e;
  e.kind = Expr::Add;
  e.s = std::move(terms);
  return e;
}

int64_t cast_constant(Expr::Kind kind, unsigned bits, int64_t v) {
  if (bits >= 64) return v;
  const unsigned s = 64 - bits;
  return kind == Expr::SExt ? int64_t(uint64_t(v) << s) >> s : int64_t(uint64_t(v) << s >> s);
}
int64_t min_max_constant(Expr::Kind kind, int64_t a, int64_t b) {
  switch (kind) {
    case Expr::SMax: return std::max(a, b);
    case Expr::SMin: return std::min(a, b);
    case Expr::UMax: return uint64_t(a) > uint64_t(b) ? a : b;
    default: return uint64_t(a) < uint64_t(b) ? a : b;
  }
}
bool is_cast(Expr::Kind k) { return k == Expr::SExt || k == Expr::ZExt || k == Expr::Trunc; }

// Range of a tree, given the ranges of its symbols.
template <class SymbolRange> Interval range(const Expr& e, const ExprBuilder& build, const SymbolRange& symbol);

// If `sum` contains x - d*(x/d), returns the range of the sum with that part replaced by [0, d-1]: intervals alone would forget that the two are related.
template <class SymbolRange> Interval range_with_remainder(const Expr& sum, const ExprBuilder& build, const SymbolRange& symbol) {
  for (size_t i = 0; i < sum.s.size(); i++) {
    Term t = term_of(sum.s[i]);
    const auto q = std::find_if(t.atoms.begin(), t.atoms.end(), [](const Expr& a) { return a.kind == Expr::UDiv || a.kind == Expr::SDiv; });
    if (q == t.atoms.end()) continue;
    const Expr quotient = *q;
    t.atoms.erase(q);
    const Expr factor = expr_of(t);                                       // sum = rest + factor * (x / d); wanted: factor == -scale * d
    const Expr &x = quotient.s[0], &d = quotient.s[1];
    int64_t scale = 0;
    if (d.kind == Expr::Const && factor.kind == Expr::Const) {
      if (d.c != 0 && factor.c % d.c == 0) scale = -(factor.c / d.c);
    } else {
      Expr a, b;
      const int64_t cf = split_constant(factor, &a), cd = split_constant(d, &b);
      if (equal(a, b) && cd != 0 && cf % cd == 0) scale = -(cf / cd);
    }
    if (scale == 0) continue;
    std::vector<Expr> others;
    for (size_t j = 0; j < sum.s.size(); j++)
      if (j != i) others.push_back(sum.s[j]);
    const size_t n = others.size();
    const Expr rest = build.sub(build.add(std::move(others)), build.mul(Expr::constant(scale), x));
    if (terms_of(rest).size() >= n && !(rest.kind == Expr::Const)) continue;  // x is not in the sum: nothing cancelled
    const Interval xr = range(x, build, symbol), dr = range(d, build, symbol), rr = range(rest, build, symbol);
    if (!xr.ok || !dr.ok || !rr.ok || dr.lo <= 0) continue;
    Interval rem{0, std::min(dr.hi - 1, std::max<int64_t>(xr.hi, 0)), true};
    if (xr.lo < 0) {
      if (quotient.kind == Expr::UDiv) continue;
      rem.lo = std::max(1 - dr.hi, xr.lo);
    }
    return add(rr, mul({scale, scale, true}, rem));
  }
  return {};
}

template <class SymbolRange> Interval range(const Expr& e, const ExprBuilder& build, const SymbolRange& symbol) {
  switch (e.kind) {
    case Expr::Const: return {e.c, e.c, true};
    case Expr::Sym: return symbol(e);
    case Expr::Unknown: return {};
    case Expr::Add: {
      Interval r{0, 0, true};
      bool divides = false;
      for (const Expr& x : e.s) {
        r = add(r, range(x, build, symbol));
        divides = divides || any_of(x, [](const Expr& y) { return y.kind == Expr::UDiv || y.kind == Expr::SDiv; });
      }
      if (divides) {
        const Interval better = range_with_remainder(e, build, symbol);
        if (better.ok && (!r.ok || better.hi - better.lo < r.hi - r.lo)) return better;
      }
      return r;
    }
    case Expr::Mul: {
      Interval r{1, 1, true};
      for (const Expr& x : e.s) r = mul(r, range(x, build, symbol));
      return r;
    }
    case Expr::Loop: {
      const Interval last = range(e.s[2], build, symbol);
      if (!last.ok) return {};
      const Interval k{0, std::max<int64_t>(last.hi, 0), true};
      return add(range(e.s[0], build, symbol), mul(range(e.s[1], build, symbol), k));
    }
    case Expr::SExt:
    case Expr::ZExt:
    case Expr::Trunc: return cast_range(e.kind, e.bits, range(e.s[0], build, symbol));
    case Expr::UDiv:
    case Expr::SDiv: return div_range(e.kind, range(e.s[0], build, symbol), range(e.s[1], build, symbol));
    default: {
      Interval r = range(e.s[0], build, symbol);
      for (size_t i = 1; i < e.s.size(); i++) r = min_max_range(e.kind, r, range(e.s[i], build, symbol));
      return r;
    }
  }
}

}  // namespace

// ---- intervals ------------------------------------------------------------------------------------------------------------------------------

Interval add(const Interval& a, const Interval& b) {
  Interval r;
  r.ok = a.ok && b.ok && !__builtin_add_overflow(a.lo, b.lo, &r.lo) && !__builtin_add_overflow(a.hi, b.hi, &r.hi);
  return r;
}
Interval mul(const Interval& a, const Interval& b) {
  int64_t c[4];
  if (!a.ok || !b.ok || __builtin_mul_overflow(a.lo, b.lo, &c[0]) || __builtin_mul_overflow(a.lo, b.hi, &c[1]) || __builtin_mul_overflow(a.hi, b.lo, &c[2]) ||
      __builtin_mul_overflow(a.hi, b.hi, &c[3]))
    return {};
  return {*std::min_element(c, c + 4), *std::max_element(c, c + 4), true};
}
Interval cast_range(Expr::Kind kind, unsigned bits, const Interval& x) {
  if (bits >= 64) return x;
  const int64_t size = int64_t(1) << bits, lowest = kind == Expr::SExt ? -(size / 2) : 0;
  const Interval all{lowest, lowest + (size - 1), true};
  if (!x.ok) return all;
  int64_t lo, hi;
  if (__builtin_sub_overflow(x.lo, lowest, &lo) || __builtin_sub_overflow(x.hi, lowest, &hi)) return all;
  if (lo >> bits != hi >> bits) return all;  // the range crosses a multiple of 2^bits: some values wrap, others do not
  const int64_t shift = lo >> bits << bits;
  return {x.lo - shift, x.hi - shift, true};
}
Interval div_range(Expr::Kind kind, const Interval& x, const Interval& d) {
  if (!x.ok || !d.ok) return {};
  if (kind == Expr::UDiv && (x.lo < 0 || d.lo < 0)) return {};
  const int64_t dlo = d.lo == 0 ? 1 : d.lo;  // a division by zero has no result that the program could use
  if (d.hi < dlo && d.lo == 0) return {};
  if (dlo < 0 && d.hi >= 0) {
    if (x.lo == kMin) return {};
    const int64_t m = std::max(std::abs(x.lo), std::abs(x.hi));
    return {-m, m, true};
  }
  if (x.lo == kMin && dlo < 0) return {};
  const int64_t c[4] = {x.lo / dlo, x.lo / d.hi, x.hi / dlo, x.hi / d.hi};
  return {*std::min_element(c, c + 4), *std::max_element(c, c + 4), true};
}
Interval min_max_range(Expr::Kind kind, const Interval& a0, const Interval& b0) {
  const Interval full{kMin, kMax, true};
  const Interval a = a0.ok ? a0 : full, b = b0.ok ? b0 : full;
  if (kind == Expr::SMax) return {std::max(a.lo, b.lo), std::max(a.hi, b.hi), true};
  if (kind == Expr::SMin) return {std::min(a.lo, b.lo), std::min(a.hi, b.hi), true};
  if (a.lo >= 0 && b.lo >= 0) return min_max_range(kind == Expr::UMax ? Expr::SMax : Expr::SMin, a, b);
  // Something may be 2^63 or more as an unsigned number.
  if (a.lo == a.hi && b.lo == b.hi) { const int64_t v = min_max_constant(kind, a.lo, b.lo); return {v, v, true}; }
  if (kind == Expr::UMin && a.lo >= 0) return {0, a.hi, true};
  if (kind == Expr::UMin && b.lo >= 0) return {0, b.hi, true};
  return {};
}

// ---- queries --------------------------------------------------------------------------------------------------------------------------------

bool equal(const Expr& a, const Expr& b) {
  if (a.kind != b.kind || a.kind == Expr::Unknown || a.c != b.c || a.s.size() != b.s.size()) return false;
  if (is_cast(a.kind) && a.bits != b.bits) return false;
  for (size_t i = 0; i < a.s.size(); i++)
    if (!equal(a.s[i], b.s[i])) return false;
  return true;
}
bool any_of(const Expr& e, const std::function<bool(const Expr&)>& test) {
  if (test(e)) return true;
  for (const Expr& x : e.s)
    if (any_of(x, test)) return true;
  return false;
}
bool has_unknown(const Expr& e) {
  if (e.kind == Expr::Unknown) return true;
  for (const Expr& x : e.s)
    if (has_unknown(x)) return true;
  return false;
}
std::vector<Expr> terms_of(const Expr& e) { return e.kind == Expr::Add ? e.s : std::vector<Expr>{e}; }
int64_t split_constant(const Expr& term, Expr* rest) {
  Term t = term_of(term);
  const int64_t c = t.c;
  t.c = 1;
  *rest = expr_of(std::move(t));
  return c;
}

SymbolValues symbols_for(const KernelInfo& k, const GwLaunch& launch, std::span<const Range> globals) {
  SymbolValues s;
  s.nslots = int(k.slots.size());
  s.v.assign(size_t(s.nslots) + kLaunchSymbols, 0);
  load_slots(k, launch.params, globals, s.v.data());
  uint64_t* const launch_symbols = s.v.data() + s.nslots;
  for (int a = 0; a < 3; a++) {
    launch_symbols[kNtid + a] = launch.block[a];
    launch_symbols[kNctaid + a] = launch.grid[a];
  }
  launch_symbols[kDynShared] = launch.dynamic_shared;
  return s;
}

Interval range_of(const Expr& e, const SymbolValues& sym, uint32_t varying) {
  const ExprBuilder build(sym.nslots);
  const auto symbol = [&](const Expr& x) -> Interval {
    if (x.c < 0 || size_t(x.c) >= sym.v.size()) return {};
    const int s = int(x.c) - sym.nslots;
    if (s < 0 || !(varying >> s & 1)) return {int64_t(sym.v[size_t(x.c)]), int64_t(sym.v[size_t(x.c)]), true};
    if (s >= kGid + 3 || (s >= kNtid && s < kGid)) return {};  // these cannot vary within a launch
    const int axis = s % 3;
    const uint64_t block = sym.v[size_t(sym.nslots + kNtid + axis)], grid = sym.v[size_t(sym.nslots + kNctaid + axis)];
    const uint64_t extent = s < kCtaid ? block : s < kNtid ? grid : block * grid;
    if (extent == 0) return {};
    return {0, int64_t(extent) - 1, true};
  };
  Interval r = range(e, build, symbol);
  r.ok = r.ok && r.lo != kMin && r.hi != kMax;  // one-sided bounds are of use inside min and max only
  return r;
}

// ---- builder --------------------------------------------------------------------------------------------------------------------------------

Interval ExprBuilder::static_range(const Expr& e) const {
  const int nslots = nslots_;
  return range(e, *this, [nslots](const Expr& x) -> Interval {
    constexpr int64_t kThreads = int64_t(1) << 31;  // most threads along an axis, see Box3
    const int s = int(x.c) - nslots;
    if (s < 0) return x.bits < 64 ? Interval{0, (int64_t(1) << x.bits) - 1, true} : Interval{};
    if (s < kCtaid) return {0, 1023, true};
    if (s < kNtid) return {0, kThreads - 1, true};
    if (s < kNctaid) return {1, 1024, true};
    if (s < kGid) return {1, kThreads, true};
    if (s < kDynShared) return {0, kThreads - 1, true};
    if (s == kDynShared) return {0, int64_t(UINT32_MAX), true};
    return {};
  });
}

Expr ExprBuilder::add(std::vector<Expr> terms) const {
  Sum s;
  for (const Expr& e : terms)
    for (Term& t : sum_of(e)) add_term(&s, std::move(t));
  return expr_of(std::move(s), nslots_);
}

Expr ExprBuilder::mul(std::vector<Expr> factors) const {
  Sum product{Term{}};
  for (const Expr& f : factors) {
    const Sum sum = sum_of(f);
    Sum next;
    if (product.size() * sum.size() > kMaxTerms) {  // too large to multiply out: keep the factor whole
      for (Term t : product) {
        t.atoms.push_back(f);
        std::sort(t.atoms.begin(), t.atoms.end(), before);
        add_term(&next, std::move(t));
      }
    } else {
      for (const Term& a : product)
        for (const Term& b : sum) {
          Term t = a;
          t.c = wrap_mul(t.c, b.c);
          t.atoms.insert(t.atoms.end(), b.atoms.begin(), b.atoms.end());
          std::sort(t.atoms.begin(), t.atoms.end(), before);
          add_term(&next, std::move(t));
        }
    }
    product = std::move(next);
  }
  return expr_of(std::move(product), nslots_);
}

Expr ExprBuilder::cast(Expr::Kind kind, uint8_t bits, Expr e) const {
  if (kind == Expr::Trunc) kind = Expr::ZExt;  // same value: the low bits, zero-extended
  if (bits >= 64) return e;
  if (e.kind == Expr::Const) return Expr::constant(cast_constant(kind, bits, e.c));
  while (is_cast(e.kind) && e.bits >= bits) { Expr inner = std::move(e.s[0]); e = std::move(inner); }  // it kept all the bits that matter here
  const Interval r = static_range(e);
  if (r.ok) {
    const Interval c = cast_range(kind, bits, r);
    if (c.lo == r.lo && c.hi == r.hi) return e;
  }
  Expr out;
  out.kind = kind;
  out.bits = bits;
  out.s.push_back(std::move(e));
  return out;
}

Expr ExprBuilder::min_max(Expr::Kind kind, std::vector<Expr> operands) const {
  std::vector<Expr> flat;
  for (Expr& e : operands) {
    if (e.kind == kind) flat.insert(flat.end(), e.s.begin(), e.s.end());
    else flat.push_back(std::move(e));
  }
  const bool is_max = kind == Expr::SMax || kind == Expr::UMax, is_signed = kind == Expr::SMax || kind == Expr::SMin;
  // Does a always win over b?
  const auto wins = [&](const Expr& a, const Expr& b) {
    if (equal(a, b)) return true;
    const Interval x = static_range(a), y = static_range(b);
    if (!x.ok || !y.ok || (!is_signed && (x.lo < 0 || y.lo < 0))) return false;
    return is_max ? x.lo >= y.hi : x.hi <= y.lo;
  };
  std::vector<Expr> kept;
  for (Expr& e : flat) {
    if (e.kind == Expr::Const && !kept.empty() && kept[0].kind == Expr::Const) {
      kept[0].c = min_max_constant(kind, kept[0].c, e.c);
      continue;
    }
    if (std::any_of(kept.begin(), kept.end(), [&](const Expr& k) { return wins(k, e); })) continue;
    std::erase_if(kept, [&](const Expr& k) { return wins(e, k); });
    if (e.kind == Expr::Const) kept.insert(kept.begin(), std::move(e));  // the only constant is first
    else kept.push_back(std::move(e));
  }
  if (kept.size() == 1) return std::move(kept[0]);
  std::sort(kept.begin(), kept.end(), before);
  Expr out;
  out.kind = kind;
  out.s = std::move(kept);
  return out;
}

Expr ExprBuilder::div(Expr::Kind kind, Expr a, Expr b) const {
  if (b.kind == Expr::Const) {
    if (b.c == 1) return a;
    if (b.c > 0) {
      if (a.kind == Expr::Const) return Expr::constant(kind == Expr::SDiv ? a.c / b.c : int64_t(uint64_t(a.c) / uint64_t(b.c)));
      const Interval r = static_range(a);
      if (r.ok && (kind == Expr::SDiv || r.lo >= 0)) {
        if (r.lo >= 0 && r.hi < b.c) return Expr::constant(0);
        Sum s = sum_of(a);
        if (std::all_of(s.begin(), s.end(), [&](const Term& t) { return t.c % b.c == 0; })) {  // every term is a multiple: exact, without remainder
          for (Term& t : s) t.c /= b.c;
          return expr_of(std::move(s), nslots_);
        }
      }
    }
  }
  if (a.kind == Expr::Unknown || b.kind == Expr::Unknown) return {};
  Expr out;
  out.kind = kind;
  out.s = {std::move(a), std::move(b)};
  return out;
}

Expr ExprBuilder::loop(int64_t id, Expr start, Expr step, Expr last) const {
  if (last.kind == Expr::Const && last.c == 0) return start;
  Expr counter;
  counter.kind = Expr::Loop;
  counter.c = id;
  counter.s = {Expr::constant(0), Expr::constant(1), std::move(last)};
  return add(std::move(start), mul(std::move(step), std::move(counter)));
}

Expr ExprBuilder::both(Expr a, Expr b) const {
  std::vector<Expr> parts;
  bool maybe = false;
  for (Expr* e : {&a, &b}) {
    for (Expr& x : e->kind == Expr::SMin ? e->s : std::vector<Expr>{*e}) {
      const Interval r = static_range(x);
      if (x.kind == Expr::Unknown) { maybe = true; continue; }
      if (r.ok && r.lo >= 0) continue;
      if (r.ok && r.hi < 0) return never();
      if (std::none_of(parts.begin(), parts.end(), [&](const Expr& y) { return equal(x, y); })) parts.push_back(std::move(x));
    }
  }
  if (maybe) parts.push_back({});
  if (parts.empty()) return always();
  if (parts.size() == 1) return std::move(parts[0]);
  std::sort(parts.begin(), parts.end(), before);
  Expr out;
  out.kind = Expr::SMin;
  out.s = std::move(parts);
  return out;
}

Expr ExprBuilder::either(Expr a, Expr b) const {
  std::vector<Expr> parts;
  for (Expr* e : {&a, &b}) {
    for (Expr& x : e->kind == Expr::SMax ? e->s : std::vector<Expr>{*e}) {
      const Interval r = static_range(x);
      if (x.kind == Expr::Unknown) return {};
      if (r.ok && r.lo >= 0) return always();
      if (r.ok && r.hi < 0) continue;
      if (std::none_of(parts.begin(), parts.end(), [&](const Expr& y) { return equal(x, y); })) parts.push_back(std::move(x));
    }
  }
  if (parts.empty()) return never();
  if (parts.size() == 1) return std::move(parts[0]);
  std::sort(parts.begin(), parts.end(), before);
  Expr out;
  out.kind = Expr::SMax;
  out.s = std::move(parts);
  return out;
}

Expr ExprBuilder::replace(const Expr& e, const std::function<const Expr*(const Expr&)>& with) const {
  if (const Expr* r = with(e)) return *r;
  if (e.s.empty()) return e;
  std::vector<Expr> s;
  for (const Expr& x : e.s) s.push_back(replace(x, with));
  switch (e.kind) {
    case Expr::Add: return add(std::move(s));
    case Expr::Mul: return mul(std::move(s));
    case Expr::SExt:
    case Expr::ZExt:
    case Expr::Trunc: return cast(e.kind, e.bits, std::move(s[0]));
    case Expr::UDiv:
    case Expr::SDiv: return div(e.kind, std::move(s[0]), std::move(s[1]));
    case Expr::Loop: {
      Expr out = e;
      out.s = std::move(s);
      return out;
    }
    default: {  // min and max may be a condition with a "maybe" in it: keep the structure
      Expr out = e;
      out.s = std::move(s);
      return out;
    }
  }
}

// ---- printing -------------------------------------------------------------------------------------------------------------------------------

std::string to_string(const Expr& e, const KernelInfo* k) {
  static constexpr const char* kKinds[] = {"const", "sym", "+", "*", "loop", "sext", "zext", "trunc", "smax", "smin", "umax", "umin", "udiv", "sdiv", "?"};
  static constexpr const char* kLaunch[] = {"tid", "ctaid", "ntid", "nctaid", "gid"};
  const auto list = [&](const char* separator) {
    std::string s;
    for (const Expr& x : e.s) s += (s.empty() ? "" : separator) + to_string(x, k);
    return s;
  };
  switch (e.kind) {
    case Expr::Const: return std::to_string(e.c);
    case Expr::Sym: {
      const int nslots = k ? int(k->slots.size()) : 0, s = int(e.c) - nslots;
      if (!k || e.c < nslots) return "s" + std::to_string(e.c);
      if (s >= kLaunchSymbols) return "$" + std::to_string(s - kLaunchSymbols);
      return s == kDynShared ? "dynshared" : std::string(kLaunch[s / 3]) + "." + "xyz"[s % 3];
    }
    case Expr::Unknown: return "?";
    case Expr::Add: return "(" + list(" + ") + ")";
    case Expr::Mul: return list("*");
    default: return std::string(kKinds[e.kind]) + (is_cast(e.kind) ? std::to_string(e.bits) : "") + "(" + list(", ") + ")";
  }
}

// ---- encoding -------------------------------------------------------------------------------------------------------------------------------
// Expr: kind | bits << 8 | operands << 16, c, operands...

namespace {
constexpr int kMaxDepth = 200;
constexpr int64_t kMaxOperands = 1 << 16;

bool decode_expr(const int64_t** p, const int64_t* end, Expr* out, int depth) {
  if (end - *p < 2 || depth > kMaxDepth) return false;
  const int64_t head = (*p)[0];
  const int64_t kind = head & 0xff, bits = head >> 8 & 0xff, n = head >> 16;
  if (kind > Expr::Unknown || n < 0 || n > kMaxOperands || n > end - *p) return false;
  static constexpr int8_t kArity[] = {0, 0, -1, -1, 3, 1, 1, 1, -1, -1, -1, -1, 2, 2, 0};  // -1: one or more
  if ((kArity[kind] < 0 ? n < 1 : n != kArity[kind]) || bits < 1 || bits > 64) return false;
  *out = {};
  out->kind = Expr::Kind(kind);
  out->bits = uint8_t(bits);
  out->c = (*p)[1];
  *p += 2;
  out->s.resize(size_t(n));
  for (Expr& x : out->s)
    if (!decode_expr(p, end, &x, depth + 1)) return false;
  return true;
}
}  // namespace

void encode(const Expr& e, std::vector<int64_t>* out) {
  out->push_back(int64_t(e.kind) | int64_t(e.bits) << 8 | int64_t(e.s.size()) << 16);
  out->push_back(e.c);
  for (const Expr& x : e.s) encode(x, out);
}
bool decode(const int64_t** p, const int64_t* end, Expr* out) { return decode_expr(p, end, out, 0); }

// Footprint: known, count, then per access six numbers and two trees.
void encode(const Footprint& f, std::vector<int64_t>* out) {
  out->push_back(f.known);
  out->push_back(int64_t(f.accesses.size()));
  for (const Access& a : f.accesses) {
    out->insert(out->end(), {a.slot, a.global, int64_t(a.mode), a.op, a.commutes, a.width});
    encode(a.offset, out);
    encode(a.guard, out);
  }
}
bool decode(const int64_t** p, const int64_t* end, Footprint* out) {
  if (end - *p < 2) return false;
  *out = {};
  out->known = (*p)[0] != 0;
  const int64_t n = (*p)[1];
  *p += 2;
  if (n < 0 || n > end - *p) return false;
  for (int64_t i = 0; i < n; i++) {
    if (end - *p < 6) return false;
    Access a;
    const int64_t* q = *p;
    const auto is_index = [](int64_t i) { return i >= -1 && i <= INT32_MAX; };
    if ((q[2] != 1 && q[2] != 2 && q[2] != 4) || q[5] < 0 || q[5] > UINT32_MAX || !is_index(q[0]) || !is_index(q[1]) || (q[0] < 0) == (q[1] < 0)) return false;
    a.slot = int32_t(q[0]);
    a.global = int32_t(q[1]);
    a.mode = Mode(q[2]);
    a.op = uint8_t(q[3]);
    a.commutes = q[4] != 0;
    a.width = uint32_t(q[5]);
    *p += 6;
    if (!decode(p, end, &a.offset) || !decode(p, end, &a.guard)) return false;
    out->accesses.push_back(std::move(a));
  }
  return true;
}

}  // namespace gw::analysis
