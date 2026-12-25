// The launches of a workload on ghostwarp, through its public C API.
#include <cstring>
#include <fstream>
#include <sstream>
#include <stdexcept>

#include "backend.h"
#include "ghostwarp/ghostwarp.h"

namespace bench {

namespace {

void check(gwResult r, const char* what) {
  if (r == GW_OK) return;
  char detail[512] = "";
  gwGetLastErrorDetail(detail, sizeof detail);
  std::string message = std::string(what) + ": " + gwErrorName(r) + " " + detail;
  if (r == GW_ERROR_NOT_IMPLEMENTED) throw NotAvailable(message);
  throw std::runtime_error(message);
}

class Engine final : public Backend {
 public:
  explicit Engine(const Workload& w) : workload_(w) {
    std::stringstream text;
    text << std::ifstream(BENCH_PTX).rdbuf();
    const std::string ptx = text.str();
    if (ptx.empty()) throw std::runtime_error("cannot read " BENCH_PTX);
    check(gwEnableReports(1), "gwEnableReports");
    check(gwModuleLoadData(&module_, ptx.data(), ptx.size(), nullptr), "gwModuleLoadData");
    for (const Launch& l : w.launches) {
      gwFunction f = nullptr;
      check(gwModuleGetFunction(&f, module_, l.kernel.c_str()), "gwModuleGetFunction");
      functions_.push_back(f);
    }
  }
  ~Engine() override {
    if (module_) gwModuleUnload(module_);
  }

  void run() override {
    for (size_t i = 0; i < functions_.size(); ++i) {
      const Launch& l = workload_.launches[i];
      check(gwLaunch(functions_[i], {l.grid[0], l.grid[1], l.grid[2]}, {l.block[0], l.block[1], l.block[2]}, 0, l.arguments.bytes.data(), l.arguments.bytes.size(), nullptr), "gwLaunch");
    }
    check(gwDeviceSync(), "gwDeviceSync");
  }

  // Whatever the engine remembers about the contents of the buffers is void after this.
  void give_to_host() override {
    for (const Buffer& b : workload_.buffers) check(gwHostAccess(b.data.get(), b.bytes, GW_READ_WRITE), "gwHostAccess");
  }

  void settle() override {
    check(gwQuiesce(), "gwQuiesce");
    check(gwCounterResetAll(), "gwCounterResetAll");
  }

  void describe(Json* json) override {
    gwLaunchReport r{};
    r.struct_size = sizeof r;
    check(gwGetLaunchReport(nullptr, &r), "gwGetLaunchReport");
    std::string passes;
    for (uint32_t bit = 0; bit < 32; ++bit)
      if (r.passes >> bit & 1) passes += (passes.empty() ? "" : ",") + std::string(gwPassName(bit) ? gwPassName(bit) : "?");
    uint64_t skipped = 0;
    gwCounterGet("threads.skipped", &skipped);
    json->text("backend", std::string(r.backend, strnlen(r.backend, sizeof r.backend))).text("passes", passes).number("lanes", r.lanes).number("slots", r.slots);
    json->number("contract", r.used_contract).number("contract_allowed", gwGetContract()).number("denormals", r.flags & GW_REPORT_DENORMALS ? 1 : 0);
    // Every figure is one of the two: all threads have run, or some results came without their arithmetic.
    json->text("label", skipped > 0 || r.threads_skipped > 0 ? "SKIPPED" : "THROUGHPUT").number("threads_skipped", double(skipped));
  }

 private:
  const Workload& workload_;
  gwModule module_ = nullptr;
  std::vector<gwFunction> functions_;
};

}  // namespace

const char* const Backend::kName = "gw";

std::unique_ptr<Backend> Backend::make(const Workload& w) { return std::make_unique<Engine>(w); }

std::shared_ptr<void> Backend::allocate(size_t bytes) {
  void* p = nullptr;
  check(gwMemAlloc(&p, bytes, GW_MEM_DEVICE), "gwMemAlloc");
  check(gwHostAccess(p, bytes, GW_READ_WRITE), "gwHostAccess");
  return {p, [](void* q) { gwMemFree(q); }};
}

}  // namespace bench
