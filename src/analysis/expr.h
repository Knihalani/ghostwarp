// expr.h - building, simplifying, printing and bounding expression trees. Private to module analysis (and used by its tests). No LLVM.
//
// Values. An Expr is evaluated in 64-bit two's complement. A value of a narrower type is represented by any number that is congruent to it modulo
// 2^width; a cast (SExt, ZExt) picks the one with the meaning. So sums and products of narrow values need no casts inside, only where the value is widened,
// compared, divided, or fed to min and max.
//
// Conditions. A guard is an integer that is >= 0 exactly when the condition holds. SMin is "and", SMax is "or", Unknown is "maybe".
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "analysis/footprint.h"

namespace gw::analysis {

bool equal(const Expr& a, const Expr& b);
bool any_of(const Expr& e, const std::function<bool(const Expr&)>& test);  // some node of the tree satisfies `test`
std::string to_string(const Expr& e, const KernelInfo* k = nullptr);       // for messages and tests, not parsed by anybody

// Makes trees in a normal form: sums and products are flat, constants folded and distributed over sums, equal terms merged, loops start at 0, and
// ctaid*ntid + tid is written as the global id. Symbols from `opaque_base()` on are free for the caller, who must remove them before he hands the tree out.
class ExprBuilder {
 public:
  explicit ExprBuilder(int nslots) : nslots_(nslots) {}

  int nslots() const { return nslots_; }
  int launch_symbol(int s) const { return nslots_ + s; }  // s: LaunchSymbol + axis
  int opaque_base() const { return nslots_ + kLaunchSymbols; }

  Expr sym(int index, uint8_t bits = 64) const { return Expr::symbol(index, bits); }
  Expr launch(int s) const { return Expr::symbol(launch_symbol(s), 32); }
  Expr add(std::vector<Expr> terms) const;
  Expr add(Expr a, Expr b) const { return add(std::vector<Expr>{std::move(a), std::move(b)}); }
  Expr sub(Expr a, Expr b) const { return add(std::move(a), mul(Expr::constant(-1), std::move(b))); }
  Expr mul(std::vector<Expr> factors) const;
  Expr mul(Expr a, Expr b) const { return mul(std::vector<Expr>{std::move(a), std::move(b)}); }
  Expr cast(Expr::Kind kind, uint8_t bits, Expr e) const;
  Expr min_max(Expr::Kind kind, std::vector<Expr> operands) const;
  Expr div(Expr::Kind kind, Expr a, Expr b) const;
  // start + step * {0..last}. `id` names the loop: counters of different loops stay apart even if they run equally far. Stored in Expr::c.
  Expr loop(int64_t id, Expr start, Expr step, Expr last) const;

  Expr both(Expr a, Expr b) const;                    // conditions: and
  Expr either(Expr a, Expr b) const;                  // conditions: or
  static Expr always() { return Expr::constant(0); }
  static Expr never() { return Expr::constant(-1); }

  // Bounds that hold in every launch, from the widths of the slots and the limits of launch shapes.
  Interval static_range(const Expr& e) const;
  Expr replace(const Expr& e, const std::function<const Expr*(const Expr&)>& with) const;  // bottom up, simplifying again; null keeps a node

 private:
  int nslots_;
};

// The terms of a sum; a tree that is no sum is one term.
std::vector<Expr> terms_of(const Expr& e);
// Splits a term into a constant factor and the rest.
int64_t split_constant(const Expr& term, Expr* rest);

// Interval arithmetic that fails on overflow of 64 bits instead of wrapping. Shared by trees and by bound plans.
Interval add(const Interval& a, const Interval& b);
Interval mul(const Interval& a, const Interval& b);
Interval cast_range(Expr::Kind kind, unsigned bits, const Interval& x);
Interval div_range(Expr::Kind kind, const Interval& x, const Interval& d);
Interval min_max_range(Expr::Kind kind, const Interval& a, const Interval& b);

}  // namespace gw::analysis
