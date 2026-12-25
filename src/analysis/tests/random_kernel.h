// random_kernel.h - kernels with random index arithmetic, conditions and loops, and a way to watch every access they make.
#pragma once
#include <cstdint>
#include <memory>
#include <random>
#include <string>
#include <vector>

#include "analysis/footprint.h"
#include "base/abi.h"
#include "base/kernel_info.h"

namespace llvm { class LLVMContext; class Module; }

namespace gwt {

// Slots of every random kernel, in this order: pointers a, b, c; int n, m; int64 w; unsigned u.
struct alignas(64) RandomParams {
  uint64_t a, b, c;
  int32_t n, m;
  int64_t w;
  uint32_t u;
  char tail[84];
};
gw::KernelInfo random_kernel_info();

// A module with one function @kernel in (nearly) canonical form. Equal seeds give equal modules.
std::unique_ptr<llvm::Module> random_kernel(uint64_t seed, llvm::LLVMContext& ctx);
std::string print(const llvm::Module& m);

struct Observed {
  uintptr_t address;
  uint32_t size;
  gw::analysis::Mode mode;
  bool commutes;
  uint8_t op;
  uint32_t thread[6];                // tid, ctaid
};
// Compiles a copy of the module in which every access to memory other than parameters is reported instead of performed, and runs all threads one by one.
// Loads return a hash of the address. False: the launch does too much, or runs forever.
class Watcher {
 public:
  explicit Watcher(const llvm::Module& m);
  ~Watcher();
  bool run(const gw::GwLaunch& launch, std::vector<Observed>* out);

 private:
  struct Impl;
  std::unique_ptr<Impl> p_;
};

}  // namespace gwt
