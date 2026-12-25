// ptx_leg: plays the engine with nothing but module ptx, so that the front end can be fuzzed without the rest: no vectoriser, no planner, no deferral.
//
//   ptx_leg --interp PTX SPEC DUMP     the engine's fallback interpreter (src/interp)
//   ptx_leg --lower PTX SPEC DUMP      the scalar LLVM IR that all back ends start from, compiled and run one thread at a time
//   ptx_leg --interp|--lower --batch LIST
//
// Same specifications, dumps and exit codes as gwrun. Items are carried out one after the other.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>

#include <fcntl.h>
#include <unistd.h>

#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include "interp/interp.h"
#include "oracle/spec.h"
#include "ptx/frontend.h"
#include "ptx/tests/ir_machine.h"

namespace {

using gwspec::Step;

struct Failure {
  int code;
  std::string message;
};

[[noreturn]] void fail(const gw::Error& e, const std::string& where) {
  const bool fault = e.code == GW_ERROR_LAUNCH_FAILURE || e.code == GW_ERROR_ASSERT || e.code == GW_ERROR_ILLEGAL_ADDRESS;
  throw Failure{e.code == GW_ERROR_NOT_IMPLEMENTED ? 77 : fault ? gwspec::kFault : gwspec::kError, where + ": gwResult " + std::to_string(int(e.code)) + ": " + e.detail};
}

struct Release {
  void operator()(char* p) const { std::free(p); }
};
using Memory = std::unique_ptr<char, Release>;

Memory allocate(size_t bytes) {
  constexpr size_t kAlign = 256;  // and at least as much space behind the end, so that an end pointer belongs to nobody
  Memory p(static_cast<char*>(std::aligned_alloc(kAlign, (bytes + 2 * kAlign - 1) / kAlign * kAlign)));
  if (!p) throw Failure{gwspec::kError, "out of memory"};
  return p;
}

class Program {
 public:
  Program(const std::string& ptx, const gwspec::Spec& spec, bool lower) : spec_(spec), lower_(lower), buffers_(spec.buffers.size()) {
    std::string_view text = ptx;
    auto source = gw::ptx::Source::parse({&text, 1});
    if (!source) fail(source.error(), "parse");
    source_ = *source;
    for (const gw::ptx::GlobalVar& g : source_->globals()) {
      Memory m = allocate(g.size);
      std::memset(m.get(), 0, g.size);
      std::memcpy(m.get(), g.init.data(), g.init.size());
      variables_[g.name] = {std::move(m), g.size};
    }
    for (const gw::ptx::GlobalVar& g : source_->globals()) {
      for (const auto& r : g.relocs) {
        uint64_t value = (r.is_function ? source_->function_token(r.symbol) : uint64_t(variables_.at(r.symbol).memory.get())) + uint64_t(r.addend);
        std::memcpy(variables_.at(g.name).memory.get() + r.offset, &value, sizeof value);
      }
    }
  }

  std::vector<uint8_t> run() {
    for (const Step& s : spec_.steps) step(s);
    std::vector<uint8_t> out;
    for (size_t i = 0; i < buffers_.size(); ++i)
      if (buffers_[i]) out.insert(out.end(), buffers_[i].get(), buffers_[i].get() + spec_.buffers[i].bytes);
    for (const std::string& name : spec_.dumped_globals) {
      const Variable& v = variable(name);
      out.insert(out.end(), v.memory.get(), v.memory.get() + v.bytes);
    }
    return out;
  }

 private:
  struct Variable {
    Memory memory;
    size_t bytes;
  };
  const gwspec::Spec& spec_;
  const bool lower_;
  std::shared_ptr<const gw::ptx::Source> source_;
  std::map<std::string, Variable, std::less<>> variables_;
  std::vector<Memory> buffers_;
  std::map<std::string, std::pair<gw::KernelInfo, std::unique_ptr<gwt::IrMachine>>> compiled_;

  const Variable& variable(const std::string& name) const {
    auto it = variables_.find(name);
    if (it == variables_.end()) throw Failure{gwspec::kError, "no module variable '" + name + "'"};
    return it->second;
  }
  template <class F>
  static void* address_of(F* function) {
    return reinterpret_cast<void*>(function);
  }
  char* address(int buffer, size_t offset) const { return buffers_[size_t(buffer)].get() + offset; }

  void launch(const Step& s) {
    const std::string where = "specification line " + std::to_string(s.line);
    auto info = gw::ptx::describe(*source_, s.name);
    if (!info) fail(info.error(), where);
    std::vector<uint8_t> params = s.params.bytes;
    if (params.size() != info->param_bytes)
      throw Failure{gwspec::kError, where + ": kernel takes " + std::to_string(info->param_bytes) + " bytes of parameters, got " + std::to_string(params.size())};
    for (const gwspec::Pointer& p : s.params.pointers) {
      char* a = address(p.buffer, size_t(p.offset));
      std::memcpy(&params[p.at], &a, sizeof a);
    }
    Memory packed = allocate(params.size());
    if (!params.empty()) std::memcpy(packed.get(), params.data(), params.size());

    gw::GwLaunch l;
    l.params = packed.get();
    for (int d = 0; d < 3; ++d) {
      l.grid[d] = s.grid[d], l.block[d] = s.block[d];
      l.nblocks *= s.grid[d], l.threads_per_block *= s.block[d];
    }
    l.dynamic_shared = (info->static_shared + 15) & ~15u;
    l.shared_bytes = s.dynamic_shared ? l.dynamic_shared + s.dynamic_shared : info->static_shared;
    if (lower_) run_lowered(s.name, l, where);
    else interpret(s.name, *info, l, where);
  }

