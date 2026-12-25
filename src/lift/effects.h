// effects.h - reasoning about stores: which of them can meet, and which are one. Private to lift.
#pragma once
#include "lift/evaluate.h"

namespace gw::lift {

// Splits an address into the symbol of its buffer and a byte offset. Throws if there is no such buffer, or more than one.
int split_address(const Poly& address, Poly& offset);

// Accesses of a_bytes at address a and b_bytes at address b never overlap, for all values of the symbols in them.
bool disjoint(const Poly& a, int a_bytes, const Poly& b, int b_bytes);
// Different iterations of these loops write cells that do not overlap.
bool injective(const Poly& address, int bytes, const std::vector<Dim>& loops);
// Which iteration of `loops` stored to the cell at `target`? Solves stored(counters) == target exactly, as a mixed-radix number, or fails. Every solution is
// proved to be an iteration of the loops, and no other iteration touches any byte of the cell.
bool solve_store(Poly stored, const std::vector<Dim>& loops, const Poly& target, int bytes, std::map<int, Poly>& solution);

// The stores in effects[from..) have just been appended; these undo what compilers do to loops.
void reroll_effects(std::vector<Effect>& v, int counter);        // x[4t], x[4t+1], x[4t+2], x[4t+3] for t < T  ->  x[k] for k < 4T
void join_tail(std::vector<Effect>& v, size_t from);             // x[k] for k < A, then x[A + r] for r < B     ->  x[k] for k < A + B
void drop_overwritten(std::vector<Effect>& v, size_t from);      // stores that the last one replaces before anybody can look

}  // namespace gw::lift
