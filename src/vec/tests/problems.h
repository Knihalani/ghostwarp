// problems.h - well-known kernels with data to run them on, for measurements and as tests of what the vectoriser proposes for them.
#pragma once
#include <functional>
#include <string>
#include <vector>

#include "base/abi.h"
#include "base/kernel_info.h"
#include "base/types.h"
#include "support/backend_check.h"

namespace gw::vec {

struct Problem {
  std::string signature;                    // p pointer, i int, f float, d double
  std::vector<uint64_t> args;
  Dim3 grid, block;
  double work;                              // units per launch
  const char* unit;                         // of work per second, in billions
  uint32_t shared = 0;
  bool warps = false, atomics = false, gid_only = true;
  std::function<double()> checksum;         // must not depend on the shape
  std::vector<std::pair<void*, size_t>> outputs;  // address and bytes
};

// matmul, matmul_tiled, matmul_linear, nbody, mandelbrot, jacobi, stencil, reduce, histogram. n: size, 0 for the usual one. The data lives until the end of the process.
Problem problem(const std::string& name, int n);
KernelInfo info_of(const Problem& p);
std::string kernel_text(const std::string& name);

// Like the engine: the code of the back end together with the math library and the runtime.
Expected<gwt::Compiled> compile_problem(const jit::Backend& backend, const std::string& text, const KernelInfo& info, const jit::CompileSpec& spec);

// The launch record. Points into itself.
struct ProblemLaunch {
  explicit ProblemLaunch(const Problem& p);
  ProblemLaunch(const ProblemLaunch&) = delete;
  ProblemLaunch& operator=(const ProblemLaunch&) = delete;
  GwLaunch launch;
  alignas(64) char params[256] = {};
};

}  // namespace gw::vec