  void interpret(const std::string& kernel, const gw::KernelInfo& info, const gw::GwLaunch& l, const std::string& where) {
    Memory shared = allocate(l.shared_bytes);
    gw::WorkerCtx worker;
    worker.shared = shared.get();
    worker.shared_cap = l.shared_bytes;
    auto resolve = [this](std::string_view name) -> void* {
      auto it = variables_.find(name);
      return it == variables_.end() ? nullptr : it->second.memory.get();
    };
    gwt::FloatMode mode(info.mxcsr(0));
    auto steps = gw::interp::run_blocks(*source_, kernel, resolve, l, worker, 0, l.nblocks);
    if (!steps) fail(steps.error(), where);
  }

  void run_lowered(const std::string& kernel, const gw::GwLaunch& l, const std::string& where) {
    auto& machine = compiled_[kernel].second;
    if (!machine) {
      auto context = std::make_unique<llvm::LLVMContext>();
      auto lowered = gw::ptx::lower(*source_, kernel, *context);
      if (!lowered) fail(lowered.error(), where);
      gwt::IrMachine::Symbols symbols = {{"gw_rt_vprintf", address_of(gw::gw_rt_vprintf)}, {"gw_rt_malloc", address_of(gw::gw_rt_malloc)}, {"gw_rt_free", address_of(gw::gw_rt_free)}};
      for (const auto& [name, v] : variables_) symbols[name] = v.memory.get();
      machine = std::make_unique<gwt::IrMachine>(std::move(*lowered), std::move(context), symbols);
    }
    std::string error = machine->run(l);
    if (!error.empty()) throw Failure{gwspec::kFault, where + ": " + error};
  }

  void step(const Step& s) {
    switch (s.kind) {
      case Step::Kind::Allocate: {
        const gwspec::Buffer& b = spec_.buffers[size_t(s.buffer)];
        buffers_[size_t(s.buffer)] = allocate(b.bytes);
        b.fill(reinterpret_cast<uint8_t*>(buffers_[size_t(s.buffer)].get()));
        break;
      }
      case Step::Kind::Launch:
      case Step::Kind::Range: launch(s); break;
      case Step::Kind::Copy: std::memcpy(address(s.buffer, s.offset), address(s.source, s.source_offset), s.bytes); break;
      case Step::Kind::Free: buffers_[size_t(s.buffer)].reset(); break;
      case Step::Kind::SetGlobal: {
        const Variable& v = variable(s.name);
        if (s.offset + s.data.size() > v.bytes) throw Failure{gwspec::kError, "write outside module variable '" + s.name + "'"};
        std::memcpy(v.memory.get() + s.offset, s.data.data(), s.data.size());
        if (s.source >= 0) {
          char* a = address(s.source, s.source_offset);
          std::memcpy(v.memory.get() + s.offset, &a, sizeof a);
        }
        break;
      }
      case Step::Kind::HostWrite: std::memcpy(address(s.buffer, s.offset), s.data.data(), s.data.size()); break;
      case Step::Kind::Sync:
      case Step::Kind::BeginThread:
      case Step::Kind::Join: break;
    }
  }
};

int run_one(const gwspec::BatchItem& item, bool lower, std::string* message) {
  try {
    gwspec::Spec spec = gwspec::parse(gwspec::read_file(item.spec));
    std::vector<uint8_t> dump = Program(gwspec::read_file(item.ptx), spec, lower).run();
    std::ofstream out(item.dump, std::ios::binary);
    out.write(reinterpret_cast<const char*>(dump.data()), std::streamsize(dump.size()));
    if (!out) throw Failure{gwspec::kError, "cannot write '" + item.dump + "'"};
    return gwspec::kOk;
  } catch (const Failure& f) {
    *message = f.message;
    return f.code;
  } catch (const gwspec::SpecError& e) {
    *message = e.what();
    return gwspec::kError;
  }
}

}  // namespace

int main(int argc, char** argv) {
  std::vector<std::string> words(argv + 1, argv + argc);
  const bool interp = !words.empty() && words[0] == "--interp", lower = !words.empty() && words[0] == "--lower";
  if (interp || lower) words.erase(words.begin());
  if (!(interp || lower) || !(words.size() == 3 || (words.size() == 2 && words[0] == "--batch"))) {
    std::fprintf(stderr, "usage: ptx_leg --interp|--lower PTX SPEC DUMP\n       ptx_leg --interp|--lower --batch LIST\n");
    return gwspec::kUsage;
  }
  std::string message;
  if (words[0] != "--batch") {
    int code = run_one({words[0], words[1], words[2], ""}, lower, &message);
    if (code) std::fprintf(stderr, "ptx_leg: %s\n", message.c_str());
    return code;
  }
  const int status = dup(STDOUT_FILENO);  // while a program runs, standard output is its own
  size_t index = 0;
  for (const gwspec::BatchItem& item : gwspec::read_batch(words[1])) {
    int output = open(item.output.empty() ? "/dev/null" : item.output.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    dup2(output, STDOUT_FILENO);
    close(output);
    message.clear();
    int code = run_one(item, lower, &message);
    std::fflush(stdout);
    for (char& c : message)
      if (c == '\n') c = ' ';
    dprintf(status, "%zu %d %s\n", index++, code, message.c_str());
  }
  return 0;
}
