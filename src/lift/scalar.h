// scalar.h - LLVM instructions on symbolic values. Private to lift.
//
// Every function returns either an expression that equals the result of the instruction for all threads and iterations of the current path, or an Unknown with
// the reason. An Unknown that nobody uses does no harm.
#pragma once
#include "lift/expression.h"

namespace llvm {
class BinaryOperator;
class CallInst;
class CastInst;
class Constant;
class Type;
}  // namespace llvm

namespace gw::lift {

Ty type_of(const llvm::Type* t);  // throws Refusal for vectors, aggregates and exotic widths; pointers are I64
E constant_value(const llvm::Constant* c);
E as_integer(E e);  // an integer expression in its usual form, a Kind::Int node; anything else unchanged
E binary(const llvm::BinaryOperator* I, E a, E b);
E convert(const llvm::CastInst* I, E a);
E compare(int icmp_predicate, E a, E b);  // llvm::CmpInst::Predicate
// Calls that only compute something, with arguments `a`. Thread positions and barriers are not among them. Null if the function is not known.
E pure_call(const llvm::CallInst* C, const std::vector<E>& a);

}  // namespace gw::lift
