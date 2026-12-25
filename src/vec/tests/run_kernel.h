// run_kernel.h - run a kernel of random_kernel.h, or any other with the same signature, through a back end and compare the results.
#pragma once
#include <span>
#include <string>
#include <vector>

#include "jit/backend.h"
#include "random_kernel.h"

namespace gw::vec {

struct Outputs {
  std::vector<int32_t> out, cnt;
  std::vector<uint32_t> fout;                  // bits, all NaNs made equal
  std::string difference(const Outputs& other) const;  // empty if equal
};

// Memory with an inaccessible page right behind the last element, and one before the first page: an access outside crashes at once. The end is aligned to 64 bytes.
class Fenced {
 public:
  explicit Fenced(size_t bytes);
  ~Fenced();
  Fenced(const Fenced&) = delete;
  Fenced& operator=(const Fenced&) = delete;
  template <class T> std::span<T> as() const { return {reinterpret_cast<T*>(begin_), bytes_ / sizeof(T)}; }

 private:
  char *map_, *begin_;
  size_t bytes_, mapped_;
};

// How to call the code.
enum class Through { Blocks, BlocksInPieces, Box, Threads, Log };

class KernelRun {
 public:
  KernelRun(const RandomKernel& kernel, Dim3 grid, Dim3 block, uint64_t seed);
  Outputs reference();
  // Compiles and runs. Sets *error to the reason if the back end refuses.
  Outputs run(const jit::Backend& backend, const jit::CompileSpec& spec, Through how, std::string* error);

  // Facts about the launch that a specialised variant may use.
  std::vector<jit::Guard> guards() const;
  std::span<const int32_t> in() const { return in_.as<int32_t>(); }

 private:
  void reset();
  Outputs collect() const;

  const RandomKernel& kernel_;
  const size_t threads_;
  Fenced in_, fin_, out_, fout_, cnt_, shared_;
  struct alignas(64) Params { const void *in, *fin; void *out, *fout, *cnt; int32_t n, u; float uf; char tail[84]; } params_;
  GwLaunch launch_;
};

// The specs that every kernel is tried with: widths, parts, rows, axes, instruction sets.
// Log needs the entry in the spec and a kernel without atomics that does not read what it has written.
std::vector<jit::CompileSpec> all_specs(const RandomKernel& kernel, Dim3 block);
// Runs the kernel through scalar and through wfv with all specs, or with the `few` that it is the turn of according to the seed, and expects what the reference gives: every GPU thread an OS thread. The reference does not know
// warp operations; without it, the scalar back end is the measure.
void expect_same_everywhere(const RandomKernel& kernel, Dim3 grid, Dim3 block, uint64_t seed, bool with_reference = true, size_t few = 99);
std::string describe(const jit::CompileSpec& spec);

// Linear index in the launch that the last trap reported.
uint64_t trapped_thread();

}  // namespace gw::vec
