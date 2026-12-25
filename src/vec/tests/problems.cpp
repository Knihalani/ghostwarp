// problems.cpp - see problems.h.
#include "problems.h"

#include <sys/mman.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <memory>
#include <sstream>

#include "mathlib/mathlib.h"

namespace gw::vec {
namespace {

struct Buffer {
  void* p;
  explicit Buffer(size_t bytes) {
    constexpr size_t kHuge = 2 << 20;
    bytes = (bytes + kHuge) & ~(kHuge - 1);
    p = std::aligned_alloc(kHuge, bytes);
    madvise(p, bytes, MADV_HUGEPAGE);
    std::memset(p, 0, bytes);
  }
  ~Buffer() { std::free(p); }
};

uint64_t bits(float f) { uint32_t u; std::memcpy(&u, &f, 4); return u; }
uint64_t bits(double d) { uint64_t u; std::memcpy(&u, &d, 8); return u; }

class WithMathLibrary final : public jit::Backend {
 public:
  explicit WithMathLibrary(const jit::Backend& inner) : inner_(inner) {}
  jit::BackendId id() const override { return inner_.id(); }
  std::vector<jit::Proposal> propose(const KernelInfo& info, const analysis::KernelSummary& summary, const GwLaunch& launch, std::span<const Range> globals, uint32_t entries,
                                     uint32_t contract) const override {
    return inner_.propose(info, summary, launch, globals, entries, contract);
  }
  Expected<jit::Emitted> emit(jit::BackendInput in, const jit::CompileSpec& spec) const override {
    auto e = inner_.emit(std::move(in), spec);
    const bool calls_library = e.ok() && std::ranges::any_of(*e->module, [](const llvm::Function& f) {
      return f.isDeclaration() && !f.isIntrinsic() && !f.getName().starts_with("gw_rt_");
    });
    if (!calls_library) return e;
    if (gwResult r = mathlib::link(*e->module, spec.isa); r != GW_OK) return Error{r, "math library: " + std::string(error_detail())};
    return e;
  }

