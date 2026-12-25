#include "timetile/vector_tiles.h"

#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <algorithm>
#include <cstring>

#include "base/cpu.h"
#include "planner/distance.h"
#include "planner/window.h"
#include "runtime/arena.h"
#include "timetile/activity.h"
#include "timetile/temporal.h"

namespace gw::timetile {
namespace {

using analysis::ConcreteAccess;
using analysis::ConcreteFootprint;
using analysis::Mode;

constexpr uint32_t kMinLaunches = 12;        // updates; fewer are not worth a detour
constexpr uint32_t kMinCells = 4096;
constexpr int kMaxBlockRows = 4096;          // what a block hands from tile to tile stays inside the L2
constexpr int kMinBlockRows = 192;           // blocks recompute up to 77 rows of their surroundings (radius 1)

std::atomic<int> g_building{0};

// The only write of the launch, if it is an fp32 cell per thread in rows of any pitch; null otherwise.
const ConcreteAccess* only_write(const ConcreteFootprint& fp) {
  const ConcreteAccess* w = nullptr;
  for (const ConcreteAccess& a : fp.accesses) {
    if (a.mode == Mode::Read) continue;
    if (w || a.mode != Mode::Write) return nullptr;
    w = &a;
  }
  const bool cells = w && w->exact && w->gid_affine && w->extra_lo == 0 && w->extra_hi == 4 && w->tid_stride[0] == 4 && w->tid_stride[1] >= 4 && w->tid_stride[1] % 4 == 0;
  return cells && w->guard.hi[2] - w->guard.lo[2] == 1 && w->base % 4 == 0 ? w : nullptr;
}

Cells cells_of(const ConcreteAccess& w) { return {int64_t(w.base) + w.tid_stride[2] * int64_t(w.guard.lo[2]), w.tid_stride[1]}; }

// Offsets in the parameter block of two pointers that launches a and b use the other way round, all other parameters being equal.
bool swapped_pointers(const rt::LaunchOp& a, const rt::LaunchOp& b, SwappedPointers* pointers) {
  const KernelInfo& info = *a.plan->info;
  const char *x = static_cast<const char*>(a.launch.params), *y = static_cast<const char*>(b.launch.params);
  std::vector<uint32_t> differ;
  std::vector<char> rest_x(x, x + info.param_bytes), rest_y(y, y + info.param_bytes);
  for (size_t s = 0; s < info.slots.size(); s++) {
    const Slot& slot = info.slots[s];
    if (slot.source != Slot::Param || !std::memcmp(x + slot.offset, y + slot.offset, slot.size)) continue;
    if (slot.kind != ParamKind::Pointer || slot.size != 8 || !a.plan->summary->rebasable[s]) return false;
    differ.push_back(slot.offset);
    std::memset(&rest_x[slot.offset], 0, 8);
    std::memset(&rest_y[slot.offset], 0, 8);
  }
  if (differ.size() != 2 || rest_x != rest_y) return false;
  const uint32_t p = differ[0], q = differ[1];
  *pointers = {{p, q}};
  return !std::memcmp(x + p, y + q, 8) && !std::memcmp(x + q, y + p, 8);
}

bool same_shape(const rt::LaunchOp& a, const rt::LaunchOp& b) {
  return a.plan == b.plan && std::equal(a.launch.grid, a.launch.grid + 3, b.launch.grid) && std::equal(a.launch.block, a.launch.block + 3, b.launch.block);
}

bool same_launch(const rt::LaunchOp& a, const rt::LaunchOp& b) { return same_shape(a, b) && !std::memcmp(a.launch.params, b.launch.params, a.plan->info->param_bytes); }

Range extent_of(const Cells& c, const Box3& inside, int radius) {
  const int64_t first = c.origin + 4 * (int64_t(inside.lo[0]) - radius) + c.pitch * (int64_t(inside.lo[1]) - radius);
  const int64_t last = c.origin + 4 * (int64_t(inside.hi[0]) - 1 + radius) + c.pitch * (int64_t(inside.hi[1]) - 1 + radius);
  return {uintptr_t(first), uintptr_t(last + 4)};
}

// What the blocks of one step need. They start from the state in buffer `from`.
struct Step {
  TemporalGrid grid{};
  int from = 0, pairs = 0;
  std::vector<Rect> blocks;                  // windows

