// Polynomials over symbols: arithmetic, bounds, division, and the representatives of narrow values.
#include <algorithm>
#include <cassert>
#include <functional>
#include <numeric>

#include "lift/expression.h"

namespace gw::lift {

thread_local Context* ctx = nullptr;

// ---- arithmetic --------------------------------------------------------------------------------------------------------------------------------

Poly constant(int64_t c) {
  Poly p;
  if (c) p.terms.push_back({0, c});
  return p;
}
Poly symbol(int s, int64_t c) {
  Poly p;
  if (c) p.terms.push_back({uint64_t(s) << 48, c});
  return p;
}
int degree(Mono m) {
  int d = 0;
  for (int i = 0; i < 4; i++) d += factor(m, i) != 0;
  return d;
}

// Coefficients count modulo 2^64. The context counts how often one wrapped: see Exact.
static int64_t wrap(Int128 v) {
  if (v > INT64_MAX || v < INT64_MIN) ctx->wraps++;
  return int64_t(uint64_t(v));
}
// a + b * f
static Poly add_scaled(const Poly& a, const Poly& b, int64_t f) {
  Poly r;
  r.terms.reserve(a.terms.size() + b.terms.size());
  size_t i = 0, j = 0;
  while (i < a.terms.size() || j < b.terms.size()) {
    const bool from_a = j == b.terms.size() || (i < a.terms.size() && a.terms[i].first <= b.terms[j].first);
    const bool from_b = i == a.terms.size() || (j < b.terms.size() && b.terms[j].first <= a.terms[i].first);
    const Mono m = from_a ? a.terms[i].first : b.terms[j].first;
    const int64_t c = wrap((from_a ? Int128(a.terms[i].second) : 0) + (from_b ? Int128(b.terms[j].second) * f : 0));
    if (c) r.terms.push_back({m, c});
    i += from_a, j += from_b;
  }
  return r;
}
Poly operator+(const Poly& a, const Poly& b) { return add_scaled(a, b, 1); }
Poly operator-(const Poly& a, const Poly& b) { return add_scaled(a, b, -1); }
Poly operator-(const Poly& a) { return add_scaled(Poly(), a, -1); }
Poly operator*(const Poly& a, int64_t c) { return add_scaled(Poly(), a, c); }

static Mono multiply(Mono a, Mono b) {
  int s[8], n = 0;
  for (int i = 0; i < 4; i++) {
    if (const int x = factor(a, i)) s[n++] = x;
    if (const int x = factor(b, i)) s[n++] = x;
  }
  if (n > 4) throw Refusal("integer expression of degree above 4");
  std::sort(s, s + n, std::greater<int>());
  Mono m = 0;
  for (int i = 0; i < n; i++) m |= uint64_t(s[i]) << (48 - 16 * i);
  return m;
}
Poly operator*(const Poly& a, const Poly& b) {
  if (a.terms.size() > 64 || b.terms.size() > 64) throw Refusal("integer expression too large");
  std::map<Mono, Int128> products;  // at most 64 of 2^126 each: reduced one by one, so that the sum fits
  for (const auto& x : a.terms)
    for (const auto& y : b.terms) {
      Int128& sum = products[multiply(x.first, y.first)];
      sum = wrap(sum + wrap(Int128(x.second) * y.second));
    }
  Poly p;
  for (const auto& x : products)
    if (x.second) p.terms.push_back({x.first, int64_t(x.second)});
  return p;
}
int64_t linear_coef(const Poly& p, int s, bool* linear) {
  int64_t c = 0;
  if (linear) *linear = true;
  for (const auto& x : p.terms) {
    if (x.first == (uint64_t(s) << 48)) c = x.second;
    else if (linear)
      for (int i = 0; i < 4; i++)
        if (factor(x.first, i) == s) *linear = false;
  }
  return c;
}

// ---- symbols and bounds ------------------------------------------------------------------------------------------------------------------------

int new_symbol(SymbolKind k, const std::string& n, Int128 lo, Int128 hi) {
  if (ctx->symbols.empty()) ctx->symbols.push_back({});
  if (ctx->symbols.size() > 60000) throw Refusal("too many symbols");
  Symbol s;
  s.k = k;
  s.name = n;
  s.lo = lo;
  s.hi = hi;
  ctx->symbols.push_back(s);
  return int(ctx->symbols.size()) - 1;
}
int new_counter(const Poly& T) {
  const int s = new_symbol(SymbolKind::Counter, "", 0, kInfinite);
  Symbol& S = ctx->symbols[size_t(s)];
  S.name = "k" + std::to_string(s);
  S.T = T;
  const Bounds r = range(T);
  if (r.hi < kInfinite) S.hi = std::max<Int128>(0, r.hi - 1);
  return s;
}

static bool is_infinite(Int128 x) { return x >= kInfinite || x <= -kInfinite; }
static Int128 clamp_infinite(Int128 x) { return x > kInfinite ? kInfinite : x < -kInfinite ? -kInfinite : x; }
static Int128 saturating_mul(Int128 a, Int128 b) {
  if (a == 0 || b == 0) return 0;
  const Int128 infinite = (a < 0) != (b < 0) ? -kInfinite : kInfinite;
  Int128 r;
  if (is_infinite(a) || is_infinite(b) || __builtin_mul_overflow(a, b, &r)) return infinite;
  return clamp_infinite(r);
}
static Int128 floor_quotient(Int128 a, Int128 d) { return a >= 0 ? a / d : -((-a + d - 1) / d); }  // d > 0
static Bounds floor_quotient(const Bounds& b, int64_t d) {
  return {b.lo <= -kInfinite ? -kInfinite : floor_quotient(b.lo, d), b.hi >= kInfinite ? kInfinite : floor_quotient(b.hi, d)};
}
static Bounds product(const Bounds& a, const Bounds& b) {
  const Int128 c[4] = {saturating_mul(a.lo, b.lo), saturating_mul(a.lo, b.hi), saturating_mul(a.hi, b.lo), saturating_mul(a.hi, b.hi)};
  return {*std::min_element(c, c + 4), *std::max_element(c, c + 4)};
}

// Bounds of quotients under the current path, for the duration of one question. Dividends share quotients like expressions share nodes: without this, the time
// doubled with every level of x = (x >> 1) + (x >> 2).
using QuotientBounds = std::unordered_map<int, Bounds>;
static Bounds termwise(const Poly& p, QuotientBounds& known);
// Bounds of one symbol, using the conditions of the path that speak about it alone.
static Bounds symbol_bounds(int s, QuotientBounds& known) {
  const Symbol& S = symbol_info(s);
  Bounds b{S.lo, S.hi};
  if (ctx->path.empty()) return b;
  if (S.k == SymbolKind::Quotient) {
    if (const auto it = known.find(s); it != known.end()) return it->second;
    count_visit();
    const Bounds q = floor_quotient(termwise(S.P, known), S.d);
    b.lo = std::max(b.lo, q.lo), b.hi = std::min(b.hi, q.hi);
  }
  for (E g : ctx->path) {
    if (g->k != Kind::AtLeastZero || g->p.terms.size() > 2 || (g->p.terms.size() == 2 && g->p.terms[0].first != 0)) continue;
    const int64_t a = linear_coef(g->p, s);  // a * s + c >= 0
    const Int128 c = g->p.constant_term();
    if (a > 0) b.lo = std::max(b.lo, -floor_quotient(c, a));
    if (a < 0) b.hi = std::min(b.hi, floor_quotient(c, -Int128(a)));
  }
  if (S.k == SymbolKind::Quotient) known.emplace(s, b);
  return b;
}
// Interval arithmetic, term by term.
static Bounds termwise(const Poly& p, QuotientBounds& known) {
  Bounds r{0, 0};
  for (const auto& x : p.terms) {
    Bounds m{x.second, x.second};
    for (int i = 0; i < 4 && factor(x.first, i); i++) m = product(m, symbol_bounds(factor(x.first, i), known));
    r.lo = is_infinite(r.lo) || m.lo <= -kInfinite ? -kInfinite : clamp_infinite(r.lo + m.lo);
    r.hi = is_infinite(r.hi) || m.hi >= kInfinite ? kInfinite : clamp_infinite(r.hi + m.hi);
  }
  return r;
}

// Interval arithmetic forgets that two occurrences of a symbol have the same value. So also look at what is left of p when a symbol is eliminated: with a
// condition of the path that is parallel to p, with the definition of a quotient, or with the trip count of a counter. Each gives bounds of its own; all hold.
Bounds range(const Poly& p, int depth) {
  QuotientBounds known;
  Bounds r = termwise(p, known);
  if (depth > 5 || p.is_constant()) return r;
  // n quotients can be eliminated in n! orders. An average of 25 pixels, each of them with its low bits cut off, would never end. What is known without any
  // elimination is true as well, so a question that takes too long gets that answer.
  constexpr int kMostSteps = 1000;
  if (!depth) ctx->range_steps = 0;
  if (++ctx->range_steps > kMostSteps) return r;
  count_visit(10 + int64_t(p.terms.size()));  // about the time of so many nodes
  const auto tighten = [&r](const Exact& exact, Int128 lo, Int128 hi) {
    if (exact.wrapped()) return;  // the rewritten polynomial is no longer the same integer
    r.lo = std::max(r.lo, lo);
    r.hi = std::min(r.hi, hi);
  };
  if (depth == 0)
    for (E g : ctx->path)
      if (g->k == Kind::AtLeastZero) {
        const Exact exact;
        const Poly sum = p + g->p, difference = p - g->p;
        if (sum.is_constant()) tighten(exact, -kInfinite, sum.constant_term());
        if (difference.is_constant()) tighten(exact, difference.constant_term(), kInfinite);
      }
  for (const auto& x : p.terms) {
    if (degree(x.first) != 1) continue;
    const int s = factor(x.first, 0);
    const Symbol S = symbol_info(s);
    bool linear;
    const int64_t a = linear_coef(p, s, &linear);
    if (!linear) continue;
    const Exact exact;
    const Poly rest = p - symbol(s, a);
    if (S.k == SymbolKind::Quotient && a % S.d == 0) {  // s = (P - x) / d with 0 <= x < d, so p = rest + (a / d) (P - x)
      const int64_t q = a / S.d;
      const Bounds u = range(rest + S.P * q, depth + 1);
      const Int128 e = Int128(S.d - 1) * q;
      tighten(exact, clamp_infinite(u.lo - std::max<Int128>(e, 0)), clamp_infinite(u.hi - std::min<Int128>(e, 0)));
    } else if (S.k == SymbolKind::Counter && !S.T.is_constant()) {  // linear in s: the extremes are at s = 0 and s = T - 1
      const Bounds first = range(rest, depth + 1), last = range(rest + (S.T - constant(1)) * a, depth + 1);
      tighten(exact, std::min(first.lo, last.lo), std::max(first.hi, last.hi));
    }
  }
  return r;
}
bool prove(const Poly& p) {
  if (range(p).lo >= 0) return true;
  return std::any_of(ctx->path.begin(), ctx->path.end(), [&p](E g) {
    if (g->k != Kind::AtLeastZero) return false;
    const Exact exact;
    const Poly rest = p - g->p;
    return !exact.wrapped() && range(rest).lo >= 0;
  });
}

// ---- representatives of narrow values ----------------------------------------------------------------------------------------------------------

E sole_atom(const Poly& p) {
  if (p.terms.size() != 1 || p.terms[0].second != 1 || degree(p.terms[0].first) != 1) return nullptr;
  const Symbol& S = symbol_info(factor(p.terms[0].first, 0));
  return S.k == SymbolKind::Atom ? S.e : nullptr;
}

// Adds the multiple of 2^bits that brings all values of p into [lo, hi]. Fails if there is none.
static bool shift_into(const Poly& p, Int128 lo, Int128 hi, int bits, Poly& out) {
  const Bounds r = range(p);
  if (r.lo >= lo && r.hi <= hi) { out = p; return true; }
  if (!r.known() || bits >= 64) return false;
  const Int128 period = Int128(1) << bits, k = floor_quotient(r.lo - lo, period), limit = Int128(1) << 62;
  if (k == 0 || r.lo - k * period < lo || r.hi - k * period > hi || k * period >= limit || k * period <= -limit) return false;
  const Exact exact;
  out = p - constant(int64_t(k * period));
  return !exact.wrapped();
}
// The value of a load is known by its width only; how it is extended is written into the node.
static bool extended_load(const Poly& p, int bits, int extension, Poly& out) {
  const E a = sole_atom(p);
  if (!a || a->k != Kind::Load || bits_of(a->ty) != bits) return false;
  out = poly_of(make_load(a->p, a->ty, extension));
  return true;
}
bool as_signed(const Poly& p, int bits, Poly& out) {
  const Int128 half = Int128(1) << (bits - 1);
  return shift_into(p, -half, half - 1, bits, out) || extended_load(p, bits, 2, out);
}
bool as_unsigned(const Poly& p, int bits, Poly& out) {
  return shift_into(p, 0, (Int128(1) << bits) - 1, bits, out) || extended_load(p, bits, 1, out);
}

Poly signed_representative(const Poly& p, int bits) {
  const int64_t period = int64_t(1) << bits;
  return p - floor_div(p + constant(period / 2), period) * period;
}

// ---- division ----------------------------------------------------------------------------------------------------------------------------------

// p = c * quotient + rest, coefficient by coefficient. The remainders of the constant term, and with `floor` of all terms, are not negative.
static void split_multiples(const Poly& p, int64_t c, bool floor, Poly& quotient, Poly& rest) {
  quotient = {}, rest = {};
  for (const auto& x : p.terms) {
    int64_t q = x.second / c, r = x.second % c;
    if (r < 0 && (floor || x.first == 0)) r += c, q--;
    if (q) quotient.terms.push_back({x.first, q});
    if (r) rest.terms.push_back({x.first, r});
  }
}
// floor(p / c) if it is the same number for all values of p.
static bool constant_quotient(const Poly& p, int64_t c, Poly& out) {
  const Bounds r = range(p);
  if (!r.known() || floor_quotient(r.lo, c) != floor_quotient(r.hi, c)) return false;
  out = constant(int64_t(floor_quotient(r.lo, c)));
  return true;
}
// Moves quotients from Q back into the rest if their dividend shares a symbol with the rest: g - c * (g / c) is a remainder and small only as a whole.
static bool reunite_remainders(int64_t c, Poly& quotient, Poly& rest) {
  Poly kept;
  const Poly before = rest;
  for (const auto& x : quotient.terms) {
    const Symbol* S = degree(x.first) == 1 ? &symbol_info(factor(x.first, 0)) : nullptr;
    const bool belongs = S && S->k == SymbolKind::Quotient && std::any_of(S->P.terms.begin(), S->P.terms.end(), [&](const auto& y) {
      return y.first && std::any_of(before.terms.begin(), before.terms.end(), [&](const auto& z) { return z.first == y.first; });
    });
    Poly term;
    term.terms.push_back(x);
    if (belongs) rest = rest + term * c;
    else kept.terms.push_back(x);
  }
  const bool any = kept.terms.size() != quotient.terms.size();
  quotient = kept;
  return any;
}
Poly floor_div(const Poly& p, int64_t c) {
  assert(c > 0);
  if (c == 1) return p;
  int64_t g = c;
  for (const auto& x : p.terms)
    if (x.first) g = std::gcd(g, x.second);
  if (g > 1) {  // floor((g q + r) / c) = floor((q + floor(r / g)) / (c / g))
    Poly q, r;
    split_multiples(p, g, true, q, r);
    return floor_div(q, c / g);
  }
  Poly quotient, rest, k;
  for (const bool floor : {false, true}) {
    split_multiples(p, c, floor, quotient, rest);
    if (constant_quotient(rest, c, k)) return quotient + k;
  }
  split_multiples(p, c, false, quotient, rest);
  Poly q = quotient, r = rest;
  const Exact exact;
  if (reunite_remainders(c, q, r) && !exact.wrapped() && constant_quotient(r, c, k)) return q + k;

  for (size_t i = 1; i < ctx->symbols.size(); i++) {
    const Symbol& S = ctx->symbols[i];
    if (S.k == SymbolKind::Quotient && S.d == c && S.P == rest) return quotient + symbol(int(i));
  }
  const Bounds b = [&] {
    const Unconditional everywhere;  // like the symbol itself
    return floor_quotient(range(rest), c);
  }();
  const int s = new_symbol(SymbolKind::Quotient, "", b.lo, b.hi);
  ctx->symbols[size_t(s)].P = rest;
  ctx->symbols[size_t(s)].d = c;
  return quotient + symbol(s);
}

}  // namespace gw::lift
