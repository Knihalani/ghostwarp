// machine.h - the reference machine: one GPU thread at a time, one instruction at a time.
//
//   gwref::Module module = gwref::Module::parse(ptx);
//   gwref::Machine machine(module);
//   machine.add_region(buffer, bytes, "a");            // global memory is the host's own; anything not declared is out of bounds
//   machine.launch("kernel", {4}, {256}, packed_params);
//
// Reported instead of guessed: accesses outside every region, misaligned accesses, shuffles from inactive lanes, wrong member masks, barriers that not all
// threads reach, unknown constructs. See Options::garbage for memory
// and registers that were never written.
#pragma once
#include <functional>
#include <map>

#include "ptx.h"

namespace gwref {

struct Dim3 {
  uint32_t x = 1, y = 1, z = 1;
  uint64_t volume() const { return uint64_t(x) * y * z; }
};

struct Options {
  enum class Order { Forward, Reverse, Random };
  Order order = Order::Forward;     // of blocks, and of the threads in a block
  uint64_t seed = 0;                // for Order::Random
  unsigned quantum = 1 << 16;       // instructions a thread runs before the next one gets its turn (random up to this for Order::Random)
  unsigned resident_blocks = 1;     // blocks that make progress at the same time, as on a GPU
  bool detect_races = false;
  bool flush_all = false;           // the engine's contract bit `ftz`: every f32 operation flushes subnormals, except in kernels that use f64
  uint64_t garbage = 0xdeadbeefa5a5a5a5;  // what registers hold before their first write; its low byte: shared and private memory. A program whose
                                          // result changes with it depends on undefined values
  uint64_t max_steps = 2'000'000'000;
};

struct Statistics {
  uint64_t steps = 0, blocks = 0, threads = 0, barriers = 0, atomics = 0;
  uint64_t race_count = 0;
  uint64_t same_value_writes = 0;          // unsynchronised writes of equal bytes: the outcome does not depend on their order
  std::vector<std::string> races;          // the first few
  std::map<std::string, uint64_t> opcodes; // mnemonic -> times executed
};

class Machine {
 public:
  explicit Machine(Module& module) : module(module) {}

  void add_region(void* p, uint64_t bytes, std::string name);
  void remove_region(void* p);

  // `params` uses the PTX layout of the kernel's .param space. Throws Fault or Error.
  void launch(const std::string& kernel, Dim3 grid, Dim3 block, const std::vector<uint8_t>& params, uint64_t dynamic_shared = 0);

  Module& module;
  Options options;
  Statistics stats;
  std::function<void(const std::string&)> print;  // output of printf; nullptr: stdout

 private:
  friend class Launch;
  struct Region {
    uint64_t base, bytes;
    std::string name;
  };
  std::map<uint64_t, Region> regions_;                       // by base address
  std::vector<std::pair<uint64_t, std::unique_ptr<uint8_t[]>>> heap_;  // device-side malloc
  uint32_t launch_count_ = 0;
};

}  // namespace gwref
