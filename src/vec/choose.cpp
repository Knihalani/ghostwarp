#include "vec/choose.h"

#include <algorithm>
#include <cmath>
#include <optional>

#include "vec/compile.h"

namespace gw::vec {
namespace {

using analysis::Expr;

// Address arithmetic for one thread, in the first iteration of its loops.
class Evaluator {
 public:
  Evaluator(const KernelInfo& info, const GwLaunch& launch, std::span<const Range> globals) : values_(info.slots.size() + analysis::kLaunchSymbols), slots_(int(info.slots.size())) {
    load_slots(info, launch.params, globals, values_.data());
    for (int a = 0; a < 3; a++) {
      set(analysis::kNtid + a, launch.block[a]);
      set(analysis::kNctaid + a, launch.grid[a]);
    }
    set(analysis::kDynShared, launch.dynamic_shared);
  }
  void place_thread(const uint32_t block[3], const uint32_t gid[3]) {
    for (int a = 0; a < 3; a++) {
      set(analysis::kGid + a, gid[a]);
      set(analysis::kTid + a, gid[a] % std::max(1u, block[a]));
      set(analysis::kCtaid + a, gid[a] / std::max(1u, block[a]));
    }
  }
  int64_t symbol(int which) const { return slots_ + which; }
  // `iterations`, if given, is multiplied by the trip counts of all loops in the expression.
  std::optional<int64_t> operator()(const Expr& e, double* iterations = nullptr) const {
    auto fold = [&](auto combine) -> std::optional<int64_t> {
      std::optional<int64_t> v;
      for (const Expr& s : e.s) {
        const auto x = (*this)(s, iterations);
        if (!x) return std::nullopt;
        v = v ? combine(*v, *x) : *x;
      }
      return v;
    };
    using U = uint64_t;
    switch (e.kind) {
      case Expr::Const: return e.c;
      case Expr::Sym: return e.c >= 0 && size_t(e.c) < values_.size() ? std::optional(int64_t(values_[size_t(e.c)])) : std::nullopt;
      case Expr::Add: return fold([](int64_t x, int64_t y) { return int64_t(U(x) + U(y)); });
      case Expr::Mul: return fold([](int64_t x, int64_t y) { return int64_t(U(x) * U(y)); });
      case Expr::SMax: return fold([](int64_t x, int64_t y) { return std::max(x, y); });
      case Expr::SMin: return fold([](int64_t x, int64_t y) { return std::min(x, y); });
      case Expr::UMax: return fold([](int64_t x, int64_t y) { return int64_t(std::max(U(x), U(y))); });
      case Expr::UMin: return fold([](int64_t x, int64_t y) { return int64_t(std::min(U(x), U(y))); });
      case Expr::UDiv: return fold([](int64_t x, int64_t y) { return y ? int64_t(U(x) / U(y)) : 0; });
      case Expr::SDiv: return fold([](int64_t x, int64_t y) { return y > 0 ? x / y : 0; });
      case Expr::SExt: case Expr::ZExt: case Expr::Trunc: {
        const auto x = e.s.empty() ? std::nullopt : (*this)(e.s[0], iterations);
        if (!x || e.bits >= 64) return x;
        const int64_t low = int64_t(U(*x) & ((U(1) << e.bits) - 1));
        return e.kind == Expr::SExt ? sign_extend(U(low), e.bits / 8) : low;
      }
      case Expr::Loop: {
        if (e.s.size() < 3) return std::nullopt;
        if (iterations) {
          const auto last = (*this)(e.s[2]);
          *iterations *= last && *last >= 0 ? double(*last) + 1 : 32;
        }
        return (*this)(e.s[0], iterations);
      }
      case Expr::Unknown: break;
    }
    return std::nullopt;
  }

