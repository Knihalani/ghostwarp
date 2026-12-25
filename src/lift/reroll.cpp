// Canonical form of loops. An optimising compiler unrolls loops, adds remainder loops, peels rounds, and simplifies every copy of the body on its own. Here all
// of that is undone: a run of similar steps becomes a loop, neighbouring loops that continue each other are joined. The order in which the accumulation takes
// its steps never changes, so all of it is valid for floating point.
//
// Every rewrite works the same way. A formula with a counter k is guessed from two copies; then it is instantiated for every copy and compared with what is
// really there. A wrong guess costs time, not correctness.
#include <algorithm>

#include "lift/expression.h"

namespace gw::lift {

using Steps = std::vector<Step>;

// ---- one formula for two copies -------------------------------------------------------------------------------------------------------------------

static bool interpolate(const Poly& a, const Poly& b, int k, Poly& out);

// Finds an expression in the symbol k that is `a` for k = 0 and `b` for k = 1.
static bool interpolate(E a, E b, int k, E& out) {
  if (a == b) { out = a; return true; }
  count_visit();
  if (!a || !b || a->k != b->k || a->ty != b->ty || a->op != b->op || a->aux != b->aux || a->a.size() != b->a.size()) return false;
  if (!a->steps.empty() || !b->steps.empty()) return false;
  Poly p;
  if (!interpolate(a->p, b->p, k, p)) return false;
  std::vector<E> operands(a->a.size());
  bool matched = true;
  for (size_t i = 0; i < operands.size() && matched; i++) matched = interpolate(a->a[i], b->a[i], k, operands[i]);
  if (!matched) {  // operands of commutative operations are in no particular order
    if (operands.size() != 2 || (a->op != Op::FAdd && a->op != Op::FMul)) return false;
    if (!interpolate(a->a[0], b->a[1], k, operands[0]) || !interpolate(a->a[1], b->a[0], k, operands[1])) return false;
  }
  switch (a->k) {
    case Kind::Int: out = make_int(p, a->ty); return true;
    case Kind::Load: out = make_load(p, a->ty, a->aux); return true;
    case Kind::IntToFloat: out = make_int_to_float(p, a->ty); return true;
    case Kind::Op: out = make_op(a->op, a->ty, operands); return true;
    case Kind::AtLeastZero: out = make_ge0(p); return true;
    default: return false;
  }
}

// The minimum or maximum of a constant, operand number `bound`, and something else.
static bool is_clamp(E e, size_t& bound) {
  if (!e || e->k != Kind::Op || (e->op != Op::IMin && e->op != Op::IMax)) return false;
  for (bound = 0; bound < 2; bound++)
    if (e->a[bound]->k == Kind::Int && e->a[bound]->p.is_constant() && e->a[1 - bound]->k == Kind::Int) return true;
  return false;
}
// Product of the same number of symbols, where atoms may differ and are interpolated.
static bool interpolate_factors(Mono a, Mono b, int64_t c, int k, Poly& out) {
  const int n = degree(a);
  if (degree(b) != n) return false;
  int fa[4], fb[4];
  for (int i = 0; i < n; i++) fa[i] = factor(a, i), fb[i] = factor(b, i);
  std::sort(fb, fb + n);
  do {
    Poly product = constant(c);
    bool ok = true;
    for (int i = 0; i < n && ok; i++) {
      E e = nullptr;
      if (fa[i] == fb[i]) product = product * symbol(fa[i]);
      else if ((ok = symbol_info(fa[i]).k == SymbolKind::Atom && symbol_info(fb[i]).k == SymbolKind::Atom &&
                     interpolate(symbol_info(fa[i]).e, symbol_info(fb[i]).e, k, e)))
        product = product * poly_of(e);
    }
    if (ok) { out = product; return true; }
  } while (std::next_permutation(fb, fb + n));
  return false;
}
// The terms without atoms of a and b are interpolated linearly, the terms with atoms pairwise.
static bool interpolate(const Poly& a, const Poly& b, int k, Poly& out) {
  if (a == b) { out = a; return true; }
  const auto has_atom = [](Mono m) {
    for (int i = 0; i < 4 && factor(m, i); i++)
      if (symbol_info(factor(m, i)).k == SymbolKind::Atom) return true;
    return false;
  };
  Poly plain_a, plain_b, atoms_a, atoms_b;
  for (const auto& x : a.terms) (has_atom(x.first) ? atoms_a : plain_a).terms.push_back(x);
  for (const auto& x : b.terms) (has_atom(x.first) ? atoms_b : plain_b).terms.push_back(x);
  out = plain_a + symbol(k) * (plain_b - plain_a);
  if (atoms_a == atoms_b) { out = out + atoms_a; return true; }

  if (atoms_a.terms.size() == 1 && atoms_b.terms.empty() && degree(atoms_a.terms[0].first) == 1) {
    // c max(lo, i) in copy 0 but c (i + d) in copy 1, because i + d >= lo there
    const int64_t c = atoms_a.terms[0].second;
    const E clamp = symbol_info(factor(atoms_a.terms[0].first, 0)).e;
    size_t bound = 0;
    if (!is_clamp(clamp, bound)) return false;
    const Poly i = clamp->a[1 - bound]->p;
    Poly d = plain_b - plain_a - i * c;
    for (auto& x : d.terms) {
      if (x.second % c) return false;
      x.second /= c;
    }
    out = plain_a + poly_of(make_op(clamp->op, clamp->ty, {clamp->a[bound], make_int(i + symbol(k) * d, clamp->ty)})) * c;
    return true;
  }
  if (atoms_a.terms.empty() && atoms_b.terms.size() == 1) {  // the other way round
    if (!interpolate(b, a, k, out)) return false;
    out = replace(out, k, constant(1) - symbol(k));
    return true;
  }
  if (atoms_a.terms.size() != atoms_b.terms.size()) return false;
  std::vector<bool> used(atoms_b.terms.size());
  for (const auto& x : atoms_a.terms) {
    bool found = false;
    for (size_t j = 0; j < used.size() && !found; j++) {
      Poly product;
      if (used[j] || atoms_b.terms[j].second != x.second || !interpolate_factors(x.first, atoms_b.terms[j].first, x.second, k, product)) continue;
      out = out + product;
      used[j] = found = true;
    }
    if (!found) return false;
  }
  return true;
}
// The same for a step or a whole inner loop. Guards that differ are left out: with_guards_of() adds them.
static bool interpolate(const Step& a, const Step& b, int k, Step& out) {
  if (a.loop != b.loop || a.op != b.op || !a.y != !b.y) return false;
  out = a;
  if (a.guard != b.guard) out.guard = nullptr;
  if (a.loop) {
    if (!(a.T == b.T) || a.body.size() != b.body.size() || a.guard != b.guard) return false;
    for (size_t i = 0; i < a.body.size(); i++)
      if (!interpolate(a.body[i], replace(b.body[i], b.counter, symbol(a.counter)), k, out.body[i])) return false;
    return true;
  }
  if (!a.y) return interpolate(a.x, b.x, k, out.x);
  if (interpolate(a.x, b.x, k, out.x) && interpolate(a.y, b.y, k, out.y)) return true;
  return interpolate(a.x, b.y, k, out.x) && interpolate(a.y, b.x, k, out.y);
}

// ---- equality up to the names of counters ---------------------------------------------------------------------------------------------------------

static bool same_steps(const Steps& a, const Steps& b) { return std::equal(a.begin(), a.end(), b.begin(), b.end(), same_step); }
bool same_step(const Step& a, const Step& b) {
  if (identical(a, b)) return true;
  if (a.loop != b.loop) return false;
  if (a.loop) return a.T == b.T && a.body.size() == b.body.size() && same_steps(a.body, replace(b.body, b.counter, symbol(a.counter)));
  return a.op == b.op && a.guard == b.guard && a.y && a.x == b.y && a.y == b.x;  // the factors of a product
}
bool same_value(E a, E b) {
  if (a == b) return true;
  count_visit();
  if (!a || !b || a->k != b->k || a->ty != b->ty || a->op != b->op) return false;
  if (a->k == Kind::Int) {
    const E x = sole_atom(a->p), y = sole_atom(b->p);
    return x && y && x->k == Kind::Fold && same_value(x, y);
  }
  if (a->k == Kind::Fold) return a->a[0] == b->a[0] && same_steps(a->steps, b->steps);
  return a->k == Kind::Op && std::equal(a->a.begin(), a->a.end(), b->a.begin(), b->a.end(), same_value);
}

// ---- clamps and guards that only some copies have -------------------------------------------------------------------------------------------------

// An index clamped to [lo, hi] becomes max(lo, i) in the first copies and min(hi, i) in the last ones, and of the guard lo <= i <= hi only one half is left.
// `f` is a formula over the copy number k, `b` is what copy number `at` looks like. These functions return versions of f that also have the clamps and guards
// seen in b. They are guesses, like everything here.

static std::vector<Steps> with_clamps_of(const Steps& f, int k, const Steps& b, const Poly& at) {
  const auto clamps_in = [](const Steps& v) {
    std::vector<int> found;
    const auto look = [&found](int s) {
      size_t bound;
      if (symbol_info(s).k == SymbolKind::Atom && is_clamp(symbol_info(s).e, bound) && std::find(found.begin(), found.end(), s) == found.end()) found.push_back(s);
      return false;
    };
    for (const Step& n : v) uses(n, look, no_expr);
    return found;
  };
  const std::vector<int> mine = clamps_in(f), theirs = clamps_in(b);
  std::vector<Steps> r;
  for (int x : mine)
    for (int y : theirs) {
      const E X = symbol_info(x).e, Y = symbol_info(y).e;
      size_t bx, by;
      if (!is_clamp(X, bx) || !is_clamp(Y, by) || X->op == Y->op || X->ty != Y->ty) continue;
      // Both belong to one index i: X = clamp(i(k) - c) and Y = clamp(i(at) - d). In terms of X, the bound of Y moves by d - c.
      const Poly move = replace(X->a[1 - bx]->p, k, at) - Y->a[1 - by]->p;
      if (move.is_constant()) r.push_back(replace(f, x, poly_of(make_op(Y->op, Y->ty, {make_int(Y->a[by]->p + move, Y->ty), X}))));
    }
  return r;
}
// The thread id that k is added to in the address of a load, or 0.
static int thread_moved_by(const Step& n, int k) {
  int found = 0;
  uses(n, no_symbol, [&](E e) {
    if (e->k != Kind::Load || found) return false;
    if (const int64_t c = linear_coef(e->p, k))
      for (const auto& t : e->p.terms)
        if (degree(t.first) == 1 && t.second == c && symbol_info(factor(t.first, 0)).k == SymbolKind::Gid) found = factor(t.first, 0);
    return false;
  });
  return found;
}
static Steps with_guards_of(const Steps& f, int k, const Steps& b, const Poly& at) {  // empty if there is no such version
  Steps r = f;
  for (size_t i = 0; i < f.size(); i++) {
    if (f[i].loop != b[i].loop) return {};
    if (f[i].loop) {
      if (f[i].body.size() != b[i].body.size()) return {};
      r[i].body = with_guards_of(f[i].body, k, replace(b[i].body, b[i].counter, symbol(f[i].counter)), at);
      if (r[i].body.empty()) return {};
    } else if (b[i].guard && b[i].guard != f[i].guard) {
      const int thread = thread_moved_by(f[i], k);
      if (!thread) return {};
      const E g = replace(b[i].guard, thread, symbol(thread) + symbol(k) - at);
      r[i].guard = f[i].guard ? make_and(f[i].guard, g) : g->k == Kind::True ? nullptr : g;
    }
  }
  return r;
}
static std::vector<Steps> widened(const Steps& f, int k, const Steps& b, const Poly& at) {
  std::vector<Steps> r = with_clamps_of(f, k, b, at);
  if (Steps g = with_guards_of(f, k, b, at); !g.empty()) r.push_back(std::move(g));
  return r;
}

// ---- the canonical form ---------------------------------------------------------------------------------------------------------------------------

static void normalise(Steps& v);

// for (i < T) for (j < n) f(i n + j)  is  for (k < T n) f(k).
static bool flatten(Step& loop) {
  if (loop.body.size() != 1 || !loop.body[0].loop || !loop.body[0].T.is_constant()) return false;
  const Step inner = loop.body[0];
  const int64_t n = inner.T.constant_term();
  const Poly T = loop.T * n;
  const int k = new_counter(T);
  const Steps f = replace(replace(inner.body, loop.counter, Poly()), inner.counter, symbol(k));
  if (!same_steps(replace(f, k, symbol(loop.counter, n) + symbol(inner.counter)), inner.body)) return false;
  loop.counter = k, loop.T = T, loop.body = f;
  return true;
}
// A body that is u copies of something shorter: one loop with u times the rounds.
static bool undo_unrolling(Step& loop) {
  const size_t n = loop.body.size();
  for (size_t length = 1; length <= n / 2; length++) {
    if (n % length) continue;
    const int64_t u = int64_t(n / length);
    const int k = new_counter(loop.T * u);
    Substitution s;  // the counter of the unrolled loop is k / u
    s.symbols[loop.counter] = symbol(k);
    s.den = int(u);
    s.den_symbol = loop.counter;
    Steps f;
    for (size_t i = 0; i < length; i++) f.push_back(substitute(loop.body[i], s));
    bool same = !s.fail;
    for (int64_t copy = 0; copy < u && same; copy++) {
      const auto at = loop.body.begin() + copy * int64_t(length);
      same = same_steps(replace(f, k, symbol(loop.counter, u) + constant(copy)), Steps(at, at + int64_t(length)));
    }
    if (!same) continue;
    loop.counter = k, loop.T = loop.T * u, loop.body = f;
    return true;
  }
  return false;
}
// Loop a, then `next`, which should be what a's body does in the rounds a.T, a.T + 1, ..; `counter` counts them, or is 0 if next is a single round. Returns a formula
// over k that covers both. A formula is simplified for the range of its own counter (a clamp that never acts is gone), so each test has to run on the range of
// the other part.
static Steps continuation(const Step& a, const Steps& next, int counter, int k) {
  const Poly round = counter ? a.T + symbol(counter) : a.T;
  if (same_steps(next, replace(a.body, a.counter, round))) return replace(a.body, a.counter, symbol(k));
  if (counter && same_steps(a.body, replace(next, counter, symbol(a.counter) - a.T))) return replace(next, counter, symbol(k) - a.T);
  for (const Steps& f : widened(replace(a.body, a.counter, symbol(k)), k, next, round))
    if (same_steps(next, replace(f, k, round)) && same_steps(a.body, replace(f, k, symbol(a.counter)))) return f;
  return {};
}
// Joins the loop v[i] with what comes before or after it.
static bool join_neighbours(Steps& v, size_t i) {
  Step& a = v[i];
  const size_t length = a.body.size();
  const auto take = [&a](Steps f, int k, const Poly& T) { a.body = std::move(f), a.counter = k, a.T = T; };
  if (i + 1 < v.size() && v[i + 1].loop && v[i + 1].body.size() == length) {
    const Poly T = a.T + v[i + 1].T;
    const int k = new_counter(T);
    if (Steps f = continuation(a, v[i + 1].body, v[i + 1].counter, k); !f.empty()) {
      take(std::move(f), k, T);
      v.erase(v.begin() + long(i) + 1);
      return true;
    }
  }
  const auto at = v.begin() + long(i);
  if (i + length < v.size() && !v[i + 1].loop) {  // one more round behind it
    const Poly T = a.T + constant(1);
    const int k = new_counter(T);
    if (Steps f = continuation(a, Steps(at + 1, at + 1 + long(length)), 0, k); !f.empty()) {
      take(std::move(f), k, T);
      v.erase(at + 1, at + 1 + long(length));
      return true;
    }
  }
  if (i >= length && !v[i - 1].loop && same_steps(Steps(at - long(length), at), replace(a.body, a.counter, constant(-1)))) {  // one in front of it
    const Poly T = a.T + constant(1);
    const int k = new_counter(T);
    take(replace(a.body, a.counter, symbol(k) - constant(1)), k, T);
    v.erase(at - long(length), at);
    return true;
  }
  return false;
}
// Three or more steps, or equal inner loops, at a constant distance become a loop.
static bool roll(Steps& v, size_t i) {
  const int k = new_counter(constant(1 << 20));
  Steps f(1);
  if (!interpolate(v[i], v[i + 1], k, f[0]) || identical(v[i], v[i + 1])) return false;
  const auto holds = [&](const Steps& g, size_t copy) {
    return i + copy < v.size() && !g.empty() && same_step(replace(g[0], k, constant(int64_t(copy))), v[i + copy]);
  };
  if (v[i].guard != v[i + 1].guard || v[i].loop)
    for (size_t copy = 0; copy < 2 && !f.empty(); copy++)
      if (!holds(f, copy)) f = with_guards_of(f, k, {v[i + copy]}, constant(int64_t(copy)));
  if (!holds(f, 0) || !holds(f, 1)) return false;
  if (!holds(f, 2))
    for (const Steps& g : widened(f, k, {v[i + 2]}, constant(2)))
      if (holds(g, 0) && holds(g, 1) && holds(g, 2)) { f = g; break; }
  size_t n = 2;
  while (holds(f, n)) n++;
  if (n < 3) return false;
  ctx->symbols[size_t(k)].T = constant(int64_t(n));
  ctx->symbols[size_t(k)].hi = Int128(n) - 1;
  Step loop;
  loop.loop = true, loop.counter = k, loop.T = constant(int64_t(n)), loop.body = std::move(f);
  v.erase(v.begin() + long(i) + 1, v.begin() + long(i + n));
  v[i] = std::move(loop);
  return true;
}
// One rewrite, if there is any.
static bool improve(Steps& v) {
  for (size_t i = 0; i < v.size(); i++) {
    if (!v[i].loop) continue;
    do normalise(v[i].body);
    while (flatten(v[i]) || undo_unrolling(v[i]));
    if (!v[i].T.is_zero() && !(v[i].T == constant(1))) continue;
    const Steps once = v[i].T.is_zero() ? Steps() : replace(v[i].body, v[i].counter, Poly());
    v.erase(v.begin() + long(i));
    v.insert(v.begin() + long(i), once.begin(), once.end());
    return true;
  }
  for (size_t i = 0; i < v.size(); i++)
    if (v[i].loop && join_neighbours(v, i)) return true;
  for (size_t i = 0; i + 2 < v.size(); i++)
    if (roll(v, i)) return true;
  return false;
}
static void normalise(Steps& v) {
  while (improve(v)) {}
}

// Integer sums commute, so c += load(a) + load(b) may become two steps, in the order of the addresses: then an unrolled sum can be rolled up again. Done only if
// all terms look alike: products of loads from the same buffers.
static bool alike_terms(const Poly& p, std::vector<std::pair<int64_t, Poly>>& parts) {
  std::vector<int> first;
  for (const auto& x : p.terms) {
    const int n = degree(x.first);
    if (!n || (x.second != 1 && x.second != -1)) return false;
    std::vector<int> buffers;
    int64_t offset = 0;
    for (int i = 0; i < n; i++) {
      const Symbol& S = symbol_info(factor(x.first, i));
      if (S.k != SymbolKind::Atom || S.e->k != Kind::Load) return false;
      int base = 0;
      for (const auto& y : S.e->p.terms)
        if (degree(y.first) == 1 && symbol_info(factor(y.first, 0)).k == SymbolKind::Base) base = factor(y.first, 0);
      buffers.push_back(base);
      offset += S.e->p.constant_term();
    }
    std::sort(buffers.begin(), buffers.end());
    if (parts.empty()) first = buffers;
    else if (buffers != first) return false;
    Poly one;
    one.terms.push_back(x);
    parts.push_back({offset, one});
  }
  std::stable_sort(parts.begin(), parts.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
  return true;
}
static void split_integer_sums(Steps& v) {
  Steps r;
  for (Step& n : v) {
    if (n.loop) split_integer_sums(n.body);
    std::vector<std::pair<int64_t, Poly>> parts;
    if (n.loop || n.op != StepOp::IAdd || n.x->k != Kind::Int || n.x->p.terms.size() < 2 || !alike_terms(n.x->p, parts)) {
      r.push_back(std::move(n));
      continue;
    }
    for (const auto& part : parts) {
      r.push_back(n);
      r.back().x = make_int(part.second, n.x->ty);
    }
  }
  v = std::move(r);
}

E make_fold(E init, Steps steps) {
  if (is_unknown(init)) return init;
  if (init->k == Kind::Int)
    if (const E q = sole_atom(init->p); q && q->k == Kind::Fold && q->ty == init->ty) init = q;
  split_integer_sums(steps);
  if (init->k == Kind::Fold) {
    steps.insert(steps.begin(), init->steps.begin(), init->steps.end());
    init = init->a[0];
  }
  normalise(steps);
  if (steps.empty()) return init;
  Expr e = node(Kind::Fold, init->ty);
  e.a = {init};
  e.steps = std::move(steps);
  return intern(std::move(e));
}

// ---- recurrences ----------------------------------------------------------------------------------------------------------------------------------

// A loop unrolled u times and the loop over the remaining rounds are one loop again:
//   init -> [step^u] x T' -> [step] x T    becomes    init -> [step] x (u T' + T).
// Proved by composing the step of the remainder u times and comparing with the body of the main loop.
static E join_remainder(int which, const std::vector<E>& init, const std::vector<E>& step, const std::vector<E>& ph, int t, const Poly& T) {
  const size_t states = init.size();
  E main = nullptr;  // the start values are states of the main loop; the node with the most states has all of them
  for (E x : init) {
    const E r = recurrence_of(x);
    if (!r) return nullptr;
    if (!main || r->a.size() > main->a.size()) main = r;
  }
  const RecurrenceView M(main);
  if (size_t(M.states) != states) return nullptr;
  std::vector<int> at;  // start value i is state at[i] of M
  for (E x : init) {
    const RecurrenceView V(recurrence_of(x));
    if (!(V.T() == M.T())) return nullptr;
    int mine = -1;
    for (int i = 0; i < V.states; i++) {
      int q = 0;
      while (q < M.states && M.ph(q) != V.ph(i)) q++;
      if (q == M.states || M.init(q) != V.init(i) || replace(V.step(i), V.t(), symbol(M.t())) != M.step(q)) return nullptr;
      if (i == V.e->aux) mine = q;
    }
    at.push_back(mine);
  }
  for (int u = 2; u <= 8; u++) {
    const Poly before = M.T() * u;  // rounds before the remainder loop
    if (!is_unrolled(M, at, step, ph, t, u, -before)) continue;
    const Poly all = before + T;
    const int k = new_counter(all);
    std::vector<E> joined_init, joined_step;
    for (size_t i = 0; i < states; i++) {
      joined_init.push_back(M.init(at[i]));
      joined_step.push_back(replace(step[i], t, symbol(k) - before));
    }
    return make_recurrence(which, joined_init, joined_step, ph, k, all);
  }
  return nullptr;
}
E make_recurrence(int which, const std::vector<E>& init, const std::vector<E>& step, const std::vector<E>& ph, int t, const Poly& T) {
  for (const auto* v : {&init, &step})
    for (E x : *v)
      if (is_unknown(x)) return x;
  if (T.is_zero()) return init[size_t(which)];
  try {
    if (const E j = join_remainder(which, init, step, ph, t, T)) return j;
  } catch (const Refusal&) {}  // the composed step grew too large; the recurrence itself is still right
  Expr e = node(Kind::Recurrence, init[size_t(which)]->ty);
  e.aux = which;
  for (const auto* v : {&init, &step, &ph}) e.a.insert(e.a.end(), v->begin(), v->end());
  Step loop;
  loop.loop = true, loop.counter = t, loop.T = T;
  e.steps = {loop};
  return intern(std::move(e));
}

}  // namespace gw::lift
