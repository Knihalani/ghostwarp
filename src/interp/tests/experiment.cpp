#include "experiment.h"

#include <gtest/gtest.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <map>
#include <memory>
#include <set>

#include "../../ptx/tests/ir_machine.h"

namespace gwt {
namespace {

// 64-byte aligned memory with a margin on both sides that must stay untouched.
class Guarded {
 public:
  explicit Guarded(const std::vector<char>& contents) : size_(contents.size()), raw_(size_ + 3 * kMargin, kFill) {
    start_ = reinterpret_cast<char*>((uint64_t(raw_.data()) + kMargin + 63) & ~63ull);
    if (size_) std::memcpy(start_, contents.data(), size_);
  }
  Guarded(const Guarded&) = delete;
  Guarded& operator=(const Guarded&) = delete;
  char* data() const { return start_; }
  std::vector<char> contents() const { return {start_, start_ + size_}; }
  bool intact() const {
    for (const char* p = raw_.data(); p < start_; p++) if (*p != kFill) return false;
    for (const char* p = start_ + size_; p < raw_.data() + raw_.size(); p++) if (*p != kFill) return false;
    return true;
  }

 private:
  static constexpr size_t kMargin = 256;
  static constexpr char kFill = 0x5a;
  size_t size_;
  std::vector<char> raw_;
  char* start_;
};

}  // namespace

// Fresh memory for one run: module variables, buffers, the packed parameters and the launch record.
struct Experiment::Prepared {
  Prepared(const gw::ptx::Source& source, const gw::KernelInfo& info, const Launch& l, const std::vector<Argument>& arguments) {
    for (const gw::ptx::GlobalVar& g : source.globals()) {
      std::vector<char> bytes = g.init;
      bytes.resize(g.size);
      variables.emplace(g.name, bytes);
    }
    for (const gw::ptx::GlobalVar& g : source.globals()) {
      if (!g.relocs.empty()) has_addresses.insert(g.name);
      for (const auto& r : g.relocs) {
        const uint64_t base = r.is_function ? source.function_token(r.symbol) : uint64_t(variables.at(r.symbol).data());
        const uint64_t value = base + uint64_t(r.addend);
        std::memcpy(variables.at(g.name).data() + r.offset, &value, 8);
      }
    }
    for (const Argument& a : arguments) buffers.push_back(std::make_unique<Guarded>(a.bytes));
    for (size_t i = 0; i < arguments.size(); i++) {
      for (const Argument::Pointer& p : arguments[i].pointers) {
        const char* const target = buffers[p.argument]->data();
        std::memcpy(buffers[i]->data() + p.offset, &target, 8);
      }
    }
    EXPECT_GE(arguments.size(), info.params.size()) << info.name;
    for (size_t i = 0; i < arguments.size() && i < info.params.size(); i++) {
      const char* const address = buffers[i]->data();
      const void* const from = arguments[i].is_buffer ? static_cast<const void*>(&address) : address;
      const size_t size = arguments[i].is_buffer ? 8 : arguments[i].bytes.size();
      EXPECT_EQ(size, info.params[i].size) << info.name << ", parameter " << i;
      std::memcpy(params + info.params[i].offset, from, size);
    }
    launch.params = params;
    launch.nblocks = launch.threads_per_block = 1;
    for (int d = 0; d < 3; d++) {
      launch.grid[d] = l.grid[d], launch.block[d] = l.block[d];
      launch.nblocks *= l.grid[d], launch.threads_per_block *= l.block[d];
    }
    launch.dynamic_shared = (info.static_shared + 15) & ~15u;
    launch.shared_bytes = l.dynamic_shared ? launch.dynamic_shared + l.dynamic_shared : info.static_shared;
  }
  void collect(const std::vector<Argument>& arguments, Outcome* o) const {
    for (size_t i = 0; i < buffers.size(); i++) {
      EXPECT_TRUE(buffers[i]->intact()) << "wrote outside of argument " << i;
      o->buffers.push_back(arguments[i].is_buffer ? buffers[i]->contents() : std::vector<char>());
      for (const Argument::Range& r : arguments[i].unspecified) if (arguments[i].is_buffer) std::fill_n(o->buffers[i].begin() + long(r.offset), r.size, '\0');
    }
    for (const auto& [name, memory] : variables) {
      EXPECT_TRUE(memory.intact()) << "wrote outside of " << name;
      if (!has_addresses.count(name)) o->variables[name] = memory.contents();
    }
  }