 private:
  void set(int symbol, uint64_t v) { values_[size_t(slots_ + symbol)] = v; }
  std::vector<uint64_t> values_;
  int slots_;
};

// Memory behaviour when the lanes run along one axis.
struct AxisCost {
  double accesses = 0;    // cost per thread: 1 is a scalar access
  double reused = 0;      // accesses per thread that threads side by side along the axis have in common
  double written = 0;     // bytes per thread of stores that fill memory without gaps
};

// The global id x divided by something in an address: the kernel computes row and column itself, see linear_index.h. Returns the length of a row, or 0.
int64_t row_length(const Expr& e, const Evaluator& eval) {
  if ((e.kind == Expr::UDiv || e.kind == Expr::SDiv) && e.s.size() == 2) {
    const Expr* index = &e.s[0];
    while ((index->kind == Expr::SExt || index->kind == Expr::ZExt || index->kind == Expr::Trunc) && !index->s.empty()) index = &index->s[0];
    if (index->kind == Expr::Sym && index->c == eval.symbol(analysis::kGid)) return eval(e.s[1]).value_or(0);
  }
  for (const Expr& s : e.s) if (const int64_t n = row_length(s, eval)) return n;
  return 0;
}

int lanes_for(const analysis::KernelSummary& s, bool wide) {
  // Registers hold 16 floats. Wider elements take two registers per value, which is what `parts` would do anyway.
  uint32_t widest = 1;
  for (const analysis::Access& a : s.footprint.accesses) widest = std::max(widest, a.width);
  const bool only_doubles = widest == 8 && std::all_of(s.footprint.accesses.begin(), s.footprint.accesses.end(), [](auto& a) { return a.width == 8; });
  return (only_doubles ? 8 : 16) / (wide ? 1 : 2);
}

}  // namespace

double instructions_per_thread(const KernelInfo& info, const analysis::KernelSummary& summary, const GwLaunch& launch, std::span<const Range> globals) {
  constexpr double kUnknownTrips = 32;
  Evaluator eval(info, launch, globals);
  const uint32_t middle[3] = {launch.grid[0] * launch.block[0] / 2, launch.grid[1] * launch.block[1] / 2, launch.grid[2] * launch.block[2] / 2};
  eval.place_thread(launch.block, middle);
  const double least = std::max(8u, summary.instructions);
  if (const auto n = eval(summary.cost); n && *n > 0) return std::max(least, double(*n));
  double sum = least;
  std::vector<double> passes;  // through the body of the current loop at each depth
  for (const analysis::LoopFacts& l : summary.loops) {
    const auto trips = eval(l.trips);
    passes.resize(l.depth - 1, 1);
    passes.push_back((passes.empty() ? 1 : passes.back()) * (trips ? std::max<double>(0, double(*trips)) : kUnknownTrips));
    sum += passes.back() * l.body_cost;
  }
  return sum;
}

std::vector<jit::Proposal> choose_tiles(const KernelInfo& info, const analysis::KernelSummary& summary, const GwLaunch& launch, std::span<const Range> globals,
                                        const jit::CompileSpec& base) {
  const bool free = info.free_iteration_space(), wide = base.isa >= Isa::Avx512Base;
  uint32_t extent[3];
  for (int a = 0; a < 3; a++) extent[a] = launch.block[a] * (free ? launch.grid[a] : 1);
  const int usual_lanes = lanes_for(summary, wide), lanes = usual_lanes;

  // ---- the vector axis: the one along which memory is contiguous
  Evaluator eval(info, launch, globals);
  const bool linear = free && info.gid_only && extent[1] == 1;
  int64_t row = 0;
  if (linear) for (const analysis::Access& access : summary.footprint.accesses) if (!row) row = row_length(access.offset, eval);
  const bool split = row >= 4 * lanes && row <= extent[0];
  if (split) extent[1] = uint32_t((extent[0] + row - 1) / row), extent[0] = uint32_t(row);
  auto place = [&](const uint32_t at[3]) {
    const uint32_t gid[3] = {split ? at[1] * uint32_t(row) + at[0] : at[0], split ? 0 : at[1], at[2]};
    eval.place_thread(launch.block, gid);
  };
  AxisCost cost[3];
  double iterations_max = 1;
  bool strided_loop = false;           // some thread walks through memory in steps of more than a cache line
  const uint32_t origin[3] = {extent[0] / 2, extent[1] / 2, extent[2] / 2};
  for (const analysis::Access& access : summary.footprint.accesses) {
    double iterations = 1;
    place(origin);
    const auto here = eval(access.offset, &iterations);
    iterations_max = std::max(iterations_max, iterations);
    for (const Expr& e : access.offset.s) {
      if (e.kind != Expr::Loop || e.s.size() < 3) continue;
      const auto step = eval(e.s[1]);
      strided_loop |= step && std::llabs(*step) >= 64;
    }
    for (int a = 0; a < 3; a++) {
      if (extent[a] < 2) continue;
      uint32_t next[3] = {origin[0], origin[1], origin[2]};
      next[a] = next[a] + 1 < extent[a] ? next[a] + 1 : next[a] - 1;
      const int64_t sign = next[a] > origin[a] ? 1 : -1;
      place(next);
      const auto there = eval(access.offset);
      double per_thread = 1.5;                                            // gather, scatter, or one at a time
      if (here && there) {
        const int64_t stride = (*there - *here) * sign;
        if (stride == 0) per_thread = access.mode == analysis::Mode::Read ? 0.1 : 1.5, cost[a].reused += iterations;
        else if (stride == int64_t(access.width) || stride == -int64_t(access.width)) per_thread = 1.0 / lanes;
        else if (stride > 0 && stride % access.width == 0 && stride / access.width <= 4) per_thread = 3.0 / lanes;  // see emit_fields.cpp
        if (stride == int64_t(access.width) && access.mode == analysis::Mode::Write) cost[a].written += access.width;
      }
      cost[a].accesses += per_thread * iterations;
    }
  }
  int axis = 0;
  auto total = [&](int a) {
    if (extent[a] < 2) return 1e30;
    const double width = lanes, filled = extent[a] / (std::ceil(extent[a] / width) * width);  // lanes of short rows stay empty
    return (cost[a].accesses + 0.05 * summary.instructions + 1) / filled;
  };
  for (int a = 1; a < 3; a++) if (total(a) < 0.9 * total(axis)) axis = a;
  int row_axis = axis == 0 ? 1 : 0;
  for (int a = 0; a < 3; a++) if (a != axis && extent[a] > 1 && (extent[row_axis] < 2 || cost[a].reused > cost[row_axis].reused)) row_axis = a;

  // ---- shapes
  std::vector<jit::Proposal> list;
  const double instructions = std::max(8u, summary.instructions), executed = instructions_per_thread(info, summary, launch, globals);
  auto propose = [&](int parts, int rows, bool whole, int effort, double relative_cost, int per_register = 0) {
    const int lanes = per_register ? per_register : usual_lanes;
    jit::Proposal p;
    p.spec = base;
    p.spec.tile = {uint8_t(lanes), uint8_t(parts), uint8_t(rows), uint8_t(axis), uint8_t(row_axis), whole};
    if (!free) p.spec.block = {launch.block[0], launch.block[1], launch.block[2]};
    p.spec.effort = uint8_t(effort);
    // The summary shows divisions in addresses only, but it does no harm to ask. The quick version stays as it is, in case that the rows are very short.
    if (linear && effort > 0 && (split || row == 0)) p.spec.loop_mode = kSplitRows;
    else if (split) p.spec.tile.axis = 0, p.spec.tile.row_axis = 1;
    p.cost = (executed * kVectorNs / lanes + cost[axis].accesses * kScalarNs) * relative_cost;
    const double size = instructions * (effort ? 2 : 1) * (whole ? std::max(4.0, double(parts * rows) / 2) : parts * rows);
    p.compile_us = 4000 + size * (effort >= 2 ? 40 : 20);
    list.push_back(p);
    return &list.back();
  };

  const uint32_t threads = launch.block[0] * launch.block[1] * launch.block[2];
  if (info.uses_warp_ops) {
    propose(32 / lanes, 1, false, 2, 1);
    propose(32 / lanes, 1, false, 0, 1.5);
    return list;
  }
  if (!free) {
    // The whole block in one tile saves and restores nothing at barriers, but may need more registers than there are.
    const uint32_t across = threads / std::max(1u, launch.block[axis]);
    int parts = 1;
    while (parts * lanes < int(launch.block[axis])) parts *= 2;
    if (parts <= 32 && across <= 64 && threads <= 1024) propose(parts, 1, true, 2, info.uses_barrier ? 0.7 : 0.95);
    propose(2, 1, false, 2, 1);
    propose(1, 1, false, 0, 1.6);
    return list;
  }
  const bool rows_share = extent[row_axis] >= 8 && cost[row_axis].reused >= 16 && summary.stores <= 2 && summary.instructions < 200;
  if (rows_share && lanes >= 16) {
    // Rows load the same data: as many accumulators as registers allow, one register for each part of the shared data.
    propose(4, 6, false, 2, 0.35);
    propose(4, 5, false, 2, 0.4);
    propose(2, 12, false, 2, 0.45);
  }
  propose(2, 1, false, 2, 1);
  if (summary.instructions < 60) propose(4, 1, false, 2, 1.02);
  // Images and text: if the arithmetic is as narrow as the data, more threads fit into a register.
  uint32_t widest = 0;
  for (const analysis::Access& a : summary.footprint.accesses) widest = std::max(widest, a.width);
  if (widest == 1 || widest == 2) {
    const bool halves = widest == 2 && base.fp16;  // arithmetic on them is native
    propose(halves ? 2 : 1, 1, false, 2, halves ? 0.8 : 1.01, int((wide ? 64 : 32) / widest));
  }
  propose(1, 1, false, 0, 1.6);
  if (rows_share && strided_loop && info.gid_only && iterations_max >= 1024) {
    auto* p = propose(4, 6, false, 2, 0.33);
    p->spec.strip = 256;
  }
  // Whether to go past the caches is up to the executor, launch by launch. The code can do both, which costs a test per tile.
  const double threads_in_all = double(extent[0]) * extent[1] * extent[2];
  if (cost[axis].written * threads_in_all > 4 * (1 << 20)) propose(2, 1, false, 2, 0.98)->spec.nt = true;
  // Atomics that hit few addresses often are collected; if they are spread widely, that is wasted.
  if (info.uses_atomics && info.gid_only) propose(2, 1, false, 2, 1.05)->spec.loop_mode |= kDirectAtomics;
  std::stable_sort(list.begin(), list.end(), [](const jit::Proposal& a, const jit::Proposal& b) { return a.cost < b.cost; });
  if (list.size() > 8) list.resize(8);
  return list;
}

}  // namespace gw::vec