  static void run(void* ctx, uint32_t begin, uint32_t end, uint32_t slot) {
    const Step& s = *static_cast<const Step*>(ctx);
    const TemporalGrid& g = s.grid;
    for (uint32_t i = begin; i < end; i++) {
      const Rect& r = s.blocks[i];
      const int x0 = std::max(r.x0 * kWindowColumns, g.radius), x1 = std::min(r.x1 * kWindowColumns, g.nx - g.radius);
      const int y0 = std::max(r.y0 * kWindowRows, g.radius), y1 = std::min(r.y1 * kWindowRows, g.ny - g.radius);
      if (x0 < x1 && y0 < y1) sweep_block(g, s.from, x0, x1, y0, y1, s.pairs, rt::worker_ctx(slot).scratch);
    }
  }
};

}  // namespace

std::optional<PingPong> find_ping_pong(std::span<const LaunchRef> launches) {
  if (launches.size() < kMinLaunches || isa() < Isa::Avx512Base) return {};
  if (!launches[0].kernel || !launches[1].kernel) return {};  // no IR: a kernel that a test made of machine code
  const rt::LaunchOp &first = *launches[0].op, &second = *launches[1].op;
  const ConcreteAccess *w0 = only_write(*launches[0].fp), *w1 = only_write(*launches[1].fp);
  if (!w0 || !w1 || !(w0->guard == w1->guard) || w0->guard.count() < kMinCells || w0->tid_stride[1] != w1->tid_stride[1]) return {};

  PingPong pp;
  pp.buffer[1] = cells_of(*w0);
  pp.buffer[0] = cells_of(*w1);
  pp.inside = w0->guard;
  const bool swaps = same_shape(first, second);
  pp.per_update = swaps ? 1 : 2;             // whether the second launch is a copy will be seen in its IR
  if (swaps && !swapped_pointers(first, second, &pp.swapped)) return {};
  uint32_t n = 2;
  while (n < launches.size() && same_launch(*launches[n].op, *launches[n % 2].op)) n++;
  pp.launches = n / pp.per_update * pp.per_update;
  if (pp.updates() < kMinLaunches) return {};

  // The code does not depend on the swapped pointers (read_stencil() makes sure), nor on floats, which keep their names in the formula. Other pointers are part of
  // the key, because the stencil contains the addresses of its source arrays.
  for (uint32_t k = 0; k < pp.per_update; k++) {
    const rt::LaunchOp& op = *launches[k].op;
    std::string params(static_cast<const char*>(op.launch.params), op.plan->info->param_bytes);
    if (swaps) for (uint32_t offset : pp.swapped.offset) std::memset(&params[offset], 0, 8);
    for (const ParamInfo& i : op.plan->info->params) if (i.kind == ParamKind::Float) std::memset(&params[i.offset], 0, i.size);
    const void* plan = op.plan;
    pp.key.append(reinterpret_cast<const char*>(&plan), sizeof plan);
    pp.key.append(reinterpret_cast<const char*>(op.launch.grid), sizeof op.launch.grid);
    pp.key.append(params);
  }
  return pp;
}

gwResult StencilCode::compile(std::span<const Part> parts, const PingPong& p) {
  auto ctx = std::make_unique<llvm::LLVMContext>();
  std::unique_ptr<llvm::Module> m;
  const auto read = [&](const Part& part, Cells in, Cells out, Stencil* stencil) {
    return part.kernel->with_ir([&](const llvm::Function& f) {
      auto s = read_stencil(f, part.kernel->info(), part.launch, p.inside, in, out, p.swapped);
      if (!s.ok()) return set_error(s.error());
      *stencil = std::move(*s);
      if (m) return GW_OK;
      m = std::make_unique<llvm::Module>("temporal vectors", *ctx);
      m->setDataLayout(f.getParent()->getDataLayout());
      m->setTargetTriple(f.getParent()->getTargetTriple());
      return GW_OK;
    });
  };
  if (const gwResult r = read(parts[0], p.buffer[0], p.buffer[1], &stencil_); r != GW_OK) return r;
  if (stencil_.radius < 1 || stencil_.radius > kMaxRadius) return set_error(unsupported("stencil: a radius of " + std::to_string(stencil_.radius)));
  if (parts.size() > 1) {
    Stencil back;
    if (const gwResult r = read(parts[1], p.buffer[1], p.buffer[0], &back); r != GW_OK) return r;
    if (back.nodes.size() != 1 || back.radius || back.nodes[0].op != StencilNode::Cell) return set_error(unsupported("stencil: the second kernel does more than copy"));
  }
  const int functions = add_row_code(*m, stencil_);
  const std::vector<std::string> names(kRowNames, kRowNames + functions);
  jit::Kernel* const kernel = parts[0].kernel;
  auto code = jit::Engine::get().compile(std::move(m), std::move(ctx), std::span(&kernel, 1), names, "temporal vectors " + stencil_.key());
  if (!code.ok()) return set_error(code.error());
  native_ = std::move(*code);
  const auto rows = [&](size_t first) {
    return RowCode{reinterpret_cast<RowFn>(native_.symbols[first]), reinterpret_cast<RowFn>(native_.symbols[first + 1]), reinterpret_cast<RowFn>(native_.symbols[first + 2])};
  };
  rows_.plain = rows(0);
  if (functions == 6) rows_.lifted = rows(3);
  return GW_OK;
}

void StencilCode::build(std::span<const LaunchRef> two, const PingPong& p) {
  State expected = State::New;
  if (!state_.compare_exchange_strong(expected, State::Building)) return;
  std::vector<Part> parts;
  for (const LaunchRef& l : two.first(p.per_update)) {
    parts.push_back({l.kernel, l.op->launch, std::string(static_cast<const char*>(l.op->launch.params), l.op->plan->info->param_bytes)});
  }
  g_building.fetch_add(1);
  jit::Engine::get().submit_background([self = shared_from_this(), p, parts = std::move(parts)]() mutable {
    for (Part& part : parts) part.launch.params = part.params.data();
    const gwResult r = self->compile(parts, p);
    if (r != GW_OK) log(2, "time-tile: no vector tiles for %s: %s", parts[0].kernel->name().c_str(), std::string(error_detail()).c_str());
    self->state_.store(r == GW_OK ? State::Ready : State::Impossible, std::memory_order_release);
    g_building.fetch_sub(1);
  });
}

void StencilCode::wait_for_builds() {
  if (g_building.load() > 0) jit::Engine::get().wait_idle();
}

bool buffers_fit(const PingPong& p, const Stencil& s) {
  const int radius = s.radius;
  const Range a = extent_of(p.buffer[0], p.inside, radius), b = extent_of(p.buffer[1], p.inside, radius);
  const int64_t row = 4 * (int64_t(p.inside.hi[0]) - p.inside.lo[0] + 2 * radius);
  if (a.overlaps(b) || p.buffer[0].pitch != p.buffer[1].pitch || p.buffer[0].pitch < row || p.inside.hi[0] > (1u << 30) || p.inside.hi[1] > (1u << 30)) return false;
  for (const Cells& c : s.sources) {
    const Range r = extent_of(c, p.inside, 0);
    if (r.overlaps(a) || r.overlaps(b) || !rt::arena_range(r.lo).contains(r)) return false;
  }
  for (const Range& r : {a, b}) {
    const Range allocation = rt::arena_range(r.lo);
    if (!allocation.size() || !allocation.contains(r)) return false;
  }
  return true;
}

uint32_t vector_updates(uint32_t updates) {
  const uint32_t n = updates < 1 ? 0 : (updates - 1) / 2 * 2;
  return n >= 4 ? n : 0;                     // two blocks at least, because each one changes the buffer
}

size_t vector_scratch_bytes(const PingPong& p, const Stencil& s) {
  return block_scratch_bytes(s.radius, int(s.sources.size()), std::min(int(p.inside.hi[1] - p.inside.lo[1]) + 2 * s.radius, kMaxBlockRows) + kWindowRows, kLanes);
}

rt::Fault run_vector_tiles(const PingPong& p, uint32_t updates, const Stencil& stencil, const StencilRows& rows, const float* uniforms, uint32_t mxcsr) {
  const int radius = stencil.radius, workers = int(rt::num_slots());
  Step step;
  TemporalGrid& g = step.grid;
  for (int i = 0; i < 2; i++) g.buffer[i] = reinterpret_cast<float*>(extent_of(p.buffer[i], p.inside, radius).lo);
  // Where every result is copied back, all launches read the first buffer, and with it its rim.
  g.rim[0] = g.buffer[0];
  g.rim[1] = g.buffer[p.per_update == 1 ? 1 : 0];
  g.pitch = p.buffer[0].pitch / 4;
  g.nx = int(p.inside.hi[0] - p.inside.lo[0]) + 2 * radius;
  g.ny = int(p.inside.hi[1] - p.inside.lo[1]) + 2 * radius;
  g.radius = radius;
  g.sources = int(stencil.sources.size());
  for (int k = 0; k < g.sources; k++) {
    const Cells& c = stencil.sources[size_t(k)];
    g.source[k] = reinterpret_cast<const float*>(c.origin + 4 * (int64_t(p.inside.lo[0]) - radius) + c.pitch * (int64_t(p.inside.lo[1]) - radius));
    g.source_pitch[k] = c.pitch / 4;
  }
  g.uniforms = uniforms;
  g.code = rows.plain;
  g.stream = size_t(g.nx) * size_t(g.ny) * 8 > 2 * size_t(cpu().l2) * size_t(workers);
  // Where denormals count as zero, nothing is ever slow, and rounding by hand would be wrong.
  constexpr uint32_t kFlushToZero = 0x8000, kDenormalsAreZero = 0x0040;
  if (rows.lifted.a && !(mxcsr & (kFlushToZero | kDenormalsAreZero)) && can_lift(stencil, uniforms)) g.lifted = rows.lifted;

  const WindowGrid windows{(g.nx + kWindowColumns - 1) / kWindowColumns, (g.ny + kWindowRows - 1) / kWindowRows};
  const Rect whole{0, 0, windows.across, windows.down};
  std::vector<uint8_t> rim(windows.size(), 0);
  if (g.lifted.a) mark_rim(g, rim.data());
  std::vector<uint8_t> seen = rim, made = rim;

  rt::RegionOptions opt;
  opt.mxcsr = mxcsr;
  // An even number of steps, because each one changes the buffer; as long as possible, and none empty.
  int left = int(updates / 2), previous = 0;
  for (int steps = (left + 2 * kLanes - 1) / (2 * kLanes) * 2; steps > 0; steps--) {
    step.pairs = std::min(int(kLanes), left - (steps - 1));
    const int reach = 2 * step.pairs * radius, lag = (2 * radius + 1) * (step.pairs - 1);  // cells
    const double extra_x = double(reach + 2 * radius * (step.pairs - 1)) / int(kWindowColumns), extra_y = double(reach + lag) / int(kWindowRows);
    step.blocks = {whole};
    if (step.pairs == previous) {
      const auto active = spread(windows, seen, kChangedCells, (reach + kWindowColumns - 1) / kWindowColumns, (reach + kWindowRows - 1) / kWindowRows);
      step.blocks = cover(windows, active, extra_x, extra_y);
    }
    // Windows that stay as they are keep their flags.
    made = seen;
    for (uint8_t& f : made) f &= uint8_t(~kChangedCells);
    for (const Rect& r : step.blocks) for (int y = r.y0; y < r.y1; y++) for (int x = r.x0; x < r.x1; x++) made[size_t(y * windows.across + x)] = rim[size_t(y * windows.across + x)];
    g.seen = seen.data();
    g.made = made.data();
    g.look = previous == 0;                  // the first step finds out about the initial state
    if (!step.blocks.empty()) {
      share_out(&step.blocks, workers, kMinBlockRows / kWindowRows, kMaxBlockRows / kWindowRows, extra_x, extra_y);
      const uint32_t n = uint32_t(step.blocks.size());
      const rt::Fault f = n == 1 ? rt::run_inline(1, Step::run, &step, opt) : rt::parallel_for(n, 1, Step::run, &step, opt);
      if (f) return f;
    }
    left -= step.pairs;
    previous = step.pairs;
    step.from = 1 - step.from;
    seen.swap(made);
  }
  return rt::kNoFault;
}

}  // namespace gw::timetile
