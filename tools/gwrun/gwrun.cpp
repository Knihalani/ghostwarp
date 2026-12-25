// gwrun: runs a launch specification on the engine, through the public C API only, and dumps all buffers.
//
// The specification language, the dump and the exit codes are those of the reference interpreter: see tests/oracle/spec.h. How the engine executes the
// program is chosen by its environment variables (docs/ARCHITECTURE.md section 13); the options here change how the program uses the API.
#include <fcntl.h>
#include <unistd.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <memory>
#include <thread>

#include "ghostwarp/ghostwarp.h"
#include "oracle/spec.h"

namespace {

using gwspec::Place;
using gwspec::Step;

constexpr const char* kUsage = R"(usage: gwrun PTX SPEC DUMP [options]     run a specification and write all buffers to DUMP
       gwrun --batch LIST [options]      run every line "PTX SPEC DUMP [OUTPUT]" of LIST in this process; prints "INDEX EXITCODE MESSAGE" for each
options:
  --repeat N      run it N times in one process, so that background compiles and specialisations take effect. DUMP.K is written if run K gave other bytes
  --sync          wait after every item
  --launch-args   pass parameters as an array of pointers (gwLaunchArgs) instead of packed
  --pad BYTES     start every buffer BYTES after the start of its allocation, and check that the bytes around it are not written
  --counters      print at the end which counters of the engine moved: shows whether passes had anything to do
  --report        print a launch report per launch and fail if a relaxation was used that GW_CONTRACT does not allow
)";

// Skeleton stubs return GW_ERROR_NOT_IMPLEMENTED; tests treat this code as "skipped".
constexpr int kSkipped = 77;
constexpr uint8_t kCanary = 0xC3;

struct Failure {
  int code;
  std::string message;
};

struct Settings {
  int repeat = 1;
  bool sync_each = false, launch_args = false, report = false, counters = false;
  size_t pad = 0;
};

int exit_code(gwResult r) {
  switch (r) {
    case GW_ERROR_NOT_IMPLEMENTED: return kSkipped;
    case GW_ERROR_ILLEGAL_ADDRESS: case GW_ERROR_ASSERT: case GW_ERROR_LAUNCH_FAILURE: return gwspec::kFault;
    default: return gwspec::kError;
  }
}

void check(gwResult r, const std::string& what) {
  if (r == GW_OK) return;
  char detail[1024] = "";
  gwGetLastErrorDetail(detail, sizeof detail);
  std::string message = what + ": " + gwErrorName(r);
  if (detail[0]) message += std::string(": ") + detail;
  throw Failure{exit_code(r), message};
}

// Where a buffer lives. `data` is what kernels get; the allocation may start earlier and end later, see --pad.
struct Memory {
  uint8_t* base = nullptr;
  uint8_t* data = nullptr;
};

class Program {
 public:
  Program(const std::string& ptx, const gwspec::Spec& spec, const Settings& settings) : spec_(spec), settings_(settings) {
    check(gwModuleLoadData(&module_, ptx.data(), ptx.size(), nullptr), "load module");
  }
  ~Program() {
    release();
    if (module_) gwModuleUnload(module_);
  }
  Program(const Program&) = delete;

  std::vector<uint8_t> run() {
    release();
    memory_.assign(spec_.buffers.size(), {});
    if (settings_.repeat > 1) reset_globals();
    for (size_t i = 0; i < spec_.steps.size(); ++i) {
      if (spec_.steps[i].kind == Step::Kind::BeginThread) i = run_threads(i);
      else step(spec_.steps[i], nullptr);
    }
    return dump();
  }

 private:
  const gwspec::Spec& spec_;
  const Settings& settings_;
  gwModule module_ = nullptr;
  std::vector<Memory> memory_;
  std::map<std::string, std::vector<uint8_t>> initial_globals_;

  static std::string at(const Step& s) { return "specification line " + std::to_string(s.line); }

  // ---- memory ----
  static uint32_t flags_of(Place p) { return p == Place::Host ? GW_MEM_HOST : p == Place::Managed ? GW_MEM_MANAGED : GW_MEM_DEVICE; }
  static bool is_foreign(Place p) { return p == Place::Malloc || p == Place::Registered; }

  void allocate(int index, const std::string& where) {
    const gwspec::Buffer& b = spec_.buffers[size_t(index)];
    const size_t pad = settings_.pad, total = b.bytes + 2 * pad;
    Memory m;
    if (is_foreign(b.place)) {
      m.base = static_cast<uint8_t*>(std::aligned_alloc(4096, (total + 4096) / 4096 * 4096));
      if (!m.base) throw Failure{gwspec::kError, where + ": out of memory"};
    } else {
      check(gwMemAlloc(reinterpret_cast<void**>(&m.base), total, flags_of(b.place)), where + ": gwMemAlloc");
    }
    m.data = m.base + pad;
    std::vector<uint8_t> contents(total, kCanary);
    b.fill(contents.data() + pad);
    memory_[size_t(index)] = m;
    if (!total) return;
    if (b.place == Place::Device) check(gwMemcpyFromHost(m.base, contents.data(), total, nullptr), where + ": gwMemcpyFromHost");
    else std::memcpy(m.base, contents.data(), total);
    if (b.place == Place::Registered) check(gwMemRegister(m.base, total), where + ": gwMemRegister");
  }