 private:
  const jit::Backend& inner_;
};

}  // namespace

Expected<gwt::Compiled> compile_problem(const jit::Backend& backend, const std::string& text, const KernelInfo& info, const jit::CompileSpec& spec) {
  std::vector<gwt::Symbol> symbols = {{"gw_rt_trap", reinterpret_cast<const void*>(&gw_rt_trap)}, {"gw_rt_spin", reinterpret_cast<const void*>(&gw_rt_spin)}};
  for (const mathlib::Symbol& s : mathlib::symbols()) symbols.push_back({s.name, s.address});
  return gwt::compile(WithMathLibrary(backend), text, info, spec, symbols);
}

KernelInfo info_of(const Problem& p) {
  KernelInfo info;
  info.name = "k";
  uint32_t at = 0;
  for (char c : p.signature) {
    const uint32_t size = c == 'p' || c == 'd' ? 8 : 4;
    const ParamKind kind = c == 'p' ? ParamKind::Pointer : c == 'i' ? ParamKind::Int : ParamKind::Float;
    at = (at + size - 1) & ~(size - 1);
    info.params.push_back({at, size, size, kind});
    info.slots.push_back({Slot::Param, kind, uint8_t(size), uint16_t(info.params.size() - 1), at});
    at += size;
  }
  info.param_bytes = at;
  info.uses_barrier = info.uses_shared = p.shared != 0;
  info.static_shared = p.shared;
  info.uses_atomics = p.atomics;
  info.gid_only = p.gid_only;
  return info;
}

ProblemLaunch::ProblemLaunch(const Problem& p) {
  const KernelInfo info = info_of(p);
  for (size_t i = 0; i < p.args.size(); i++) std::memcpy(params + info.params[i].offset, &p.args[i], info.params[i].size);
  launch.params = params;
  launch.grid[0] = p.grid.x, launch.grid[1] = p.grid.y, launch.grid[2] = p.grid.z;
  launch.block[0] = p.block.x, launch.block[1] = p.block.y, launch.block[2] = p.block.z;
  launch.nblocks = uint64_t(p.grid.x) * p.grid.y * p.grid.z;
  launch.threads_per_block = p.block.x * p.block.y * p.block.z;
  launch.shared_bytes = launch.dynamic_shared = p.shared;
}

std::string kernel_text(const std::string& name) {
  std::ifstream file(std::string(GW_VEC_TEST_KERNELS "/bench_") + name + ".ll");
  std::stringstream text;
  text << file.rdbuf();
  return text.str();
}

namespace {

std::vector<std::unique_ptr<Buffer>> buffers;
template <class T> T* make(size_t n, std::function<double(size_t)> value = nullptr) {
  buffers.push_back(std::make_unique<Buffer>(n * sizeof(T)));
  T* p = static_cast<T*>(buffers.back()->p);
  if (value) for (size_t i = 0; i < n; i++) p[i] = T(value(i));
  return p;
}
template <class T> uint64_t arg(T* p) { return reinterpret_cast<uint64_t>(p); }
template <class T> std::function<double()> sum(const T* p, size_t n) {
  return [=] { double s = 0; for (size_t i = 0; i < n; i++) s += double(p[i]) * double(i % 1000 + 1); return s; };
}

}  // namespace

Problem problem(const std::string& name, int n) {
  auto wave = [](size_t i) { return double((i * 2654435761u >> 12) % 1000) * 0.001; };
  if (name == "matmul" || name == "matmul_tiled" || name == "matmul_linear") {
    if (!n) n = 512;
    const size_t s = size_t(n) * n;
    float *a = make<float>(s, wave), *b = make<float>(s, wave), *c = make<float>(s);
    const uint32_t blocks = uint32_t(n + 15) / 16;
    Problem p{"pppi", {arg(a), arg(b), arg(c), uint64_t(n)}, {blocks, blocks}, {16, 16}, 2.0 * n * n * n, "GFLOP/s"};
    p.checksum = sum(c, s);
    p.outputs = {{c, 4 * s}};
    if (name == "matmul_tiled") p.shared = 2048, p.gid_only = false;
    if (name == "matmul_linear") p.grid = {uint32_t((s + 255) / 256)}, p.block = {256};
    return p;
  }
  if (name == "nbody") {
    if (!n) n = 8192;
    float *pos = make<float>(4 * size_t(n), wave), *acc = make<float>(3 * size_t(n));
    Problem p{"ppi", {arg(pos), arg(acc), uint64_t(n)}, {uint32_t(n + 255) / 256}, {256}, double(n) * n, "Ginter/s"};
    p.checksum = sum(acc, 3 * size_t(n));
    p.outputs = {{acc, 12 * size_t(n)}};
    return p;
  }
  if (name == "mandelbrot") {
    if (!n) n = 1024;
    auto* img = make<unsigned char>(size_t(n) * n);
    Problem p{"piifffi", {arg(img), uint64_t(n), uint64_t(n), bits(-2.0f), bits(-1.25f), bits(2.5f / float(n)), 256}, {uint32_t(n + 15) / 16, uint32_t(n + 15) / 16}, {16, 16},
              double(n) * n, "Gpix/s"};
    p.checksum = sum(img, size_t(n) * n);
    p.outputs = {{img, size_t(n) * n}};
    return p;
  }
  if (name == "jacobi") {
    if (!n) n = 2048;
    const size_t s = size_t(n) * n;
    float *a = make<float>(s, wave), *b = make<float>(s);
    Problem p{"ppii", {arg(a), arg(b), uint64_t(n), uint64_t(n)}, {uint32_t(n + 31) / 32, uint32_t(n + 7) / 8}, {32, 8}, double(s), "Gcell/s"};
    p.checksum = sum(b, s);
    p.outputs = {{b, s * sizeof *b}};
    return p;
  }
  if (name == "stencil") {
    if (!n) n = 192;
    const size_t s = size_t(n) * n * n;
    double *a = make<double>(s, wave), *b = make<double>(s);
    Problem p{"ppiiidd", {arg(a), arg(b), uint64_t(n), uint64_t(n), uint64_t(n), bits(0.4), bits(0.1)}, {uint32_t(n + 15) / 16, uint32_t(n + 15) / 16}, {16, 16}, double(s), "Gcell/s"};
    p.checksum = sum(b, s);
    p.outputs = {{b, s * sizeof *b}};
    return p;
  }
  if (name == "reduce") {
    if (!n) n = 1 << 22;
    float *in = make<float>(size_t(n), wave), *out = make<float>(4096);
    Problem p{"ppi", {arg(in), arg(out), uint64_t(n)}, {256}, {256}, double(n), "Gelem/s", 1024};
    p.gid_only = false;
    p.checksum = sum(out, 256);
    p.outputs = {{out, 1024}};
    return p;
  }
  if (name == "histogram") {
    if (!n) n = 1 << 22;
    auto* in = make<unsigned char>(size_t(n), [](size_t i) { return double((i * 2654435761u >> 13) & 255); });
    auto* bins = make<unsigned>(256);
    Problem p{"ppi", {arg(in), arg(bins), uint64_t(n)}, {uint32_t(n + 255) / 256}, {256}, double(n), "Gelem/s"};
    p.atomics = true;
    p.checksum = sum(bins, 256);
    p.outputs = {{bins, 1024}};
    return p;
  }
  std::fprintf(stderr, "unknown kernel %s\n", name.c_str());
  std::exit(1);
}

}  // namespace gw::vec