  std::map<std::string, Guarded> variables;
  std::set<std::string> has_addresses;
  std::vector<std::unique_ptr<Guarded>> buffers;
  alignas(64) char params[1024 + 64] = {};
  gw::GwLaunch launch;
};

Experiment::Experiment(std::string_view ptx) {
  auto r = gw::ptx::Source::parse({&ptx, 1});
  if (r) source_ = *r;
  else ADD_FAILURE() << r.error().detail;
}

Outcome Experiment::interpret(const std::string& kernel, const Launch& launch, const std::vector<Argument>& arguments) {
  Outcome o;
  const auto info = gw::ptx::describe(*source_, kernel);
  if (!info) { o.error = info.error().detail, o.code = info.code(); return o; }
  Prepared p(*source_, *info, launch, arguments);
  std::vector<char> shared(p.launch.shared_bytes + 128);
  gw::WorkerCtx worker;
  worker.shared = reinterpret_cast<char*>((uint64_t(shared.data()) + 63) & ~63ull);
  worker.shared_cap = p.launch.shared_bytes;
  const auto resolve = [&](std::string_view name) -> void* {
    const auto v = p.variables.find(std::string(name));
    return v == p.variables.end() ? nullptr : v->second.data();
  };
  const FloatMode mode(info->mxcsr(0));
  const auto steps = gw::interp::run_blocks(*source_, kernel, resolve, p.launch, worker, 0, p.launch.nblocks);
  if (steps) o.steps = *steps;
  else o.error = steps.error().detail, o.code = steps.code();
  p.collect(arguments, &o);
  return o;
}

Outcome Experiment::execute(const std::string& kernel, const Launch& launch, const std::vector<Argument>& arguments, bool optimise) {
  Outcome o;
  auto context = std::make_unique<llvm::LLVMContext>();
  auto lowered = gw::ptx::lower(*source_, kernel, *context);
  if (!lowered) { o.error = lowered.error().detail, o.code = lowered.code(); return o; }
  Prepared p(*source_, lowered->info, launch, arguments);
  IrMachine::Symbols symbols;
  for (const auto& [name, memory] : p.variables) symbols[name] = memory.data();
  IrMachine machine(std::move(*lowered), std::move(context), symbols, optimise);
  o.error = machine.run(p.launch);
  p.collect(arguments, &o);
  return o;
}

Outcome Experiment::compare(const std::string& kernel, const Launch& launch, const std::vector<Argument>& arguments) {
  Outcome a = interpret(kernel, launch, arguments);
  const Outcome b = execute(kernel, launch, arguments);
  EXPECT_EQ(a.error, "") << kernel;
  EXPECT_EQ(b.error, "") << kernel;
  if (a.buffers.size() != b.buffers.size()) { ADD_FAILURE() << kernel << ": one of the two did not run"; return a; }
  for (size_t i = 0; i < a.buffers.size(); i++) {
    if (a.buffers[i] == b.buffers[i]) continue;
    size_t at = 0;
    while (a.buffers[i][at] == b.buffers[i][at]) at++;
    ADD_FAILURE() << kernel << ": argument " << i << " differs at byte " << at << " of " << a.buffers[i].size();
  }
  for (const auto& [name, bytes] : a.variables) EXPECT_TRUE(bytes == b.variables.at(name)) << kernel << ": variable " << name << " differs";
  return a;
}

}  // namespace gwt