  std::vector<uint8_t> read_back(int index) {
    const gwspec::Buffer& b = spec_.buffers[size_t(index)];
    const Memory& m = memory_[size_t(index)];
    const size_t pad = settings_.pad;
    std::vector<uint8_t> all(b.bytes + 2 * pad);
    if (!all.empty()) {
      if (b.place == Place::Device) check(gwMemcpy(all.data(), m.base, all.size(), GW_STREAM_BLOCKING), "read buffer '" + b.name + "'");
      else std::memcpy(all.data(), m.base, all.size());
    }
    for (size_t i = 0; i < pad; ++i)
      if (all[i] != kCanary || all[pad + b.bytes + i] != kCanary)
        throw Failure{gwspec::kWrongReport, "bytes next to buffer '" + b.name + "' were overwritten"};
    return {all.begin() + long(pad), all.end() - long(pad)};
  }

  void free_buffer(int index) {
    Memory& m = memory_[size_t(index)];
    if (!m.base) return;
    Place place = spec_.buffers[size_t(index)].place;
    if (is_foreign(place)) {
      check(place == Place::Registered ? gwMemUnregister(m.base) : gwDeviceSync(), "release host memory");
      std::free(m.base);
    } else {
      check(gwMemFree(m.base), "gwMemFree");
    }
    m = {};
  }

  void release() {
    for (size_t i = 0; i < memory_.size(); ++i) {
      try {
        free_buffer(int(i));
      } catch (const Failure&) {  // reported when it mattered
      }
    }
    memory_.clear();
  }

  uint8_t* address(int index, size_t offset, const std::string& where) const {
    const Memory& m = memory_[size_t(index)];
    if (!m.data && spec_.buffers[size_t(index)].bytes) throw Failure{gwspec::kError, where + ": the buffer is not allocated yet"};
    return m.data + offset;
  }

  // ---- module variables ----
  uint8_t* global(const std::string& name, size_t offset, size_t bytes, const std::string& where, size_t* size = nullptr) {
    void* p = nullptr;
    size_t have = 0;
    check(gwModuleGetGlobal(&p, &have, module_, name.c_str()), where + ": variable '" + name + "'");
    if (offset + bytes > have) throw Failure{gwspec::kError, where + ": write outside module variable '" + name + "'"};
    if (size) *size = have;
    return static_cast<uint8_t*>(p) + offset;
  }

  // Every repetition starts with the values that the image gives the variables.
  void reset_globals() {
    for (const Step& s : spec_.steps)
      if (s.kind == Step::Kind::SetGlobal) reset_global(s.name);
    for (const std::string& name : spec_.dumped_globals) reset_global(name);
  }
  void reset_global(const std::string& name) {
    size_t bytes = 0;
    uint8_t* p = global(name, 0, 0, "reset", &bytes);
    std::vector<uint8_t>& saved = initial_globals_[name];
    if (saved.empty()) {
      saved.resize(bytes);
      check(gwMemcpy(saved.data(), p, bytes, GW_STREAM_BLOCKING), "read variable '" + name + "'");
    } else {
      check(gwMemcpyFromHost(p, saved.data(), bytes, nullptr), "write variable '" + name + "'");
    }
  }

  // ---- steps ----
  void launch(const Step& s, gwStream stream) {
    std::vector<uint8_t> params = s.params.bytes;
    for (const gwspec::Pointer& p : s.params.pointers) {
      uint8_t* a = address(p.buffer, size_t(p.offset), at(s));
      std::memcpy(&params[p.at], &a, sizeof a);
    }
    gwFunction f = nullptr;
    check(gwModuleGetFunction(&f, module_, s.name.c_str()), at(s) + ": kernel '" + s.name + "'");
    gwDim3 grid{s.grid[0], s.grid[1], s.grid[2]}, block{s.block[0], s.block[1], s.block[2]};
    auto start = std::chrono::steady_clock::now();
    if (s.kind == Step::Kind::Range) {
      check(gwLaunchRange(f, grid, params.data(), params.size(), stream), at(s) + ": gwLaunchRange");
    } else if (settings_.launch_args) {
      std::vector<void*> args;
      for (size_t offset : s.params.starts) args.push_back(&params[offset]);
      check(gwLaunchArgs(f, grid, block, s.dynamic_shared, args.data(), stream), at(s) + ": gwLaunchArgs");
    } else {
      check(gwLaunch(f, grid, block, s.dynamic_shared, params.data(), params.size(), stream), at(s) + ": gwLaunch");
    }
    if (settings_.report) report(s, stream, start);
  }

