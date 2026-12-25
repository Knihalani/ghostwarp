// Threads that recompute each other's work:  y[i] = f(state after i + c rounds)  where a round does not depend on i.
//
// Every thread walks a prefix of one common trajectory, so one walk of length n replaces n walks of average length n / 2. The walk is bit-identical to the kernel
// for ANY recurrence: sums, running maxima, linear filters, random number generators, state machines. Integer sums, minima and maxima run in parallel (two passes),
// float sums through the order-preserving scan of module prim, anything else one round after the other.
#include <string.h>

#include <unordered_set>

#include "ghostwarp/prim.h"
#include "lift/combine.h"
#include "lift/program.h"

namespace gw::lift {
namespace {

constexpr size_t kMostStates = 8, kMostInputs = 40;  // of a recurrence: carried values, and those plus values computed from memory
constexpr int kLanes = 16;

uint32_t constant_bits(E e) {
  if (e->k == Kind::FloatConst && e->ty == Ty::F32) return std::bit_cast<uint32_t>(float(e->c));
  if (e->k == Kind::Int && e->p.is_constant() && e->ty == Ty::I32) return uint32_t(uint64_t(e->p.constant_term()));
  refuse("a recurrence that does not start from a 32-bit constant");
}

// One round, as programs over the round number.
struct Rounds {
  std::vector<uint32_t> init;             // per state
  size_t watched = 0;                     // the state that the kernel stores
  std::shared_ptr<Program> data;          // everything that does not depend on the state; evaluated in blocks
  std::vector<int> data_at;
  // Accumulation form: state = state <op> x [, y] for every link.
  struct Link {
    StepOp op;
    int x, y = -1, guard = -1;
  };
  std::vector<Link> links;
  // General form: evaluated one round at a time. Inputs: the states, then the registers data_at.
  std::shared_ptr<Program> step;
  std::vector<int> step_at;

