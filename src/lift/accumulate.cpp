// Reads the new value of a loop-carried variable as a list of accumulation steps.
#include <algorithm>

#include "lift/evaluate_internal.h"

namespace gw::lift {

void guard_step(Step& n, E condition) {
  if (!n.loop) n.guard = n.guard ? make_and(n.guard, condition) : condition;
  for (Step& b : n.body) guard_step(b, condition);
}

static Step step(StepOp op, E x, E y = nullptr) {
  Step n;
  n.op = op, n.x = x, n.y = y;
  return n;
}
static StepOp step_of(Op op) {  // of operations that commute; Add if there is none
  switch (op) {
    case Op::FMul: return StepOp::Mul;
    case Op::FMin: return StepOp::FMin;
    case Op::FMax: return StepOp::FMax;
    case Op::IMin: return StepOp::IMin;
    case Op::IMax: return StepOp::IMax;
    case Op::UMin: return StepOp::UMin;
    case Op::UMax: return StepOp::UMax;
    case Op::IAnd: return StepOp::IAnd;
    case Op::IOr: return StepOp::IOr;
    case Op::IXor: return StepOp::IXor;
    default: return StepOp::Add;
  }
}

// previous + rest
static bool integer_sum(E e, E previous, std::vector<Step>& out) {
  int inner = 0;
  for (const auto& x : e->p.terms) {
    if (degree(x.first) != 1 || x.second != 1) continue;
    const Symbol& S = symbol_info(factor(x.first, 0));
    if (S.k == SymbolKind::Atom && uses(S.e, previous)) { inner = factor(x.first, 0); break; }
  }
  if (!inner) return false;
  const Poly rest = e->p - symbol(inner);
  if (uses(rest, no_symbol, [previous](E x) { return x == previous; }) || !as_accumulation(symbol_info(inner).e, previous, out)) return false;
  if (!rest.is_zero()) out.push_back(step(StepOp::IAdd, make_int(rest, e->ty)));
  return true;
}
static bool operation(E e, E previous, std::vector<Step>& out) {
  const bool in0 = uses(e->a[0], previous), in1 = e->a.size() > 1 && uses(e->a[1], previous);
  if (e->op == Op::Fma) {
    if (in0 || in1 || !as_accumulation(e->a[2], previous, out)) return false;
    out.push_back(step(StepOp::Fma, e->a[0], e->a[1]));
    return true;
  }
  if (e->op == Op::FSub) {
    if (in1 || !as_accumulation(e->a[0], previous, out)) return false;
    out.push_back(step(StepOp::Sub, e->a[1]));
    return true;
  }
  const StepOp op = step_of(e->op);
  if (in0 == in1 || (op == StepOp::Add && e->op != Op::FAdd) || !as_accumulation(e->a[in1], previous, out)) return false;
  out.push_back(step(op, e->a[!in1]));
  return true;
}
// compare(x, previous) ? x : previous, in any spelling.
static bool compared_extreme(E e, E previous, bool previous_first, std::vector<Step>& out) {
  const E kept = previous_first ? e->a[1] : e->a[2], x = previous_first ? e->a[2] : e->a[1], left = e->a[0]->a[0], right = e->a[0]->a[1];
  if (!((left == x && right == kept) || (left == kept && right == x))) return false;
  // Which relations of x to the accumulator make x the new value? Bits: 1 equal, 2 greater, 4 less, 8 unordered.
  int take = e->a[0]->aux & 15;
  if (previous_first) take = ~take & 15;
  if (left == kept) take = (take & 9) | (take & 2) << 1 | (take & 4) >> 1;
  StepOp op;
  switch (take) {
    case 4: op = StepOp::FMinX; break;
    case 13: op = StepOp::FMinC; break;
    case 2: op = StepOp::FMaxX; break;
    case 11: op = StepOp::FMaxC; break;
    default: return false;
  }
  if (!as_accumulation(kept, previous, out)) return false;
  out.push_back(step(op, x));
  return true;
}
static bool conditional(E e, E previous, std::vector<Step>& out) {
  const bool first = uses(e->a[1], previous), second = uses(e->a[2], previous);
  if (first != second && e->a[0]->k == Kind::FCmp) return compared_extreme(e, previous, first, out);
  if (uses(e->a[0], previous)) return false;
  std::vector<Step> x, y;
  if (!as_accumulation(e->a[1], previous, x) || !as_accumulation(e->a[2], previous, y)) return false;
  // Steps common to both branches come first, then what only one of them does. An unrolled `if (..) s += ..` looks like that.
  size_t common = 0;
  while (common < x.size() && common < y.size() && same_step(x[common], y[common])) common++;
  out.insert(out.end(), x.begin(), x.begin() + long(common));
  for (const auto& [branch, condition] : {std::pair(&x, e->a[0]), std::pair(&y, make_not(e->a[0]))})
    for (size_t i = common; i < branch->size(); i++) {
      guard_step((*branch)[i], condition);
      out.push_back((*branch)[i]);
    }
  return out.size() < 1000;
}
// The previous value itself, or the signed number that its bits stand for: the steps look at bits only.
static bool is_previous(E e, E previous) {
  if (e == previous) return true;
  return e->k == Kind::Int && e->ty == previous->ty && bits_of(e->ty) <= 32 && uses(e, previous) && e->p == signed_representative(poly_of(previous), bits_of(e->ty));
}
bool as_accumulation(E e, E previous, std::vector<Step>& out) {
  if (is_previous(e, previous)) return true;
  switch (e->k) {
    case Kind::Int: return integer_sum(e, previous, out);
    case Kind::Op: return operation(e, previous, out);
    case Kind::Select: return conditional(e, previous, out);
    case Kind::Fold:
      if (std::any_of(e->steps.begin(), e->steps.end(), [&](const Step& n) { return uses(n, previous); })) return false;
      if (!as_accumulation(e->a[0], previous, out)) return false;
      out.insert(out.end(), e->steps.begin(), e->steps.end());
      return true;
    default: return false;
  }
}

}  // namespace gw::lift