  static void report(const Step& s, gwStream stream, std::chrono::steady_clock::time_point start) {
    check(gwStreamSync(stream), at(s));
    double us = std::chrono::duration<double, std::micro>(std::chrono::steady_clock::now() - start).count();
    gwLaunchReport r{};
    r.struct_size = sizeof r;
    check(gwGetLaunchReport(stream, &r), at(s) + ": gwGetLaunchReport");
    std::string passes;
    for (uint32_t bit = 0; bit < 32; ++bit)
      if (r.passes >> bit & 1) passes += std::string(passes.empty() ? "" : ",") + (gwPassName(bit) ? gwPassName(bit) : "?");
    std::fprintf(stderr, "report line=%d kernel=%s backend=%.16s lanes=%u slots=%u contract=%#x passes=%s threads=%llu skipped=%llu exec_us=%.1f wall_us=%.1f%s\n",
                 s.line, s.name.c_str(), r.backend, r.lanes, r.slots, r.used_contract, passes.empty() ? "-" : passes.c_str(), (unsigned long long)r.threads,
                 (unsigned long long)r.threads_skipped, double(r.exec_ns) / 1e3, us, r.flags & GW_REPORT_DENORMALS ? " denormals" : "");
    if (r.used_contract & ~gwGetContract())
      throw Failure{gwspec::kWrongReport, at(s) + ": the engine used contract bits " + std::to_string(r.used_contract) + ", allowed are " + std::to_string(gwGetContract())};
  }

  void host_write(const Step& s) {
    uint8_t* to = address(s.buffer, s.offset, at(s));
    if (spec_.buffers[size_t(s.buffer)].place == Place::Device) check(gwHostAccess(to, s.data.size(), GW_READ_WRITE), at(s) + ": gwHostAccess");
    else check(gwDeviceSync(), at(s) + ": gwDeviceSync");
    std::memcpy(to, s.data.data(), s.data.size());
  }

  void step(const Step& s, gwStream stream) {
    switch (s.kind) {
      case Step::Kind::Allocate: allocate(s.buffer, at(s)); break;
      case Step::Kind::Launch:
      case Step::Kind::Range: launch(s, stream); break;
      case Step::Kind::Copy:
        check(gwMemcpy(address(s.buffer, s.offset, at(s)), address(s.source, s.source_offset, at(s)), s.bytes, stream), at(s) + ": gwMemcpy");
        break;
      case Step::Kind::Free:
        if (settings_.pad) {  // the last chance to look at its surroundings
          check(gwDeviceSync(), at(s) + ": gwDeviceSync");
          read_back(s.buffer);
        }
        free_buffer(s.buffer);
        break;
      case Step::Kind::SetGlobal: {
        std::vector<uint8_t> data = s.data;
        if (s.source >= 0) {
          uint8_t* a = address(s.source, s.source_offset, at(s));
          std::memcpy(data.data(), &a, sizeof a);
        }
        check(gwMemcpyFromHost(global(s.name, s.offset, data.size(), at(s)), data.data(), data.size(), stream), at(s) + ": write variable");
        break;
      }
      case Step::Kind::HostWrite: host_write(s); break;
      case Step::Kind::Sync: check(gwDeviceSync(), at(s) + ": gwDeviceSync"); break;
      case Step::Kind::BeginThread:
      case Step::Kind::Join: break;
    }
    if (settings_.sync_each) check(gwDeviceSync(), at(s) + ": gwDeviceSync");
  }

  // Runs everything between the first `thread` and `join`; returns the index of the `join`. Every host thread has a stream of its own.
  size_t run_threads(size_t first) {
    std::map<int, std::vector<const Step*>> work;
    size_t i = first;
    for (int current = 0; spec_.steps[i].kind != Step::Kind::Join; ++i) {
      if (spec_.steps[i].kind == Step::Kind::BeginThread) current = spec_.steps[i].thread;
      else work[current].push_back(&spec_.steps[i]);
    }
    std::vector<std::thread> threads;
    std::vector<Failure> failures(work.size(), Failure{0, ""});
    size_t k = 0;
    for (auto& [id, steps] : work) {
      threads.emplace_back([this, &list = steps, &failure = failures[k++]] {
        gwStream stream = nullptr;
        try {
          check(gwStreamCreate(&stream), "gwStreamCreate");
          for (const Step* s : list) step(*s, stream);
        } catch (const Failure& f) {
          failure = f;
        }
        if (stream) gwStreamDestroy(stream);
      });
    }
    for (std::thread& t : threads) t.join();
    for (const Failure& f : failures)
      if (f.code) throw f;
    return i;
  }

