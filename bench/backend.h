// backend.h - something that runs GPU kernels on this CPU. Each program contains exactly one: gwbench the engine (engine.cpp), gwbench_pocl pocl (pocl.cpp).
// They cannot share a process: pocl brings another version of LLVM, whose symbols collide with those of the engine's.
#pragma once
#include <memory>
#include <stdexcept>

#include "json.h"
#include "workloads.h"

namespace bench {

struct NotAvailable : std::runtime_error {
  using std::runtime_error::runtime_error;
};

class Backend {
 public:
  static const char* const kName;                       // of the variant: "gw", "pocl"
  static std::unique_ptr<Backend> make(const Workload&);  // compiles. The workload must live as long as the backend
  static std::shared_ptr<void> allocate(size_t bytes);

  virtual ~Backend() = default;
  virtual void run() = 0;                 // all launches, then one synchronisation
  virtual void give_to_host() {}          // the host may read and write all buffers until the next run
  virtual void settle() {}                // waits for background work before a measurement
  virtual void describe(Json*) {}         // what the last runs did
};

}  // namespace bench
