// vector_tiles.h - tier 2 of time tiling: launches of one stencil that swap two buffers, computed with temporal vectors (temporal.h). Private to time tiling.
#pragma once
#include <atomic>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

#include "analysis/footprint.h"
#include "jit/engine.h"
#include "runtime/op.h"
#include "runtime/pool.h"
#include "timetile/row_code.h"
#include "timetile/stencil.h"

namespace gw::timetile {

struct LaunchRef {
  const rt::LaunchOp* op;
  const analysis::ConcreteFootprint* fp;
  jit::Kernel* kernel;
};

// Launches that take a field of fp32 cells forward again and again. In two ways:
//   per_update = 1: update k is one launch. It reads buffer[k % 2] and writes buffer[(k + 1) % 2]; nothing else differs between the launches.
//   per_update = 2: a launch reads buffer[0] and writes buffer[1], another one copies the same cells back. All updates are equal.
struct PingPong {
  uint32_t launches = 0, per_update = 1;
  uint32_t updates() const { return launches / per_update; }
  Cells buffer[2];
  Box3 inside;                               // threads that write
  SwappedPointers swapped{};                 // the two parameters in which launches differ
  std::string key;                           // of everything the code may depend on
};
// The longest such sequence at the start of `launches`; nothing if there is none of a useful length.
std::optional<PingPong> find_ping_pong(std::span<const LaunchRef> launches);

struct StencilRows {
  RowCode plain, lifted;                     // lifted: null if the formula is not linear
};

// The row functions of a stencil, compiled in the background.
class StencilCode : public std::enable_shared_from_this<StencilCode> {
 public:
  bool ready() const { return state_.load(std::memory_order_acquire) == State::Ready; }
  const Stencil& stencil() const { return stencil_; }
  const StencilRows& rows() const { return rows_; }

  // Starts the compilation unless it was started before. two: the first two launches.
  void build(std::span<const LaunchRef> two, const PingPong& p);
  static void wait_for_builds();

 private:
  enum class State : uint8_t { New, Building, Ready, Impossible };
  struct Part { jit::Kernel* kernel; GwLaunch launch; std::string params; };
  gwResult compile(std::span<const Part> parts, const PingPong& p);

  std::atomic<State> state_{State::New};
  Stencil stencil_;
  jit::NativeCode native_;
  StencilRows rows_{};
};

// Do the buffers, widened by the rim that the stencil reads, lie inside their allocations, apart from each other and from the source arrays?
bool buffers_fit(const PingPong& p, const Stencil& s);

// How many of so many updates run_vector_tiles() takes: an even number that leaves at least one, so that both buffers end up as the launches would leave
// them. The launches of the others have to be run after it.
uint32_t vector_updates(uint32_t updates);

// Scratch memory that every worker needs for run_vector_tiles().
size_t vector_scratch_bytes(const PingPong& p, const Stencil& s);

// Does the first `updates` updates, an answer of vector_updates(). Requires ready(), buffers_fit() and the scratch memory.
// `uniforms`: per slot of the kernel, its value as a float.
rt::Fault run_vector_tiles(const PingPong& p, uint32_t updates, const Stencil& stencil, const StencilRows& rows, const float* uniforms, uint32_t mxcsr);

}  // namespace gw::timetile