  std::vector<uint8_t> dump() {
    check(gwDeviceSync(), "wait for the program");
    std::vector<uint8_t> out;
    for (size_t i = 0; i < memory_.size(); ++i) {
      if (!memory_[i].base) continue;
      std::vector<uint8_t> v = read_back(int(i));
      out.insert(out.end(), v.begin(), v.end());
    }
    for (const std::string& name : spec_.dumped_globals) {
      size_t bytes = 0;
      uint8_t* p = global(name, 0, 0, "dump", &bytes);
      out.resize(out.size() + bytes);
      check(gwMemcpy(out.data() + out.size() - bytes, p, bytes, GW_STREAM_BLOCKING), "read variable '" + name + "'");
    }
    return out;
  }
};

void write_file(const std::string& path, const std::vector<uint8_t>& data) {
  std::ofstream out(path, std::ios::binary);
  out.write(reinterpret_cast<const char*>(data.data()), std::streamsize(data.size()));
  if (!out) throw Failure{gwspec::kError, "cannot write '" + path + "'"};
}

int run_one(const gwspec::BatchItem& item, const Settings& settings, std::string* message) {
  int code = 0;
  try {
    std::string ptx = gwspec::read_file(item.ptx);
    gwspec::Spec spec = gwspec::parse(gwspec::read_file(item.spec));
    if (settings.report) check(gwEnableReports(1), "gwEnableReports");
    Program program(ptx, spec, settings);
    std::vector<uint8_t> first;
    for (int k = 0; k < settings.repeat; ++k) {
      std::vector<uint8_t> dump = program.run();
      std::string path = k ? item.dump + "." + std::to_string(k) : item.dump;
      if (k) std::remove(path.c_str());
      if (!k || dump != first) write_file(path, dump);
      if (!k) first = std::move(dump);
      if (k + 1 < settings.repeat) check(gwQuiesce(), "gwQuiesce");
    }
  } catch (const Failure& f) {
    code = f.code;
    *message = f.message;
  } catch (const gwspec::SpecError& e) {
    code = gwspec::kError;
    *message = e.what();
  }
  if (code) gwResetErrors();
  std::fflush(stdout);
  return code;
}

int run_batch(const std::string& list, const Settings& settings) {
  // Programs may print: keep their output apart from ours.
  int status = dup(STDOUT_FILENO);
  size_t index = 0;
  for (const gwspec::BatchItem& item : gwspec::read_batch(list)) {
    int output = open(item.output.empty() ? "/dev/null" : item.output.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (output < 0) throw gwspec::SpecError("cannot write '" + item.output + "'");
    dup2(output, STDOUT_FILENO);
    close(output);
    std::string message;
    int code = run_one(item, settings, &message);
    for (char& c : message)
      if (c == '\n') c = ' ';
    dprintf(status, "%zu %d %s\n", index++, code, message.c_str());
  }
  return 0;
}

void print_counters() {
  for (const char* name : {"launches", "launches.inline", "launches.fused", "launches.elided", "fuse.joint_launches", "timetile.launches", "timetile.vector_launches"}) {
    uint64_t value = 0;
    if (gwCounterGet(name, &value) == GW_OK && value) std::fprintf(stderr, "counter %s %llu\n", name, (unsigned long long)value);
  }
}

}  // namespace

int main(int argc, char** argv) {
  Settings settings;
  std::vector<std::string> files;
  std::string batch;
  bool bad = argc == 1;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto value = [&]() -> const char* { return i + 1 < argc ? argv[++i] : ""; };
    if (a == "--batch") batch = value();
    else if (a == "--repeat") settings.repeat = std::max(1, std::atoi(value()));
    else if (a == "--pad") settings.pad = std::strtoull(value(), nullptr, 0);
    else if (a == "--sync") settings.sync_each = true;
    else if (a == "--launch-args") settings.launch_args = true;
    else if (a == "--report") settings.report = true;
    else if (a == "--counters") settings.counters = true;
    else if (a.starts_with("--")) bad = true;
    else files.push_back(a);
  }
  if (bad || (batch.empty() ? files.size() != 3 : !files.empty())) {
    std::fputs(kUsage, stderr);
    return gwspec::kUsage;
  }
  try {
    if (!batch.empty()) {
      const int code = run_batch(batch, settings);
      if (settings.counters) print_counters();
      return code;
    }
  } catch (const gwspec::SpecError& e) {
    std::fprintf(stderr, "gwrun: %s\n", e.what());
    return gwspec::kError;
  }
  std::string message;
  int code = run_one({files[0], files[1], files[2], ""}, settings, &message);
  if (code) std::fprintf(stderr, "gwrun: %s\n", message.c_str());
  if (settings.counters) print_counters();
  return code;
}
