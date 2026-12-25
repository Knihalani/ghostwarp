// gwref: runs a launch specification on the reference interpreter. See spec.h for the specification and the exit codes.
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>

#include "planted_bugs.h"
#include "runner.h"

namespace gwref {
int selftest();

#ifdef GWREF_PLANTED_BUGS
Bug active_bug() {
  static const Bug bug = [] {
    const char* name = std::getenv("GWREF_BUG");
#define X(id, text, what) \
  if (name && !std::strcmp(name, text)) return Bug::id;
    GWREF_BUGS(X)
#undef X
    return Bug::None;
  }();
  return bug;
}
#endif
}  // namespace gwref

namespace {

constexpr const char* kUsage = R"(usage: gwref PTX SPEC DUMP [options]       run a specification and write all buffers to DUMP
       gwref --batch LIST [options]        run every line "PTX SPEC DUMP [OUTPUT]" of LIST; prints "INDEX EXITCODE MESSAGE" for each
       gwref --selftest
       gwref --list-bugs                   planted bugs (build gwref_bugged only)
options:
  --races              report data races, exit code 3
  --order fwd|rev|rand order of blocks and threads
  --seed N             for --order rand
  --quantum N          instructions per turn of a thread
  --resident N         blocks that run at the same time
  --garbage HEX        what registers and memory hold that were never written
  --ftz                every f32 operation flushes subnormals, except in kernels that use f64 (the engine's GW_CONTRACT=ftz)
  --max-steps N        give up after N instructions per launch
  --ops FILE           write how often each instruction was executed
  --stats              print counters and speed to stderr
)";

struct CommandLine {
  std::vector<std::string> files;
  std::string batch, ops;
  gwref::Options options;
  bool stats = false;
};

void write_file(const std::string& path, const void* data, size_t bytes) {
  std::ofstream out(path, std::ios::binary);
  out.write(static_cast<const char*>(data), std::streamsize(bytes));
  if (!out) throw gwspec::SpecError("cannot write '" + path + "'");
}

// Returns an exit code; *message explains anything but kOk.
int run_one(const CommandLine& c, const gwspec::BatchItem& item, std::string* message) {
  try {
    gwref::Module module = gwref::Module::parse(gwspec::read_file(item.ptx));
    gwspec::Spec spec = gwspec::parse(gwspec::read_file(item.spec));
    auto start = std::chrono::steady_clock::now();
    gwref::RunResult r = gwref::run_spec(module, spec, c.options);
    double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    write_file(item.dump, r.dump.data(), r.dump.size());
    if (item.output.empty()) std::fwrite(r.printed.data(), 1, r.printed.size(), stdout);
    else write_file(item.output, r.printed.data(), r.printed.size());
    if (!c.ops.empty()) {
      std::ofstream out(c.ops, std::ios::app);
      for (auto& [name, count] : r.stats.opcodes) out << name << ' ' << count << '\n';
    }
    if (c.stats)
      std::fprintf(stderr, "gwref: %llu threads, %llu instructions, %llu barriers, %llu atomics, %llu same-value writes, %.3f s, %.1f M instructions/s\n",
                   (unsigned long long)r.stats.threads, (unsigned long long)r.stats.steps, (unsigned long long)r.stats.barriers,
                   (unsigned long long)r.stats.atomics, (unsigned long long)r.stats.same_value_writes, seconds, double(r.stats.steps) / seconds / 1e6);
    if (r.stats.races.empty()) return gwspec::kOk;
    *message = std::to_string(r.stats.race_count) + " racing accesses; " + r.stats.races[0];
    return gwspec::kRace;
  } catch (const gwref::Fault& e) {
    *message = e.what();
    return gwspec::kFault;
  } catch (const std::exception& e) {
    *message = e.what();
    return gwspec::kError;
  }
}

bool parse_command_line(int argc, char** argv, CommandLine* c) {
  using Order = gwref::Options::Order;
  for (int i = 1; i < argc; ++i) {
    std::string a = argv[i];
    auto value = [&]() -> std::string { return i + 1 < argc ? argv[++i] : ""; };
    auto number = [&] { return std::strtoull(value().c_str(), nullptr, 0); };
    if (a == "--races") c->options.detect_races = true;
    else if (a == "--stats") c->stats = true;
    else if (a == "--seed") c->options.seed = number();
    else if (a == "--quantum") c->options.quantum = unsigned(std::max(1ull, number()));
    else if (a == "--resident") c->options.resident_blocks = unsigned(number());
    else if (a == "--max-steps") c->options.max_steps = number();
    else if (a == "--garbage") c->options.garbage = number();
    else if (a == "--ftz") c->options.flush_all = true;
    else if (a == "--ops") c->ops = value();
    else if (a == "--batch") c->batch = value();
    else if (a == "--order") {
      std::string o = value();
      if (o != "fwd" && o != "rev" && o != "rand") return false;
      c->options.order = o == "rev" ? Order::Reverse : o == "rand" ? Order::Random : Order::Forward;
    } else if (a.starts_with("--")) return false;
    else c->files.push_back(a);
  }
  return c->batch.empty() ? c->files.size() == 3 : c->files.empty();
}

}  // namespace

int main(int argc, char** argv) {
  if (argc == 2 && !std::strcmp(argv[1], "--selftest")) return gwref::selftest();
#ifdef GWREF_PLANTED_BUGS
  if (argc == 2 && !std::strcmp(argv[1], "--list-bugs")) {
#define X(id, name, what) std::printf("%s\t%s\n", name, what);
    GWREF_BUGS(X)
#undef X
    return 0;
  }
#endif
  CommandLine c;
  if (!parse_command_line(argc, argv, &c)) {
    std::fputs(kUsage, stderr);
    return gwspec::kUsage;
  }
  std::string message;
  if (c.batch.empty()) {
    int code = run_one(c, {c.files[0], c.files[1], c.files[2], ""}, &message);
    if (code) std::fprintf(stderr, "gwref: %s\n", message.c_str());
    return code;
  }
  try {
    size_t index = 0;
    for (const gwspec::BatchItem& item : gwspec::read_batch(c.batch)) {
      message.clear();
      int code = run_one(c, item, &message);
      std::printf("%zu %d %s\n", index++, code, message.c_str());
      std::fflush(stdout);
    }
  } catch (const std::exception& e) {
    std::fprintf(stderr, "gwref: %s\n", e.what());
    return gwspec::kError;
  }
  return 0;
}
