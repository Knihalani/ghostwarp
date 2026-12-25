// real.h - expressions as polynomials over the real numbers. Private to lift, and only for matchers that need a relaxation: here x + y - y is x.
#pragma once
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

#include "lift/expression.h"

namespace gw::lift {

// Sum of products: {factor -> exponent} -> coefficient. Factors below Real::kAtoms are integer symbols, the others are atoms of a Real.
struct RealPoly {
  std::map<std::map<int, int>, long double> terms;
};
class Real {
 public:
  enum Kind { Opaque, Sin, Cos, RSqrt };
  struct Atom {
    Kind kind;
    E e;           // Opaque
    RealPoly arg;  // the others
  };
  static constexpr int kAtoms = 1 << 20;
  std::vector<Atom> atoms;
  const Atom& atom(int factor) const { return atoms[size_t(factor - kAtoms)]; }

  RealPoly of(E e);
  RealPoly sum_of(const std::vector<Step>& body);  // what one round of an accumulation loop adds
  static RealPoly multiply(const RealPoly& a, const RealPoly& b);
  static RealPoly add(RealPoly a, const RealPoly& b, long double factor);
  std::string key(const RealPoly& p) const;        // equal keys: equal polynomials

 private:
  std::map<std::string, int> known_;
  std::unordered_map<E, RealPoly> done_;  // expressions share their parts: each is expanded once
  size_t kept_ = 0;                       // terms in done_
  RealPoly expand(E e);
  RealPoly atom_of(Kind k, E e, const RealPoly& arg, int exponent);
};

}  // namespace gw::lift
