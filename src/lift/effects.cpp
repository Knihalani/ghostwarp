// See effects.h.
#include "lift/effects.h"

#include <algorithm>
#include <numeric>

namespace gw::lift {

int split_address(const Poly& address, Poly& offset) {
  int base = 0;
  for (const auto& x : address.terms) {
    if (degree(x.first) != 1) continue;
    const int s = factor(x.first, 0);
    const SymbolKind k = symbol_info(s).k;
    if (k != SymbolKind::Base && k != SymbolKind::Shared) continue;
    if (base || x.second != 1) throw Refusal("an address made from several pointers");
    base = s;
  }
  if (!base) throw Refusal("an address that does not come from a pointer parameter");
  offset = address - symbol(base);
  for (const auto& x : offset.terms)
    for (int i = 0; i < 4 && factor(x.first, i); i++)
      if (const SymbolKind k = symbol_info(factor(x.first, i)).k; k == SymbolKind::Base || k == SymbolKind::Shared) throw Refusal("a pointer used as a number");
  return base;
}

// The distance of two accesses modulo the greatest common divisor of all coefficients: interleaved arrays of structs never meet.
static bool disjoint_by_residue(const Poly& distance, int a_bytes, int b_bytes) {
  int64_t g = 0;
  for (const auto& x : distance.terms)
    if (x.first) g = std::gcd(g, x.second);
  if (g <= 1) return false;
  const int64_t r = (distance.constant_term() % g + g) % g;
  return r >= a_bytes && g - r >= b_bytes;
}
bool disjoint(const Poly& a, int a_bytes, const Poly& b, int b_bytes) {
  const Exact exact;
  const Poly distance = b - a;
  const Bounds d = range(distance), x = range(a), y = range(b);
  if (exact.wrapped()) return false;
  if (d.known() && (d.lo >= a_bytes || d.hi <= -b_bytes)) return true;
  if (x.known() && y.known() && (y.lo >= x.hi + a_bytes || x.lo >= y.hi + b_bytes)) return true;
  return disjoint_by_residue(distance, a_bytes, b_bytes);
}

bool injective(const Poly& address, int bytes, const std::vector<Dim>& loops) {
  std::vector<std::pair<int64_t, Int128>> strides;  // and the largest number of rounds
  for (const Dim& d : loops) {
    const int64_t c = linear_coef(address, d.counter);
    const Bounds rounds = range(d.T);
    if (uses(address - symbol(d.counter, c), d.counter) || rounds.hi >= kInfinite || c == INT64_MIN) return false;
    if (rounds.hi <= 1) continue;
    strides.push_back({std::abs(c), rounds.hi});
  }
  std::sort(strides.begin(), strides.end());
  Int128 span = bytes;  // of one round of the next loop
  for (const auto& [stride, rounds] : strides) {
    if (stride < span) return false;
    span += Int128(stride) * (rounds - 1);
  }
  return true;
}

bool solve_store(Poly stored, const std::vector<Dim>& loops, const Poly& target, int bytes, std::map<int, Poly>& solution) {
  struct Digit { int64_t stride; Dim dim; };
  std::vector<Digit> digits;
  const Exact exact;
  for (const Dim& d : loops) {
    bool linear;
    const int64_t c = linear_coef(stored, d.counter, &linear);
    if (!linear) return false;
    if (d.T == constant(1)) {
      solution[d.counter] = Poly();
      stored = replace(stored, d.counter, Poly());
    } else if (c > 0) digits.push_back({c, d});
    else return false;
  }
  std::sort(digits.begin(), digits.end(), [](const Digit& a, const Digit& b) { return a.stride > b.stride; });
  Poly fixed = stored;
  for (const Digit& d : digits) fixed = fixed - symbol(d.dim.counter, d.stride);
  for (const Dim& d : loops)
    if (uses(fixed, d.counter)) return false;
  for (size_t i = 0; i < digits.size(); i++) {  // all lower digits together stay below one step of digit i, so the digits are unique
    Poly below = constant(bytes - 1);           // whole accesses must not overlap either
    for (size_t j = i + 1; j < digits.size(); j++) below = below + (digits[j].dim.T - constant(1)) * digits[j].stride;
    if (range(below).hi >= digits[i].stride) return false;
  }
  Poly rest = target - fixed;
  for (const Digit& d : digits) {
    const Poly q = floor_div(rest, d.stride);
    solution[d.dim.counter] = q;
    rest = rest - q * d.stride;
  }
  if (!rest.is_zero() || exact.wrapped()) return false;
  for (const Digit& d : digits) {
    Substitution s;
    s.symbols = solution;
    const Poly q = solution[d.dim.counter];
    if (!prove(q) || !prove(substitute(d.dim.T, s) - constant(1) - q)) return false;
  }
  return true;
}

// ---- one effect out of several --------------------------------------------------------------------------------------------------------------------

static bool same_effect(const Effect& a, const Effect& b) {
  return a.kind == b.kind && a.base == b.base && a.ty == b.ty && a.op == b.op && a.addr == b.addr && a.pred == b.pred && same_value(a.val, b.val) &&
         std::equal(a.loops.begin(), a.loops.end(), b.loops.begin(), b.loops.end(),
                    [](const Dim& x, const Dim& y) { return x.counter == y.counter && x.T == y.T; });
}
static Effect substitute(const Effect& a, Substitution& s) {
  Effect r = a;
  r.addr = substitute(a.addr, s);
  r.val = substitute(a.val, s);
  for (Dim& d : r.loops) d.T = substitute(d.T, s);
  // The guard has to survive as written. Simplified under the conditions of the path it would vanish, because it is one of them.
  std::vector<E> path;
  std::swap(path, ctx->path);
  Substitution fresh;
  fresh.symbols = s.symbols, fresh.den = s.den, fresh.den_symbol = s.den_symbol;
  r.pred = substitute(a.pred, fresh);
  s.fail |= fresh.fail;
  std::swap(path, ctx->path);
  return r;
}
static Effect replace(const Effect& a, int s, const Poly& by) {
  Substitution S;
  S.symbols[s] = by;
  return substitute(a, S);
}
static Effect without_outer_loop(Effect e) {
  e.loops.erase(e.loops.begin());
  return e;
}
static Effect with_counters_of(Effect x, const Effect& y) {
  for (size_t i = 0; i < x.loops.size() && i < y.loops.size(); i++) {
    if (x.loops[i].counter == y.loops[i].counter) continue;
    x = replace(x, x.loops[i].counter, symbol(y.loops[i].counter));
    x.loops[i].counter = y.loops[i].counter;
  }
  return x;
}

void reroll_effects(std::vector<Effect>& v, int counter) {
  const size_t n = v.size();
  if (n < 2 || !std::all_of(v.begin(), v.end(), [&](const Effect& e) { return !e.loops.empty() && e.loops[0].counter == counter; })) return;
  const Poly T = v[0].loops[0].T;
  for (size_t length = 1; length <= n / 2; length++) {  // v is u copies of its first `length` effects
    if (n % length) continue;
    const int64_t u = int64_t(n / length);
    const int k = new_counter(T * u);
    std::vector<Effect> f;
    bool same = true;
    for (size_t i = 0; i < length && same; i++) {
      Substitution s;  // counter = k / u
      s.symbols[counter] = symbol(k);
      s.den = int(u);
      s.den_symbol = counter;
      f.push_back(substitute(without_outer_loop(v[i]), s));
      same = !s.fail;
    }
    for (size_t i = 0; i < n && same; i++)
      same = same_effect(replace(f[i % length], k, symbol(counter, u) + constant(int64_t(i / length))), without_outer_loop(v[i]));
    if (!same) continue;
    for (Effect& e : f) e.loops.insert(e.loops.begin(), {k, T * u});
    v = std::move(f);
    return;
  }
}
void join_tail(std::vector<Effect>& v, size_t from) {
  while (v.size() >= from + 2) {
    const Effect &a = v[v.size() - 2], &b = v.back();
    if (a.base != b.base || a.kind != b.kind || a.pred != b.pred || a.loops.empty()) return;
    const Poly rounds = a.loops[0].T;
    const int k = a.loops[0].counter;
    const Effect body = without_outer_loop(a);
    const bool is_loop = b.loops.size() == a.loops.size();
    if (!is_loop && b.loops.size() + 1 != a.loops.size()) return;
    const Effect next = replace(body, k, is_loop ? symbol(k) + rounds : rounds);
    const Effect tail = is_loop ? replace(without_outer_loop(b), b.loops[0].counter, symbol(k)) : b;
    if (!same_effect(with_counters_of(tail, next), next)) return;
    const Poly all = rounds + (is_loop ? b.loops[0].T : constant(1));
    const int q = new_counter(all);
    Effect joined = replace(body, k, symbol(q));
    joined.loops.insert(joined.loops.begin(), {q, all});
    v.pop_back();
    v.back() = std::move(joined);
  }
}
void drop_overwritten(std::vector<Effect>& v, size_t from) {
  if (v.empty()) return;
  const Effect last = v.back();
  if (last.kind != Effect::Set || symbol_info(last.base).k == SymbolKind::Shared || !last.loops.empty()) return;
  for (size_t i = v.size() - 1; i-- > from;) {
    const Effect& e = v[i];
    if (e.kind == Effect::Set && e.base == last.base && e.loops.empty() && e.addr == last.addr && bits_of(e.ty) == bits_of(last.ty) && e.pred == last.pred &&
        e.phase == last.phase)
      v.erase(v.begin() + long(i));
  }
}

}  // namespace gw::lift