  double ns_per_round() const {
    return data->ns_per_element() + (step ? 6 + 1.5 * double(step->size()) : 1.2 * double(links.size()));
  }
};
Rounds rounds_of(E e, const std::vector<int>& outer) {
  Rounds r;
  const int t = e->steps[0].counter;
  r.data = std::make_shared<Program>(t, outer);
  if (e->k == Kind::Fold) {
    r.init = {constant_bits(e->a[0])};
    for (const Step& n : e->steps[0].body) {
      if (n.loop) refuse("a nested loop inside a running accumulation");
      Rounds::Link l{n.op, r.data->add(n.x)};
      if (n.y) l.y = r.data->add(n.y);
      if (n.guard) l.guard = r.data->add(n.guard);
      r.links.push_back(l);
    }
    return r;
  }
  const RecurrenceView v(e);
  if (size_t(v.states) > kMostStates) refuse("a recurrence with too many states");
  r.watched = size_t(e->aux);
  r.step = std::make_shared<Program>(t, outer);
  for (int i = 0; i < v.states; i++) {
    r.init.push_back(constant_bits(v.init(i)));
    r.step->bind_input(v.ph(i), i);
  }
  const auto is_state = [&](E x) {
    for (int i = 0; i < v.states; i++)
      if (x == v.ph(i)) return true;
    return false;
  };
  std::unordered_set<E> hoisted;
  const std::function<void(E)> hoist = [&](E x) {  // the largest subexpressions without state go into the block program
    if (!hoisted.insert(x).second) return;
    if (x->k == Kind::FloatConst || (x->k == Kind::Int && x->p.is_constant()) || is_state(x)) return;
    if (!uses(x, no_symbol, is_state)) {
      r.step->bind_input(x, v.states + int(r.data_at.size()));
      r.data_at.push_back(r.data->add(x));
      return;
    }
    for (E y : x->a) hoist(y);
    for (const auto& term : x->p.terms)
      for (int i = 0; i < 4 && factor(term.first, i); i++)
        if (const Symbol S = symbol_info(factor(term.first, i)); S.k == SymbolKind::Atom) hoist(S.e);
  };
  for (int i = 0; i < v.states; i++) hoist(v.step(i));
  for (int i = 0; i < v.states; i++) r.step_at.push_back(r.step->add(v.step(i)));
  if (size_t(v.states) + r.data_at.size() > kMostInputs) refuse("a recurrence with too many inputs");
  if (r.step->has_streams()) refuse("a recurrence that reads memory at an address that depends on its state");
  return r;
}

uint32_t apply(StepOp op, uint32_t state, uint32_t x_bits, uint32_t y_bits) {
  const float s = std::bit_cast<float>(state), x = std::bit_cast<float>(x_bits), y = std::bit_cast<float>(y_bits);
  switch (op) {
    case StepOp::Sub: return std::bit_cast<uint32_t>(s - x);
    case StepOp::Mul: return std::bit_cast<uint32_t>(s * x);
    case StepOp::Fma: return std::bit_cast<uint32_t>(__builtin_fmaf(x, y, s));
    case StepOp::Fnma: return std::bit_cast<uint32_t>(__builtin_fmaf(-x, y, s));
    case StepOp::FMinX: return x < s ? x_bits : state;
    case StepOp::FMinC: return s < x ? state : x_bits;
    case StepOp::FMaxX: return x > s ? x_bits : state;
    case StepOp::FMaxC: return s > x ? state : x_bits;
    default: return with_op(op, [&]<StepOp Op>() { return combine<Op>(state, x_bits); });
  }
}
// Rounds [first, last): out[t - first] = the watched state after round t. `state` holds the state before and after. No allocation.
void walk(const Rounds& r, Program::Run& data, Program::Run* step, int64_t first, int64_t last, uint32_t* state, uint32_t* out) {
  const auto word = [](const float* p, int i) { uint32_t v; memcpy(&v, p + i, 4); return v; };
  alignas(64) float lanes[kMostInputs][kLanes], next[kMostStates][kLanes];
  const float* inputs[kMostInputs];
  const size_t states = r.init.size(), computed = r.data_at.size();
  const auto broadcast = [](float* to, uint32_t bits) { std::fill_n(to, kLanes, std::bit_cast<float>(bits)); };
  if (step) {
    for (size_t i = 0; i < states + computed; i++) inputs[i] = lanes[i];
    for (size_t i = 0; i < states; i++) broadcast(lanes[i], state[i]);
  }
  for (int64_t t = first; t < last; t += kBlock) {
    const int n = int(std::min<int64_t>(kBlock, last - t));
    data.block(t, n);
    if (!step) {
      uint32_t s = state[0];
      const Rounds::Link& only = r.links[0];
      if (r.links.size() == 1 && only.guard < 0 && is_associative(only.op)) {
        const float* x = data.reg(only.x);
        with_op(only.op, [&]<StepOp Op>() {
          for (int j = 0; j < n; j++) out[t - first + j] = s = combine<Op>(s, word(x, j));
        });
      } else {
        for (int j = 0; j < n; j++) {
          for (const Rounds::Link& l : r.links)
            if (l.guard < 0 || word(data.reg(l.guard), j)) s = apply(l.op, s, word(data.reg(l.x), j), l.y < 0 ? 0 : word(data.reg(l.y), j));
          out[t - first + j] = s;
        }
      }
      state[0] = s;
      continue;
    }
    for (int j = 0; j < n; j++) {
      for (size_t i = 0; i < computed; i++) broadcast(lanes[states + i], word(data.reg(r.data_at[i]), j));
      step->block(t + j, kLanes, inputs, 0);  // the same round in all lanes: whole vectors, which store forwarding likes
      for (size_t i = 0; i < states; i++) memcpy(next[i], step->reg(r.step_at[i]), sizeof next[i]);
      memcpy(lanes, next, states * sizeof next[0]);
      out[t - first + j] = word(lanes[r.watched], 0);
    }
  }
  if (step)
    for (size_t i = 0; i < states; i++) state[i] = word(lanes[i], 0);
}

bool strict_sum_works() {
  static const bool works = [] {
    const float in[3] = {1, 2, 3};
    float out[3] = {};
    std::vector<char> scratch(prim::scan_scratch<float>(3) + 64);
    const prim::Ctx c{reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(scratch.data()) + 63) & ~uintptr_t(63)), scratch.size() - 64, prim::kStrictOrder};
    return prim::scan<float>(c, in, out, 3, prim::Op::Add, 0.0f, false) == GW_OK && out[2] == 6;
  }();
  return works;
}

