// executor.h - private to the machine: the state of one launch. Methods are defined in executor.cpp (scheduling, memory, calls),
// instructions.cpp (everything a thread does alone), warp_ops.cpp and printf.cpp.
#pragma once
#include <random>

#include "machine.h"
#include "numbers.h"

namespace gwref {

struct Frame {
  const Function* function = nullptr;
  size_t pc = 0;
  std::vector<uint64_t> registers;
  std::vector<uint8_t> params;          // .param space: own parameters, own result, arguments of calls being prepared
  uint64_t local_base = 0;              // where the function's .local variables start in Thread::local
  const Instruction* call = nullptr;    // the call instruction that created this frame
  bool carry = false;                   // CC.CF
};

struct Thread {
  enum class State : uint8_t { Running, AtBarrier, AtWarpOp, Finished };
  State state = State::Running;
  std::vector<Frame> stack;
  std::vector<uint8_t> local;
  uint32_t tid[3] = {};
  uint32_t index = 0, lane = 0, warp = 0;
  const Instruction* waiting_at = nullptr;
  uint32_t member_mask = 0;             // of the warp operation it waits for
  bool barrier_predicate = false;       // operand of bar.red
  Frame& frame() { return stack.back(); }
};

// Who accessed a byte in the current launch: one thread, several threads of one block between two barriers, or several blocks.
struct Accessors {
  static constexpr uint32_t kSeveral = ~0u;
  uint32_t launch = 0, block = 0, thread = 0, epoch = 0;

  bool concurrent_with(const Accessors& me) const {
    if (launch != me.launch) return false;
    return block != me.block || (epoch == me.epoch && thread != me.thread);
  }
  void add(const Accessors& me) {
    bool same_launch = launch == me.launch, same_block = block == me.block;
    if (same_launch && !same_block) block = kSeveral;
    else if (same_launch && epoch == me.epoch && thread != me.thread) thread = kSeveral;
    else *this = me;
  }
  std::string str() const;
};
struct Shadow {
  Accessors readers, writers;
  bool atomic_write = false;
};

struct Block {
  uint32_t id[3] = {};
  uint32_t index = 0;
  uint32_t epoch = 1;                   // barriers passed: accesses in different epochs of one block are ordered
  std::vector<Thread> threads;
  std::vector<uint8_t> shared;
  std::vector<Shadow> shared_shadow;
};

class Launch {
 public:
  Launch(Machine& machine, const Function& kernel, Dim3 grid, Dim3 block, const std::vector<uint8_t>& params, uint64_t dynamic_shared);
  void run();

 private:
  static constexpr unsigned kWarp = 32;

  // ---- executor.cpp ----
  std::unique_ptr<Block> make_block(uint32_t index);
  bool advance(Block& b);                                     // one round of the scheduler; false: nobody could move
  bool run_threads(Block& b);
  bool release_barrier(Block& b);
  bool finished(const Block& b) const;
  [[noreturn]] void deadlock(Block& b);
  [[noreturn]] void fault(const Block& b, const Thread& t, const Instruction& in, const std::string& what) const;

  enum class Access : uint8_t { Read, Write, Atomic };
  // Checks the access and returns the host address. `data` is what a Write is going to store.
  uint8_t* memory(Block& b, Thread& t, const Instruction& in, Space space, uint64_t address, unsigned bytes, Access access, const void* data = nullptr);
  void check_race(Shadow& s, const Accessors& me, const Instruction& in, Access access, bool same_value, uint64_t address, bool shared);
  std::string read_string(Block& b, Thread& t, const Instruction& in, uint64_t address);
  bool call(Block& b, Thread& t, const Instruction& in);
  bool builtin_call(Block& b, Thread& t, const Instruction& in, const std::string& name, const Operand* args, const Operand* results);
  bool return_from(Thread& t);

  // ---- operands ----
  uint64_t special(const Block& b, const Thread& t, const Operand& o) const;
  uint64_t read(const Block& b, Thread& t, const Operand& o, Type type) const;       // raw bits, masked to the width of the type
  int64_t read_signed(const Block& b, Thread& t, const Operand& o, Type type) const; // sign-extended if the type is signed
  uint64_t address_of(Thread& t, const Operand& o) const;
  void write(Thread& t, const Operand& o, uint64_t value, Type type) const;
  void write_predicate(Thread& t, int reg, bool value) const;

  // ---- instructions.cpp ----
  bool step(Block& b, Thread& t);                             // false: the thread blocked or finished
  void integer_arithmetic(Block& b, Thread& t, const Instruction& in);
  void carry_arithmetic(Block& b, Thread& t, const Instruction& in);
  void bit_operation(Block& b, Thread& t, const Instruction& in);
  void bit_field(Block& b, Thread& t, const Instruction& in);
  void float_arithmetic(Block& b, Thread& t, const Instruction& in);
  void min_max(Block& b, Thread& t, const Instruction& in);
  void abs_neg(Block& b, Thread& t, const Instruction& in);
  void compare_and_select(Block& b, Thread& t, const Instruction& in);
  bool compare(const Instruction& in, Type type, uint64_t a, uint64_t b) const;
  void convert(Block& b, Thread& t, const Instruction& in);
  void convert_from_float(Block& b, Thread& t, const Instruction& in);
  void move(Block& b, Thread& t, const Instruction& in);
  void permute(Block& b, Thread& t, const Instruction& in);
  void load(Block& b, Thread& t, const Instruction& in);
  void store(Block& b, Thread& t, const Instruction& in);
  void atomic(Block& b, Thread& t, const Instruction& in);
  static uint64_t atomic_result(const Instruction& in, uint64_t old, uint64_t operand, uint64_t desired);
  bool flushes(const Instruction& in, Type type) const { return in.has(Mod::Ftz) || (flush_all_ && type.bits == 32); }
  Real float_operand(const Block& b, Thread& t, const Instruction& in, size_t arg, unsigned lane) const;  // .ftz applied
  template <class F>
  void for_float_lanes(Thread& t, const Instruction& in, F compute);

  // ---- warp_ops.cpp ----
  bool run_warp_operations(Block& b);
  void warp_operation(Block& b, const Instruction& in, uint32_t lanes, Thread* first);
  void shuffle(Block& b, const Instruction& in, uint32_t lanes, Thread* first, const std::vector<uint64_t>& values);

  // ---- printf.cpp ----
  int print_formatted(Block& b, Thread& t, const Instruction& in, uint64_t format, uint64_t args);

  Machine& machine_;
  const Function& kernel_;
  Dim3 grid_, block_;
  const std::vector<uint8_t>& params_;
  uint64_t dynamic_shared_;
  const Options& options_;
  Statistics& stats_;
  std::mt19937_64 random_;
  bool flush_all_ = false;
  uint64_t steps_ = 0;
  uint32_t serial_;                                           // number of this launch, for the race detector
  std::unordered_map<uint64_t, std::vector<Shadow>> shadows_; // by region base
};

}  // namespace gwref
