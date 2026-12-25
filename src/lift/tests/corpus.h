// corpus.h - kernels that were compiled from CUDA C++ (corpus/*.cu), with launches (corpus/*.cases), and the plain way to run them.
//
// A line of a .cases file:  kernel grid.x,grid.y,grid.z,block.x,block.y,block.z arguments
//   arrays:   f1000 random floats, d doubles, i random 32-bit integers, j integers below 64, b bytes, h 16-bit integers
//   scalars:  I int, U unsigned, L int64, F float, D double
// The .ll files are the output of the PTX front end; regenerate them from the .cu files when that changes.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "base/abi.h"
#include "base/kernel_info.h"

namespace llvm { class Function; }

namespace gwt {

struct Argument {
  char kind;
  double value;                         // of a scalar, or number of elements
  bool is_array() const;
  uint32_t element_bytes() const;
};
struct Case {
  std::string text, kernel;
  uint32_t grid[3], block[3];
  std::vector<Argument> arguments;
};
std::vector<Case> read_cases(const std::string& file);

// The memory and the launch record of one case. Equal seeds give equal contents.
class World {
 public:
  enum Memory { Padded, Guarded };      // 64 KB of random bytes around every array, or inaccessible pages directly behind the end
  World(const Case& c, unsigned seed, Memory memory, bool special_values);
  ~World();
  World(const World&) = delete;
  World& operator=(const World&) = delete;
  gw::GwLaunch launch;
  // Empty if all arrays agree: bit for bit except for the payload of NaNs, or, with tolerance > 0, floats up to that part of the largest magnitude of the array.
  std::string difference(const World& expected, double tolerance) const;

 private:
  struct Array { char kind; char* begin; size_t bytes; char* map; size_t map_bytes; };
  std::vector<Array> arrays_;
  alignas(64) char params_[256] = {};
};

class Corpus {
 public:
  explicit Corpus(const std::string& file);  // name without extension
  ~Corpus();
  const llvm::Function* function(const std::string& kernel) const;  // canonical form; null if missing
  gw::KernelInfo info(const Case& c) const;
  void run_plain(const std::string& kernel, const gw::GwLaunch& launch);  // thread by thread; the threads of a block take turns at barriers
  // For kernels that may do anything: false if this one faults, divides by zero or takes too long.
  bool try_plain(const std::string& kernel, const gw::GwLaunch& launch);

  // A corpus of one kernel: that kernel of this one with a few random changes. *what describes them.
  std::unique_ptr<Corpus> mutant(const std::string& kernel, uint64_t seed, std::string* what) const;
  std::string text(const std::string& kernel) const;

 private:
  Corpus();
  struct Impl;
  std::unique_ptr<Impl> p_;
};

}  // namespace gwt