// Everything a launch needs.
struct Scan {
  Rounds rounds;
  std::shared_ptr<std::vector<Program::Run>> data, step, finish;
  std::shared_ptr<Program> finish_program;  // elementwise function of the state
  int finish_at = 0;
  Points batch{std::vector<Axis>{}};
  Offsets out_batch{Poly{}, {}};
  int64_t batches = 1, threads = 0, before = 0;  // thread i stores the state after i + before rounds
  int out_slot = 0;
  int64_t out_at = 0, out_step = 0;
  uint32_t mxcsr = 0;
  bool reversed = false;

  int64_t total() const { return threads - 1 + before; }
  // The states can be written straight into the output.
  bool in_place() const { return out_step == 4 && !finish_program && before <= 1; }
};

// One batch member on one slot. states: room for total() + 1 values, unless in_place().
void run_batch(const Scan& s, const Pointers& p, int64_t index, uint32_t slot, uint32_t* states) {
  int64_t outer[kMostAxes];
  s.batch.values(index, outer);
  Program::Run& data = (*s.data)[slot];
  Program::Run* const step = s.step ? &(*s.step)[slot] : nullptr;
  data.bind(p, outer);
  if (step) step->bind(p, outer);
  char* const out = p(s.out_slot) + s.out_at + s.out_batch.at(index);
  uint32_t* const after = s.in_place() ? reinterpret_cast<uint32_t*>(out) + (1 - s.before) : states + 1;  // after[t]: state after round t
  uint32_t state[kMostStates];
  std::copy(s.rounds.init.begin(), s.rounds.init.end(), state);
  if (s.before == 0 || !s.in_place()) after[-1] = state[s.rounds.watched];
  walk(s.rounds, data, step, 0, s.total(), state, after);
  if (s.in_place()) return;
  const uint32_t* const result = after + s.before - 1;
  Program::Run* const finish = s.finish ? &(*s.finish)[slot] : nullptr;
  if (finish) finish->bind(p, outer);
  for (int64_t i = 0; i < s.threads; i += kBlock) {
    const int n = int(std::min<int64_t>(kBlock, s.threads - i));
    const float* values = reinterpret_cast<const float*>(result + i);
    if (finish) {
      const float* const input = values;
      finish->block(i, n, &input);
      values = finish->reg(s.finish_at);
    }
    for (int j = 0; j < n; j++) memcpy(out + (i + j) * s.out_step, values + j, 4);
  }
}
// Associative operators: reduce the chunks, then a running accumulation in every chunk.
rt::Fault run_two_passes(const Scan& s, const Pointers& p, StepOp op) {
  const int64_t total = s.total(), chunks = std::min<int64_t>(rt::num_slots(), (total + kBlock - 1) / kBlock);
  std::vector<uint32_t> before(size_t(chunks) + 1, neutral(op));
  const int x_at = s.rounds.links[0].x;
  char* const out = p(s.out_slot) + s.out_at;
  const auto values = [&](uint32_t slot, int64_t first, int n) {
    Program::Run& data = (*s.data)[slot];
    data.block(first, n);
    return reinterpret_cast<const uint32_t*>(data.reg(x_at));
  };
  rt::Fault f = parallel(chunks, s.mxcsr, [&](int64_t chunk, uint32_t slot) {
    if (chunk + 1 == chunks) return;
    (*s.data)[slot].bind(p);
    const Piece r = piece(total, kBlock, chunks, chunk);
    with_op(op, [&]<StepOp Op>() {
      uint32_t lane[kLanes];
      std::fill_n(lane, kLanes, neutral(Op));
      for (int64_t t = r.begin; t < r.end; t += kBlock) {  // whole blocks: only the last chunk has another
        const uint32_t* x = values(slot, t, kBlock);
        for (int j = 0; j < kBlock; j += kLanes)
          for (int l = 0; l < kLanes; l++) lane[l] = combine<Op>(lane[l], x[j + l]);
      }
      uint32_t sum = neutral(Op);
      for (const uint32_t v : lane) sum = combine<Op>(sum, v);
      before[size_t(chunk) + 1] = sum;
    });
  });
  if (f) return f;
  before[0] = s.rounds.init[0];
  with_op(op, [&]<StepOp Op>() {
    for (size_t i = 1; i < before.size(); i++) before[i] = combine<Op>(before[i - 1], before[i]);
  });
  return parallel(chunks, s.mxcsr, [&](int64_t chunk, uint32_t slot) {
    (*s.data)[slot].bind(p);
    const Piece r = piece(total, kBlock, chunks, chunk);
    uint32_t state = before[size_t(chunk)];
    if (chunk == 0 && s.before == 0) memcpy(out, &state, 4);
    with_op(op, [&]<StepOp Op>() {
      for (int64_t t = r.begin; t < r.end; t += kBlock) {
        const int n = int(std::min<int64_t>(kBlock, r.end - t));
        const uint32_t* x = values(slot, t, n);
        uint32_t* const to = reinterpret_cast<uint32_t*>(out + (t + 1 - s.before) * s.out_step);
        if (s.out_step == 4)
          for (int j = 0; j < n; j++) to[j] = state = combine<Op>(state, x[j]);
        else
          for (int j = 0; j < n; j++) to[-j] = state = combine<Op>(state, x[j]);
      }
    });
  });
}
// A float sum in the order of the kernel. The summands are computed first, in parallel, unless they are in memory already.
rt::Fault run_strict_sum(const Scan& s, const Pointers& p) {
  const int64_t total = s.total();
  const int x_at = s.rounds.links[0].x;
  const Workspace lead;
  char* const out = p(s.out_slot) + s.out_at;
  const float* summands;
  std::unique_ptr<float[]> memory;
  if (s.rounds.data->is_plain_load(x_at, 4)) {
    (*s.data)[0].bind(p);
    summands = reinterpret_cast<const float*>((*s.data)[0].base(x_at));
  } else {
    memory.reset(new float[size_t(total)]);
    const int64_t chunks = chunks_for(double(total) * s.rounds.data->ns_per_element(), (total + kBlock - 1) / kBlock);
    const rt::Fault f = parallel(chunks, s.mxcsr, [&](int64_t chunk, uint32_t slot) {
      Program::Run& data = (*s.data)[slot];
      data.bind(p);
      const Piece r = piece(total, kBlock, chunks, chunk);
      for (int64_t t = r.begin; t < r.end; t += kBlock) {
        const int n = int(std::min<int64_t>(kBlock, r.end - t));
        data.block(t, n);
        memcpy(&memory[size_t(t)], data.reg(x_at), size_t(n) * 4);
      }
    });
    if (f) return f;
    summands = memory.get();
  }
  const float init = std::bit_cast<float>(s.rounds.init[0]);
  if (s.before == 0) {
    const rt::Fault f = parallel(1, s.mxcsr, [&](int64_t, uint32_t) { memcpy(out, &init, 4); });
    if (f) return f;
  }
  std::vector<char> scratch(prim::scan_scratch<float>(size_t(total)) + 64);
  const prim::Ctx c{reinterpret_cast<void*>((reinterpret_cast<uintptr_t>(scratch.data()) + 63) & ~uintptr_t(63)), scratch.size() - 64, prim::kStrictOrder};
  return rt::fault_trap(prim::scan<float>(c, summands, reinterpret_cast<float*>(out) + (1 - s.before), size_t(total), prim::Op::Add, init, false));
}

