// Scheduling of threads and blocks, checked memory, race detection, calls.
#include "executor.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <set>
#include <utility>

#include "planted_bugs.h"

namespace gwref {

namespace {
constexpr size_t kMaxRaceReports = 8;
constexpr size_t kMaxCallDepth = 200;

uint64_t align16(uint64_t v) { return (v + 15) & ~15ull; }

bool uses_f64(const Function& f, std::set<const Function*>& seen) {
  if (!seen.insert(&f).second) return false;
  return std::any_of(f.body.begin(), f.body.end(), [&](const Instruction& in) {
    auto is_f64 = [](Type t) { return t.is_float() && t.bits == 64; };
    return is_f64(in.type) || is_f64(in.type2) || (in.callee && uses_f64(*in.callee, seen));
  });
}
}  // namespace

// ---- machine --------------------------------------------------------------------------------------------------------

void Machine::add_region(void* p, uint64_t bytes, std::string name) { regions_[uint64_t(p)] = {uint64_t(p), bytes, std::move(name)}; }
void Machine::remove_region(void* p) { regions_.erase(uint64_t(p)); }

void Machine::launch(const std::string& kernel, Dim3 grid, Dim3 block, const std::vector<uint8_t>& params, uint64_t dynamic_shared) {
  const Function* f = module.find_kernel(kernel);
  if (!f) throw Error("no kernel '" + kernel + "'");
  if (params.size() != f->signature_bytes)
    throw Error("kernel '" + kernel + "' takes " + std::to_string(f->signature_bytes) + " bytes of parameters, got " + std::to_string(params.size()));
  if (!grid.volume() || !block.volume()) throw Error("empty launch");
  if (launch_count_++ == 0)
    for (auto& [name, v] : module.variables)
      if (v.storage && v.bytes) add_region(v.storage, v.bytes, name);
  Launch(*this, *f, grid, block, params, dynamic_shared).run();
}

// ---- scheduling -----------------------------------------------------------------------------------------------------

Launch::Launch(Machine& machine, const Function& kernel, Dim3 grid, Dim3 block, const std::vector<uint8_t>& params, uint64_t dynamic_shared)
    : machine_(machine), kernel_(kernel), grid_(grid), block_(block), params_(params), dynamic_shared_(dynamic_shared), options_(machine.options),
      stats_(machine.stats), random_(machine.options.seed + machine.launch_count_), serial_(machine.launch_count_) {
  std::set<const Function*> seen;
  flush_all_ = options_.flush_all && !uses_f64(kernel, seen);
}

std::unique_ptr<Block> Launch::make_block(uint32_t index) {
  auto b = std::make_unique<Block>();
  b->index = index;
  b->id[0] = index % grid_.x;
  b->id[1] = index / grid_.x % grid_.y;
  b->id[2] = index / grid_.x / grid_.y;
  b->shared.assign(align16(machine_.module.shared_bytes) + dynamic_shared_, uint8_t(options_.garbage));
  if (options_.detect_races) b->shared_shadow.resize(b->shared.size());
  b->threads.resize(block_.volume());
  for (uint32_t i = 0; i < b->threads.size(); ++i) {
    Thread& t = b->threads[i];
    t.index = i;
    t.tid[0] = i % block_.x;
    t.tid[1] = i / block_.x % block_.y;
    t.tid[2] = i / block_.x / block_.y;
    t.lane = i % kWarp;
    t.warp = i / kWarp;
    t.local.assign(align16(kernel_.local_bytes), uint8_t(options_.garbage));
    Frame& f = t.stack.emplace_back();
    f.function = &kernel_;
    f.registers.assign(kernel_.registers, options_.garbage);
    f.params = params_;
    f.params.resize(kernel_.param_bytes);
  }
  ++stats_.blocks;
  stats_.threads += b->threads.size();
  return b;
}

void Launch::run() {
  std::vector<uint32_t> order(grid_.volume());
  for (size_t i = 0; i < order.size(); ++i) order[i] = uint32_t(options_.order == Options::Order::Reverse ? order.size() - 1 - i : i);
  if (options_.order == Options::Order::Random) std::shuffle(order.begin(), order.end(), random_);

  std::vector<std::unique_ptr<Block>> resident;
  size_t next = 0;
  while (next < order.size() || !resident.empty()) {
    while (next < order.size() && resident.size() < std::max(1u, options_.resident_blocks)) resident.push_back(make_block(order[next++]));
    bool progress = false;
    for (auto& b : resident) progress |= advance(*b);
    size_t before = resident.size();
    std::erase_if(resident, [&](const auto& b) { return finished(*b); });
    if (!progress && resident.size() == before) deadlock(*resident.front());
  }

  stats_.steps += steps_;
  for (auto& [name, f] : machine_.module.functions)
    for (const Instruction& in : f->body)
      if (in.count) stats_.opcodes[in.text] += std::exchange(in.count, 0);
}

bool Launch::advance(Block& b) { return run_threads(b) || run_warp_operations(b) || release_barrier(b); }

bool Launch::finished(const Block& b) const {
  return std::all_of(b.threads.begin(), b.threads.end(), [](const Thread& t) { return t.state == Thread::State::Finished; });
}

bool Launch::run_threads(Block& b) {
  bool any = false;
  size_t n = b.threads.size();
  std::vector<uint32_t> order;
  if (options_.order == Options::Order::Random) {
    order.resize(n);
    for (size_t i = 0; i < n; ++i) order[i] = uint32_t(i);
    std::shuffle(order.begin(), order.end(), random_);
  }
  for (size_t i = 0; i < n; ++i) {
    Thread& t = b.threads[!order.empty() ? order[i] : options_.order == Options::Order::Reverse ? n - 1 - i : i];
    if (t.state != Thread::State::Running) continue;
    any = true;
    uint64_t quantum = options_.order == Options::Order::Random ? 1 + random_() % options_.quantum : options_.quantum;
    while (quantum-- && step(b, t)) {
    }
  }
  return any;
}

// All threads that have not returned must stand at the same barrier. PTX would also accept different bar.sync instructions with one id; the engine's
// contract does not, so such a program is reported instead of run.
bool Launch::release_barrier(Block& b) {
  const Instruction* barrier = nullptr;
  for (const Thread& t : b.threads) {
    if (t.state == Thread::State::Finished) continue;
    if (t.state != Thread::State::AtBarrier) return false;
    if (!barrier) barrier = t.waiting_at;
    if (barrier != t.waiting_at) fault(b, t, *t.waiting_at, "threads wait at different barriers (the other one is in line " + std::to_string(barrier->line) + ")");
  }
  if (!barrier) return false;
  ++b.epoch;
  ++stats_.barriers;
  uint32_t count = 0, waiting = 0;
  for (const Thread& t : b.threads)
    if (t.state == Thread::State::AtBarrier) ++waiting, count += t.barrier_predicate;
  for (Thread& t : b.threads) {
    if (t.state != Thread::State::AtBarrier) continue;
    if (barrier->has(Mod::Red)) {
      const Operand& d = barrier->args[0];
      if (barrier->has(Mod::Popc)) write(t, d, count, kU32);
      else write_predicate(t, d.reg, barrier->has(Mod::And) ? count == waiting : count > 0);
    }
    t.state = Thread::State::Running;
    t.waiting_at = nullptr;
  }
  return true;
}

void Launch::deadlock(Block& b) {
  size_t barrier = 0, warp = 0;
  const Thread* first = nullptr;
  for (const Thread& t : b.threads) {
    if (t.state == Thread::State::AtBarrier) ++barrier;
    if (t.state == Thread::State::AtWarpOp) ++warp;
    if (!first && t.state == Thread::State::AtWarpOp) first = &t;
  }
  if (!first) first = &b.threads[0];
  fault(b, *first, *first->waiting_at,
        "deadlock: " + std::to_string(warp) + " threads wait at warp operations and " + std::to_string(barrier) + " at a barrier that others never reach");
}

void Launch::fault(const Block& b, const Thread& t, const Instruction& in, const std::string& what) const {
  throw Fault(kernel_.name + ": " + what + ", PTX line " + std::to_string(in.line) + " (" + in.text + "), block " + std::to_string(b.index) + " thread " +
              std::to_string(t.index));
}

// ---- memory ---------------------------------------------------------------------------------------------------------

uint8_t* Launch::memory(Block& b, Thread& t, const Instruction& in, Space space, uint64_t address, unsigned bytes, Access access, const void* data) {
  if (space == Space::Generic) {
    uint64_t window = address & kWindowMask;
    space = window == kSharedWindow ? Space::Shared : window == kLocalWindow ? Space::Local : window == kParamWindow ? Space::Param : Space::Global;
    if (space != Space::Global) address &= ~kWindowMask;
  }
  if (address % bytes) fault(b, t, in, "misaligned access of " + std::to_string(bytes) + " bytes");

  auto check_races = [&](Shadow* shadow, const uint8_t* at, bool shared) {
    for (unsigned k = 0; k < bytes; ++k) {
      bool same = access == Access::Write && data && at[k] == static_cast<const uint8_t*>(data)[k];
      check_race(shadow[k], {serial_, b.index, t.index, b.epoch}, in, access, same, address + k, shared);
    }
  };
  auto inside = [&](size_t size) { return address + bytes <= size && address < size; };

  switch (space) {
    case Space::Shared:
      if (!inside(b.shared.size())) fault(b, t, in, "shared memory access out of bounds, offset " + std::to_string(address));
      if (options_.detect_races) check_races(&b.shared_shadow[address], &b.shared[address], true);
      return &b.shared[address];
    case Space::Local:
      if (!inside(t.local.size())) fault(b, t, in, "private memory access out of bounds, offset " + std::to_string(address));
      return &t.local[address];
    case Space::Param:
      if (!inside(t.frame().params.size())) fault(b, t, in, "parameter access out of bounds, offset " + std::to_string(address));
      return &t.frame().params[address];
    default: break;
  }

  auto it = machine_.regions_.upper_bound(address);
  if (it == machine_.regions_.begin()) fault(b, t, in, "access outside every allocation");
  const Machine::Region& r = std::prev(it)->second;
  if (address + bytes > r.base + r.bytes)
    fault(b, t, in, "access outside every allocation, " + std::to_string(address - r.base) + " bytes after the start of '" + r.name + "' (" + std::to_string(r.bytes) + " bytes)");
  if (options_.detect_races && space != Space::Const) {
    std::vector<Shadow>& shadow = shadows_[r.base];
    if (shadow.size() < r.bytes) shadow.resize(r.bytes);
    check_races(&shadow[address - r.base], reinterpret_cast<uint8_t*>(address), false);
  }
  return reinterpret_cast<uint8_t*>(address);
}

std::string Accessors::str() const {
  if (block == kSeveral) return "several blocks";
  std::string s = "block " + std::to_string(block);
  return thread == kSeveral ? s + " several threads" : s + " thread " + std::to_string(thread);
}

// Two accesses conflict if they are in one launch, by different threads, not separated by a barrier, at least one writes, and not both are atomic.
void Launch::check_race(Shadow& s, const Accessors& me, const Instruction& in, Access access, bool same_value, uint64_t address, bool shared) {
  const char* kind = nullptr;
  const Accessors* other = nullptr;
  bool after_write = s.writers.concurrent_with(me);
  if (access == Access::Read) {
    if (after_write) kind = "write-read", other = &s.writers;
  } else if (after_write && !same_value && !(access == Access::Atomic && s.atomic_write)) {
    kind = "write-write", other = &s.writers;
  } else if (s.readers.concurrent_with(me)) {
    kind = "read-write", other = &s.readers;
  } else if (after_write && same_value) {
    ++stats_.same_value_writes;
  }
  if (kind && stats_.race_count++ < kMaxRaceReports) {
    char address_text[32];
    std::snprintf(address_text, sizeof address_text, "%#llx", (unsigned long long)address);
    stats_.races.push_back(std::string(kind) + " race in kernel " + kernel_.name + " on " + (shared ? "shared" : "global") + " address " + address_text +
                           ", PTX line " + std::to_string(in.line) + " (" + in.text + "): " + other->str() + " and " + me.str());
  }
  if (access == Access::Read) {
    s.readers.add(me);
  } else {
    s.writers.add(me);
    s.atomic_write = access == Access::Atomic;
  }
}

std::string Launch::read_string(Block& b, Thread& t, const Instruction& in, uint64_t address) {
  std::string s;
  while (char c = char(*memory(b, t, in, Space::Generic, address++, 1, Access::Read))) s += c;
  return s;
}

// ---- operands -------------------------------------------------------------------------------------------------------

uint64_t Launch::special(const Block& b, const Thread& t, const Operand& o) const {
  auto pick = [&](Dim3 d) { return o.axis == 0 ? d.x : o.axis == 1 ? d.y : d.z; };
  switch (o.special) {
    case SpecialReg::Tid: return t.tid[o.axis];
    case SpecialReg::Ntid: return pick(block_);
    case SpecialReg::Ctaid: return b.id[o.axis];
    case SpecialReg::Nctaid: return pick(grid_);
    case SpecialReg::LaneId: return t.lane;
    case SpecialReg::WarpId: return t.warp;
    case SpecialReg::NWarpId: return (block_.volume() + kWarp - 1) / kWarp;
    case SpecialReg::GridId: return 0;
    case SpecialReg::MaskEq: return 1u << t.lane;
    case SpecialReg::MaskLt: return (1u << t.lane) - 1;
    case SpecialReg::MaskLe: return uint32_t((2ull << t.lane) - 1);
    case SpecialReg::MaskGt: return uint32_t(~((2ull << t.lane) - 1));
    case SpecialReg::MaskGe: return uint32_t(~((1ull << t.lane) - 1));
    case SpecialReg::Clock: return steps_;
    case SpecialReg::SmId: return 0;
    case SpecialReg::NSmId: return 1;
  }
  return 0;
}

uint64_t Launch::read(const Block& b, Thread& t, const Operand& o, Type type) const {
  uint64_t v = 0;
  switch (o.kind) {
    case Operand::Kind::Register: v = t.frame().registers[size_t(o.reg)]; break;
    case Operand::Kind::Immediate: v = o.value; break;
    // A float immediate has a width of its own and is converted to the type of the instruction.
    case Operand::Kind::Float32:
      v = !type.is_float() || type.bits == 32 ? o.value : encode(round_to(decode(o.value, {TypeClass::Float, 32}), type.lane(), Rounding::Nearest), type.lane());
      break;
    case Operand::Kind::Float64:
      v = !type.is_float() || type.bits == 64 ? o.value : encode(round_to(decode(o.value, {TypeClass::Float, 64}), type.lane(), Rounding::Nearest), type.lane());
      break;
    case Operand::Kind::Special: v = special(b, t, o); break;
    case Operand::Kind::Symbol:
      if (!o.resolved) throw Error("unresolved symbol '" + o.name + "'");
      v = uint64_t(o.offset) + (o.space == Space::Local ? t.frame().local_base : 0);
      break;
    default: throw Error("operand of an unexpected kind");
  }
  if (type.is_predicate()) return (v & 1) ^ uint64_t(o.negated);
  return v & low_mask(type.width());
}

int64_t Launch::read_signed(const Block& b, Thread& t, const Operand& o, Type type) const {
  uint64_t v = read(b, t, o, type);
  return type.is_signed() ? sign_extend(v, type.bits) : int64_t(v);
}

uint64_t Launch::address_of(Thread& t, const Operand& o) const {
  if (o.kind != Operand::Kind::Address) throw Error("expected an address operand");
  uint64_t a = uint64_t(o.offset);
  if (o.reg >= 0) a += t.frame().registers[size_t(o.reg)];
  if (!o.name.empty() && o.space == Space::Local) a += t.frame().local_base;
  return a;
}

void Launch::write(Thread& t, const Operand& o, uint64_t value, Type type) const {
  if (o.kind == Operand::Kind::None) return;
  if (o.kind != Operand::Kind::Register) throw Error("the destination is not a register");
  // Registers may be wider than the instruction. Signed results are sign-extended, all others zero-extended.
  value &= low_mask(type.width());
  if (type.is_signed() && type.lanes == 1) value = uint64_t(sign_extend(value, type.bits));
  t.frame().registers[size_t(o.reg)] = value;
}

void Launch::write_predicate(Thread& t, int reg, bool value) const {
  if (reg >= 0) t.frame().registers[size_t(reg)] = value;
}

// ---- calls ----------------------------------------------------------------------------------------------------------

bool Launch::return_from(Thread& t) {
  if (t.stack.size() == 1) {
    t.stack.clear();
    t.state = Thread::State::Finished;
    return false;
  }
  Frame callee = std::move(t.stack.back());
  t.stack.pop_back();
  t.local.resize(callee.local_base);
  const std::vector<Operand>& args = callee.call->args;
  if (callee.function->returns_value && args.size() > 1 && args[0].kind == Operand::Kind::List && !args[0].list.empty()) {
    const Variable& result = callee.function->result;
    if (result.reg >= 0) write(t, args[0].list[0], callee.registers[size_t(result.reg)], result.type);
    else std::memcpy(&t.frame().params.at(size_t(args[0].list[0].offset)), &callee.params.at(result.offset), result.bytes);
  }
  return true;
}

// call (results), target, (arguments), prototype. Results and arguments are .param variables of the caller, or registers if the callee declares .reg.
bool Launch::call(Block& b, Thread& t, const Instruction& in) {
  size_t k = 0;
  const Operand* results = nullptr;
  if (in.args[0].kind == Operand::Kind::List) results = &in.args[k++];
  const Operand& target = in.args.at(k++);
  const Operand* args = k < in.args.size() && in.args[k].kind == Operand::Kind::List ? &in.args[k] : nullptr;

  const Function* callee = in.callee;
  if (target.kind == Operand::Kind::Register) {
    uint64_t token = read(b, t, target, kU64);
    uint64_t index = ((token & ~kWindowMask) >> 4) - 1;
    if ((token & kWindowMask) != kFunctionWindow || index >= machine_.module.function_table.size()) fault(b, t, in, "call through a bad function pointer");
    callee = machine_.module.function_table[index];
  }
  if (!callee || callee->is_declaration) return builtin_call(b, t, in, callee ? callee->name : target.name, args, results);
  if (t.stack.size() >= kMaxCallDepth) fault(b, t, in, "recursion too deep");
  if (args ? args->list.size() != callee->params.size() : !callee->params.empty()) fault(b, t, in, "wrong number of arguments for '" + callee->name + "'");

  Frame f;
  f.function = callee;
  f.registers.assign(callee->registers, options_.garbage);
  f.params.assign(callee->param_bytes, 0);
  f.call = &in;
  for (size_t i = 0; i < callee->params.size(); ++i) {
    const Variable& p = callee->params[i];
    const Operand& a = args->list[i];
    if (p.reg >= 0) {
      f.registers[size_t(p.reg)] = read(b, t, a, p.type);
      continue;
    }
    if (a.kind != Operand::Kind::Symbol || a.space != Space::Param) fault(b, t, in, "arguments must be .param variables");
    std::memcpy(&f.params.at(p.offset), &t.frame().params.at(size_t(a.offset)), p.bytes);
  }
  f.local_base = align16(t.local.size());
  t.local.resize(f.local_base + align16(callee->local_bytes), uint8_t(options_.garbage));
  t.stack.push_back(std::move(f));
  return true;
}

// The system calls that CUDA programs know as printf, assert, malloc and free.
bool Launch::builtin_call(Block& b, Thread& t, const Instruction& in, const std::string& name, const Operand* args, const Operand* results) {
  auto argument = [&](size_t i) {
    uint64_t v = 0;
    std::memcpy(&v, &t.frame().params.at(size_t(args->list.at(i).offset)), 8);
    return v;
  };
  auto result = [&](uint64_t v, size_t bytes) {
    if (results && !results->list.empty()) std::memcpy(&t.frame().params.at(size_t(results->list[0].offset)), &v, bytes);
  };
  if (name == "vprintf") {
    result(uint64_t(print_formatted(b, t, in, argument(0), argument(1))), 4);
    return true;
  }
  if (name == "__assertfail") {
    fault(b, t, in, "assertion '" + read_string(b, t, in, argument(0)) + "' failed");
  }
  if (name == "malloc") {
    uint64_t bytes = argument(0);
    auto memory = std::make_unique<uint8_t[]>(bytes + 1);
    std::memset(memory.get(), int(options_.garbage & 255), bytes);
    uint64_t base = uint64_t(memory.get());
    machine_.add_region(memory.get(), bytes, "device heap");
    machine_.heap_.emplace_back(base, std::move(memory));
    result(base, 8);
    return true;
  }
  if (name == "free") {
    uint64_t p = argument(0);
    auto it = std::find_if(machine_.heap_.begin(), machine_.heap_.end(), [&](auto& h) { return h.first == p; });
    if (p && it == machine_.heap_.end()) fault(b, t, in, "free of a pointer that malloc did not return");
    if (p) machine_.remove_region(reinterpret_cast<void*>(p));  // the memory itself stays: a use after free is out of bounds, not undefined
    return true;
  }
  throw Error("call to undefined function '" + name + "' in PTX line " + std::to_string(in.line));
}

}  // namespace gwref
