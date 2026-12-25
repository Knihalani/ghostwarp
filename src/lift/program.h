// program.h - elementwise expressions, evaluated for blocks of consecutive index values. Private to lift.
//
// Bit-exact: one IEEE operation per node, in the mode of the calling thread. Integers are represented by their low 32 bits; wider ones are accepted where that is
// enough, or where their range fits. Built once per plan (add), then run by many threads, each with a Run of its own.
#pragma once
#include <memory>

#include "lift/patterns.h"
#include "lift/program_code.h"

namespace gw::lift {

class Program {
 public:
  // axis: the symbol that varies inside a block. outer: symbols that are fixed while a block runs.
  explicit Program(int axis, std::vector<int> outer = {}) : axis_(axis), outer_(std::move(outer)) {}
  // Lets e (an accumulation, a loop-carried placeholder) be an input that the caller supplies.
  void bind_input(E e, int input) { inputs_[e] = input; }
  int add(E e);  // the register that holds e. May be called for several expressions, which then share their common parts. Throws Refusal

  bool is_plain_load(int reg, int bytes) const;            // loads consecutive elements
  bool is_product_of_loads(int reg, int& a, int& b) const;
  bool has_streams() const;                                // some load walks along the axis
  int slot_of_load(int reg) const { return slots_[size_t(reg)]; }
  size_t size() const { return code_.size(); }
  double ns_per_element() const;                           // rough

  // The state of one thread. Allocates in the constructor only; bind() and block() are safe inside regions.
  class Run {
   public:
    explicit Run(const Program& p);
    void bind(const Pointers& pointers, const int64_t* outer = nullptr);  // values of the outer symbols, in their order
    void block(int64_t first, int n, const float* const* inputs = nullptr, int64_t stride = 1);  // n <= kBlock
    const float* reg(int r) const { return value_[size_t(r)]; }
    const char* base(int r) const { return base_[size_t(r)]; }

   private:
    const Program& p_;
    std::unique_ptr<float[]> memory_;
    float* registers_;                                     // aligned
    std::vector<const float*> value_;
    std::vector<const char*> base_;
  };
  // One Run per worker slot. They refer to the program; the result keeps it alive.
  static std::shared_ptr<std::vector<Run>> runs(std::shared_ptr<const Program> program);

 private:
  int push(const Instruction& o, const std::vector<std::pair<int, int64_t>>& outer = {}, int slot = -1);
  int constant_register(uint32_t bits);
  int apply(Code code, int a, int b = -1, int c = -1);
  int load(E e);
  int narrow(E e);
  int integer_symbol(int s, bool exact);
  void polynomial(const Poly& p, Instruction& o, bool exact);  // exact: the 64-bit value matters, not only its low half
  int add_operation(E e);

  int axis_;
  std::vector<int> outer_;
  std::vector<Instruction> code_;
  std::vector<Term> terms_;
  std::vector<int> slots_;                                                // per instruction: pointer slot of loads
  std::vector<std::vector<std::pair<int, int64_t>>> outer_strides_;       // per instruction: loads move by stride * outer value
  std::map<E, int> known_, inputs_;
  std::map<int, int> known_symbols_;
};

}  // namespace gw::lift