// for (k = i; k < n; k++): walks from the end if thread axis and round number are reversed. That changes the order of the operations. `e` is the accumulation, whose
// trip count falls with the thread index; on success it has the usual form.
bool reverse(E& e, Axis& threads, Poly& addr) {
  const Step& loop = e->steps[0];
  if (e->k != Kind::Fold || loop.body.size() != 1) return false;
  const Step& body = loop.body[0];
  if (body.loop || body.y || !is_associative(body.op)) return false;
  const int64_t total = loop.T.constant_term();  // rounds of thread 0. Thread i starts at element i and does total - i rounds
  if (total < threads.extent) return false;
  const int mirrored = new_symbol(SymbolKind::Free, "reverse", 0, threads.extent - 1), k = new_symbol(SymbolKind::Free, "k", 0, total - 1);
  Substitution rounds;
  rounds.symbols[loop.counter] = constant(total - 1) - symbol(k) - symbol(threads.counter);  // element number i + t = total - 1 - k
  Step next = loop;
  next.body[0] = substitute(body, rounds);
  if (depends_on(next.body[0].x, threads.counter) || (next.body[0].guard && depends_on(next.body[0].guard, threads.counter))) return false;
  next.counter = k;
  next.T = symbol(mirrored) + constant(total - (threads.extent - 1));  // thread i = extent - 1 - mirrored
  Substitution position;
  position.symbols[threads.counter] = constant(threads.extent - 1) - symbol(mirrored);
  addr = substitute(addr, position);
  threads.counter = mirrored;
  e = make_fold(e->a[0], {next});
  return e->k == Kind::Fold && e->steps.size() == 1 && e->steps[0].loop;
}

}  // namespace

