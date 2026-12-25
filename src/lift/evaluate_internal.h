// evaluate_internal.h - shared by the files that implement evaluate.h.
#pragma once
#include "lift/evaluate.h"

namespace llvm {
class ICmpInst;
}

namespace gw::lift {

// Appends the steps that lead from `previous` to e: the accumulation "e = ((previous op x) op y) ..". False if e has another form.
bool as_accumulation(E e, E previous, std::vector<Step>& out);
void guard_step(Step& n, E condition);

// The number of rounds of `do {..} while (continues(x, y))`, counted by the symbol t: the first t for which "x predicate y" is false, with x and y affine in t.
// Proves that neither side wraps before. Throws if there is no closed form.
Poly first_failure(int icmp_predicate, E x, E y, int t);

}  // namespace gw::lift
