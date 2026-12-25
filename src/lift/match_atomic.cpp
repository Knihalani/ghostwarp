// Atomic read-modify-write operations from all threads: histograms and reductions. The order in which a GPU performs them is unspecified, so any order is a legal
// result; integer, minimum and maximum results do not depend on it at all.
#include <string.h>

#include "lift/combine.h"
#include "lift/program.h"

namespace gw::lift {
namespace {

bool is_supported(StepOp op, Ty t) {
  if (!is_associative(op)) return false;
  const bool is_real = op == StepOp::Add || op == StepOp::FMin || op == StepOp::FMax;
  return t == (is_real ? Ty::F32 : Ty::I32);
}
E guard_of(const Store& n) {
  E g = nullptr;
  for (E x : n.guards) g = g ? make_and(g, x) : x;
  return g;
}

// The elementwise work of a launch, cut into blocks: the longest axis with the shortest step in the first load runs inside a block.
struct Blocks {
  Axis axis;
  std::vector<Axis> rest;
  int64_t rows = 1, blocks_per_row = 1, total = 1;
  Points points{std::vector<Axis>{}};

  explicit Blocks(const Store& n) {
    std::vector<E> loads = loads_in(n.val);
    for (E l : loads_in(n.addr)) loads.push_back(l);
    size_t best = 0;
    int64_t shortest = INT64_MAX;
    for (size_t i = 0; i < n.dims.size(); i++) {
      const int64_t c = loads.empty() ? 0 : linear_coef(loads[0]->p, n.dims[i].counter);
      const int64_t step = c ? std::llabs(c) : INT64_MAX - 1;
      if (step < shortest || (step == shortest && n.dims[i].extent > n.dims[best].extent)) shortest = step, best = i;
    }
    rest = n.dims;
    axis = rest[best];
    rest.erase(rest.begin() + long(best));
    rows = volume(rest);
    blocks_per_row = (axis.extent + kBlock - 1) / kBlock;
    total = rows * axis.extent;
    points = Points(rest);
  }
  int64_t count() const { return rows * blocks_per_row; }
  // Calls f(n) after run.block() for the blocks [begin, end), n lanes each.
  template <class F>
  void for_each(Program::Run& run, const Pointers& p, int64_t begin, int64_t end, F&& f) const {
    int64_t row = -1;
    for (int64_t b = begin; b < end; b++) {
      if (b / blocks_per_row != row) {
        row = b / blocks_per_row;
        int64_t outer[kMostAxes];
        points.values(row, outer);
        run.bind(p, outer);
      }
      const int64_t first = b % blocks_per_row * kBlock;
      const int n = int(std::min<int64_t>(kBlock, axis.extent - first));
      run.block(first, n);
      f(n);
    }
  }
};

// ---- counting narrow values ------------------------------------------------------------------------------------------------------------------------

// Occurrences of each byte or 16-bit value. Several tables, because equal neighbours would otherwise serialise on store-to-load forwarding.
void count_values(const uint8_t* data, int64_t n, uint32_t* tables) {
  int64_t i = 0;
  for (; i + 8 <= n; i += 8) {
    uint64_t v;
    memcpy(&v, data + i, 8);
#pragma clang loop unroll(full)
    for (int k = 0; k < 8; k++) tables[(k & 3) * 256 + int((v >> (8 * k)) & 255)]++;
  }
  for (; i < n; i++) tables[data[i]]++;
}
void count_values(const uint16_t* data, int64_t n, uint32_t* tables) {
  int64_t i = 0;
  for (; i + 4 <= n; i += 4) {
    uint64_t v;
    memcpy(&v, data + i, 8);
#pragma clang loop unroll(full)
    for (int k = 0; k < 4; k++) tables[(k & 3) * 65536 + int((v >> (16 * k)) & 65535)]++;
  }
  for (; i < n; i++) tables[data[i]]++;
}

struct Cell {
  int64_t at;                       // byte offset in the output
  uint32_t increment, value;        // per occurrence of `value`
};
// If address, operand and guards are functions of one narrow value that is read contiguously: count the values, then apply the kernel's function to the 256 or
// 65536 counts. The function is tabulated here, so its shape does not matter.
bool match_value_histogram(const Store& n, const Terms& terms, Plan& plan) {
  std::vector<E> loads;             // loads that differ only in how they are extended are the same load
  const auto collect = [&](const std::vector<E>& found) {
    for (E x : found) {
      const E plain = make_load(x->p, x->ty, 0);
      if (std::find(loads.begin(), loads.end(), plain) == loads.end()) loads.push_back(plain);
    }
  };
  collect(loads_in(n.addr));
  collect(loads_in(n.val));
  for (E g : n.guards) collect(loads_in(g));
  const int64_t total = volume(n.dims);
  if (loads.size() != 1 || n.dims.size() != 1 || n.op != StepOp::IAdd || n.val->k != Kind::Int) return false;
  if (loads[0]->ty != Ty::I8 && !(loads[0]->ty == Ty::I16 && total >= 65536)) return false;
  const LoadRef data = load_ref(loads[0]);
  const int thread = n.dims[0].counter, bits = bits_of(data.ty);
  if (!linear(data.addr, {thread}) || stride(data.addr, thread) != bits / 8) return false;

  E form[3];                        // the load without extension, zero-extended, sign-extended
  for (int a = 0; a < 3; a++) form[a] = make_load(loads[0]->p, loads[0]->ty, a);
  Substitution hide;                // the thread index may only occur inside that load
  const int probe = new_symbol(SymbolKind::Free, "value", 0, (int64_t(1) << bits) - 1);
  for (E f : form) hide.values[f] = make_int(symbol(probe), Ty::I64);
  if (uses(substitute(n.addr, hide), thread) || depends_on(substitute(n.val, hide), thread)) return false;
  for (E g : n.guards)
    if (depends_on(substitute(g, hide), thread)) return false;

  std::vector<Cell> cells;
  int64_t lo = INT64_MAX, hi = INT64_MIN;
  for (int64_t x = 0; x < (int64_t(1) << bits); x++) {
    IntEval eval;
    for (int a = 0; a < 3; a++) eval.given[form[a]] = a != 2 ? x : sign_extended(x, bits);
    if (!std::all_of(n.guards.begin(), n.guards.end(), [&](E g) { return eval.truth(g); })) continue;
    const Cell c{eval.of(n.addr), uint32_t(uint64_t(eval.value(n.val))), uint32_t(x)};
    lo = std::min(lo, c.at), hi = std::max(hi, c.at);
    cells.push_back(c);
  }
  if (cells.empty()) refuse("a histogram that counts nothing");
  if (hi - lo > (int64_t(1) << 40)) refuse("a histogram without known bounds");
  plan.accesses.push_back({n.slot, lo, hi + 4, true, 4});
  plan.kind = bits == 8 ? "histogram.u8" : "histogram.u16";
  plan.detail = std::to_string(total) + " values";
  plan.est_ns = shared_ns(double(total) * 0.4 + (bits == 8 ? 1000 : 500000));

  const int64_t values = int64_t(1) << bits;
  plan.run = [=, cells = std::move(cells), at = data.addr.constant_term(), from = data.slot, to = n.slot](const Pointers& p) -> rt::Fault {
    const int64_t chunks = chunks_for(double(total) * 0.4, std::min<int64_t>(rt::num_slots(), (total + 4095) / 4096));
    const Workspace workspace(size_t(values) * 4 * sizeof(uint32_t));
    if (!workspace.ok()) return out_of_memory();
    for (uint32_t s = 0; s < rt::num_slots(); s++) memset(workspace.of(s), 0, size_t(values) * 4 * sizeof(uint32_t));
    const rt::Fault f = parallel(chunks, terms.mxcsr, [&](int64_t chunk, uint32_t slot) {
      const Piece r = piece(total, 64, chunks, chunk);
      const char* data_at = p(from) + at + r.begin * bits / 8;
      if (bits == 8) count_values(reinterpret_cast<const uint8_t*>(data_at), r.end - r.begin, workspace.of<uint32_t>(slot));
      else count_values(reinterpret_cast<const uint16_t*>(data_at), r.end - r.begin, workspace.of<uint32_t>(slot));
    });
    if (f) return f;
    return parallel(1, terms.mxcsr, [&](int64_t, uint32_t) {
      for (const Cell& c : cells) {
        uint32_t count = 0;
        for (uint32_t s = 0; s < rt::num_slots(); s++)
          for (int64_t t = 0; t < 4; t++) count += workspace.of<uint32_t>(s)[t * values + c.value];
        if (count) *reinterpret_cast<uint32_t*>(p(to) + c.at) += count * c.increment;
      }
    });
  };
  return true;
}

}  // namespace

bool match_histogram(std::vector<Store>& stores, const Terms& terms, Plan& plan) {
  if (stores.size() != 1 || stores[0].kind != Effect::Atomic) return false;
  const Store& n = stores[0];
  if (n.dims.empty() || n.addr.is_constant() || !is_supported(n.op, n.ty)) return false;
  if (match_value_histogram(n, terms, plan)) return true;

  // Any bin expression with a known, small range: private tables, merged at the end.
  Bounds r;
  {
    const Assume guards(n.guards);
    r = range(n.addr);
  }
  if (!r.known() || r.lo < 0 || r.hi > (Int128(1) << 40)) refuse("bins that are not bounded by a guard");
  const int64_t lo = int64_t(r.lo), bins = int64_t(r.hi - r.lo) / 4 + 1, total = volume(n.dims);
  if (bins > (int64_t(1) << 22) || bins * 4 > total) refuse("more bins than private tables pay for");
  if (n.op == StepOp::Add && !terms.allow(GW_CONTRACT_REASSOC)) refuse("a scattered float sum; needs GW_CONTRACT_REASSOC");
  Poly bin;
  for (const auto& t : (n.addr - constant(lo)).terms) {
    if (t.second % 4) refuse("misaligned bins");
    bin.terms.push_back({t.first, t.second / 4});
  }
  const Blocks blocks(n);
  const auto program = std::make_shared<Program>(blocks.axis.counter, counters_of(blocks.rest));
  const int bin_at = program->add(make_int(bin, Ty::I32)), value_at = program->add(n.val);
  const int guard_at = n.guards.empty() ? -1 : program->add(guard_of(n));
  const auto runs = Program::runs(program);
  const double ns = double(total) * (program->ns_per_element() + 1);

  plan.accesses.push_back({n.slot, lo, lo + bins * 4, true, 4});
  plan.kind = n.op == StepOp::IAdd ? "histogram" : std::string("scatter.") + step_name(n.op);
  plan.detail = std::to_string(total) + " values, " + std::to_string(bins) + " bins";
  if (n.op == StepOp::Add) plan.used_contract |= GW_CONTRACT_REASSOC;
  plan.est_ns = shared_ns(ns + double(bins));
  plan.run = [=, to = n.slot, op = n.op](const Pointers& p) -> rt::Fault {
    const uint32_t slots = rt::num_slots();
    const Workspace workspace(size_t(bins) * 4 + 64);
    if (!workspace.ok()) return out_of_memory();
    const int64_t chunks = chunks_for(ns, blocks.count());
    for (uint32_t s = 0; s < slots; s++) std::fill_n(workspace.of<uint32_t>(s), bins + 1, neutral(op));
    const rt::Fault f = parallel(chunks, terms.mxcsr, [&](int64_t chunk, uint32_t slot) {
      uint32_t* const table = workspace.of<uint32_t>(slot);
      Program::Run& run = (*runs)[slot];
      with_op(op, [&]<StepOp Op>() {
        blocks.for_each(run, p, blocks.count() * chunk / chunks, blocks.count() * (chunk + 1) / chunks, [&](int m) {
          const uint32_t *b = reinterpret_cast<const uint32_t*>(run.reg(bin_at)), *x = reinterpret_cast<const uint32_t*>(run.reg(value_at));
          const uint32_t* g = guard_at < 0 ? nullptr : reinterpret_cast<const uint32_t*>(run.reg(guard_at));
          if (!g)
            for (int i = 0; i < m; i++) table[b[i]] = combine<Op>(table[b[i]], x[i]);
          else  // skipped values go to a dummy cell
            for (int i = 0; i < m; i++) {
              uint32_t& cell = table[g[i] ? b[i] : uint32_t(bins)];
              cell = combine<Op>(cell, x[i]);
            }
        });
      });
    });
    if (f) return f;
    const int64_t merges = chunks_for(double(bins) * slots * 0.2, bins / 1024);
    return parallel(merges, terms.mxcsr, [&](int64_t chunk, uint32_t) {
      const Piece r = piece(bins, 16, merges, chunk);
      uint32_t* const out = reinterpret_cast<uint32_t*>(p(to) + lo);
      with_op(op, [&]<StepOp Op>() {
        for (int64_t b = r.begin; b < r.end; b++) {
          uint32_t sum = out[b];
          for (uint32_t s = 0; s < slots; s++) sum = combine<Op>(sum, workspace.of<uint32_t>(s)[b]);
          out[b] = sum;
        }
      });
    });
  };
  return true;
}

bool match_reduction(std::vector<Store>& stores, const Terms& terms, Plan& plan) {
  if (stores.size() != 1 || stores[0].kind != Effect::Atomic) return false;
  const Store& n = stores[0];
  if (!n.addr.is_constant() || n.dims.empty() || !is_supported(n.op, n.ty)) return false;
  if (n.op == StepOp::Add && !terms.allow(GW_CONTRACT_REASSOC)) refuse("a float sum by atomics; needs GW_CONTRACT_REASSOC");
  const Blocks blocks(n);
  const auto program = std::make_shared<Program>(blocks.axis.counter, counters_of(blocks.rest));
  const int value_at = program->add(n.val), guard_at = n.guards.empty() ? -1 : program->add(guard_of(n));
  const auto runs = Program::runs(program);
  const double ns = double(blocks.total) * (program->ns_per_element() + 0.1);
  plan.kind = std::string("reduce.") + step_name(n.op);
  plan.detail = std::to_string(blocks.total) + " values";
  if (n.op == StepOp::Add) plan.used_contract |= GW_CONTRACT_REASSOC;
  plan.est_ns = shared_ns(ns);
  plan.run = [=, at = n.addr.constant_term(), to = n.slot, op = n.op](const Pointers& p) -> rt::Fault {
    const int64_t count = blocks.count(), chunks = chunks_for(ns, count);
    // One partial result per chunk: float sums then do not depend on which slot ran what. Double precision keeps their error below that of any float order.
    struct alignas(64) Partial { double sum = 0; uint32_t cell; };
    std::vector<Partial> partial(static_cast<size_t>(chunks));
    for (Partial& x : partial) x.cell = neutral(op);
    const rt::Lead lead;
    const rt::Fault f = parallel(chunks, terms.mxcsr, [&](int64_t chunk, uint32_t slot) {
      Program::Run& run = (*runs)[slot];
      with_op(op, [&]<StepOp Op>() {
        constexpr int kLanes = 32;
        using Sum = std::conditional_t<Op == StepOp::Add, double, uint32_t>;
        Sum lane[kLanes];
        std::fill_n(lane, kLanes, Op == StepOp::Add ? Sum(0) : Sum(neutral(Op)));
        blocks.for_each(run, p, count * chunk / chunks, count * (chunk + 1) / chunks, [&](int m) {
          const uint32_t* x = reinterpret_cast<const uint32_t*>(run.reg(value_at));
          const uint32_t* g = guard_at < 0 ? nullptr : reinterpret_cast<const uint32_t*>(run.reg(guard_at));
          const auto add = [&](int l, int i) {
            if constexpr (Op == StepOp::Add) lane[l] += double(std::bit_cast<float>(g && !g[i] ? 0u : x[i]));
            else lane[l] = combine<Op>(lane[l], g && !g[i] ? neutral(Op) : x[i]);
          };
          int i = 0;
          for (; i + kLanes <= m; i += kLanes)
            for (int l = 0; l < kLanes; l++) add(l, i + l);
          for (; i < m; i++) add(i % kLanes, i);
        });
        Partial& out = partial[size_t(chunk)];
        for (Sum x : lane)
          if constexpr (Op == StepOp::Add) out.sum += x;
          else out.cell = combine<Op>(out.cell, x);
      });
    });
    if (f) return f;
    return parallel(1, terms.mxcsr, [&](int64_t, uint32_t) {
      uint32_t* const out = reinterpret_cast<uint32_t*>(p(to) + at);
      if (op == StepOp::Add) {
        double sum = double(std::bit_cast<float>(*out));
        for (const Partial& x : partial) sum += x.sum;
        *out = std::bit_cast<uint32_t>(float(sum));
      } else {
        with_op(op, [&]<StepOp Op>() {
          for (const Partial& x : partial) *out = combine<Op>(*out, x.cell);
        });
      }
    });
  };
  return true;
}

}  // namespace gw::lift