bool match_scan(std::vector<Store>& stores, const Terms& terms, Plan& plan) {
  if (stores.size() != 1 || stores[0].kind != Effect::Set || !stores[0].guards.empty() || bits_of(stores[0].ty) != 32) return false;
  const Store& n = stores[0];
  E value = sole(n.val);
  const std::vector<E> folds = folds_in(value);
  if (folds.size() != 1) return false;
  E sum = folds[0];
  if (sum->steps.size() != 1 || !sum->steps[0].loop || bits_of(sum->ty) != 32) return false;
  if (sum->steps[0].body.empty() == (sum->k == Kind::Fold)) return false;
  if (sum->steps[0].T.is_constant() || !linear(n.addr, counters_of(n.dims))) return false;
  Axis threads{};                       // the axis that the number of rounds depends on
  int found = 0;
  std::vector<Axis> batch;
  for (const Axis& d : n.dims)
    if (uses(sum->steps[0].T, d.counter)) threads = d, found++;
    else batch.push_back(d);
  if (found != 1 || !linear(sum->steps[0].T, {threads.counter})) return false;
  const int64_t direction = stride(sum->steps[0].T, threads.counter);
  if (direction != 1 && direction != -1) return false;

  Scan s;
  Poly addr = n.addr;
  if (direction < 0) {
    if (value != sum || !reverse(sum, threads, addr)) return false;
    if (sum->steps[0].body[0].op == StepOp::Add) {
      if (!terms.allow(GW_CONTRACT_REASSOC)) refuse("a sum from every element to the end; needs GW_CONTRACT_REASSOC");
      plan.used_contract |= GW_CONTRACT_REASSOC;
    }
    value = sum;
    s.reversed = true;
  }
  s.before = sum->steps[0].T.constant_term();
  if (s.before < 0 || s.before > (1 << 24)) return false;
  // A round must not know which thread performs it.
  if (sum->k == Kind::Fold) {
    for (const Step& b : sum->steps[0].body)
      if (b.loop || depends_on(b.x, threads.counter) || (b.y && depends_on(b.y, threads.counter)) || (b.guard && depends_on(b.guard, threads.counter))) return false;
  } else {
    for (E x : sum->a)
      if (depends_on(x, threads.counter)) return false;
  }

  const std::vector<int> outer = counters_of(batch);
  s.rounds = rounds_of(sum, outer);
  s.data = Program::runs(s.rounds.data);
  if (s.rounds.step) s.step = Program::runs(s.rounds.step);
  if (value != sum) {
    s.finish_program = std::make_shared<Program>(threads.counter, outer);
    s.finish_program->bind_input(sum, 0);
    s.finish_at = s.finish_program->add(value);
    s.finish = Program::runs(s.finish_program);
  }
  s.batch = Points(batch);
  s.out_batch = Offsets(addr, batch);
  s.batches = volume(batch), s.threads = threads.extent;
  s.out_slot = n.slot, s.out_at = addr.constant_term(), s.out_step = stride(addr, threads.counter);
  s.mxcsr = terms.mxcsr;

  const Rounds::Link* const link = s.rounds.links.size() == 1 && s.rounds.links[0].guard < 0 ? &s.rounds.links[0] : nullptr;
  const double ns = double(s.batches) * (double(s.total()) * s.rounds.ns_per_round() + double(s.threads) * (s.in_place() ? 0 : 0.5));
  const bool large = s.batches == 1 && s.threads > 16384 && !s.finish_program && s.before <= 1;
  const bool two_passes = large && link && link->op != StepOp::Add && is_associative(link->op) && (s.out_step == 4 || s.out_step == -4);
  const bool reordered_sum = large && link && link->op == StepOp::Add && s.reversed && s.out_step == -4;
  const bool strict_sum = large && link && link->op == StepOp::Add && !s.reversed && s.out_step == 4 && !terms.flushes();
  plan.kind = sum->k == Kind::Recurrence ? "recurrence" : std::string("scan.") + (link ? step_name(link->op) : "mixed");
  plan.detail = std::to_string(s.threads) + (s.before == 0 ? ", exclusive" : s.before == 1 ? ", inclusive" : ", after " + std::to_string(s.before) + " rounds") +
                (s.reversed ? ", from the end" : "") + (s.batches > 1 ? ", batch of " + std::to_string(s.batches) : "") +
                (sum->k == Kind::Recurrence ? ", " + std::to_string(s.rounds.init.size()) + " state values" : "");
  plan.est_ns = two_passes || reordered_sum || strict_sum ? shared_ns(2 * ns) : s.batches > 1 ? shared_ns(ns) : ns;
  plan.run = [s = std::move(s), ns, two_passes, reordered_sum, strict_sum, op = link ? link->op : StepOp::Mul](const Pointers& p) -> rt::Fault {
    if (!rt::in_region()) {
      if (strict_sum && strict_sum_works()) return run_strict_sum(s, p);
      if (two_passes || reordered_sum) {
        const Workspace lead;
        return run_two_passes(s, p, op);
      }
    }
    const int64_t chunks = chunks_for(ns, s.batches);
    std::unique_ptr<uint32_t[]> states;
    const size_t room = s.in_place() ? 0 : size_t(s.total()) + 16;
    if (room) states.reset(new uint32_t[room * rt::num_slots()]);
    const Workspace lead;
    return parallel(chunks, s.mxcsr, [&](int64_t chunk, uint32_t slot) {
      for (int64_t b = s.batches * chunk / chunks; b < s.batches * (chunk + 1) / chunks; b++) run_batch(s, p, b, slot, states.get() + room * slot);
    });
  };
  return true;
}

}  // namespace gw::lift
