// gemm_bf16.cpp - products of operands that are split into 1, 2 or 3 bf16 parts.
//
// One and two parts give the same bits on every machine: the kernels without AMX imitate the tile instruction. Three parts represent every fp32 number exactly
// and need AMX. The tile unit treats denormals as zeros and accumulates without a wider format, so blocks whose magnitudes would lose something by that are
// computed with fp32 multiply-adds from the sources instead (fits() below).
#include <atomic>
#include <cstring>

#include "dense/bf16.h"
#include "dense/panel_loop.h"

namespace gw::dense {
namespace {

int exponent(uint32_t bits) { return bits < 0x00800000 ? -127 : int(bits >> 23) - 127; }

Magnitudes summary(const uint32_t* lane_largest) {
  Magnitudes m;
  for (int l = 0; l < kLanes; l++) {
    m.largest = std::max(m.largest, lane_largest[l]);
    if (lane_largest[l]) m.weakest = std::min(m.weakest, lane_largest[l]);
  }
  return m;
}

// Steps per range. More of them make better use of a tile load, fewer let the panels of three parts fit into the caches.
constexpr int64_t kLongestRange = 512;
constexpr int64_t step_range(int parts) { return parts == 3 ? 256 : kLongestRange; }

uint32_t amx_configuration() {
  static const uint32_t id = [] {
    alignas(64) uint8_t config[64] = {1};                       // palette 1
    for (int tile = 0; tile < 8; tile++) { config[16 + 2 * tile] = 64; config[48 + tile] = 16; }
    return rt::amx_register_config(config);
  }();
  return id;
}

class Bf16Engine {
 public:
  using Element = float;
  using Note = Magnitudes;
  static constexpr int64_t kStage = 64;                         // steps of an operand that are brought into natural order at a time
  static constexpr size_t kBlockScratch = chain_block_scratch(kLongestRange);

  Bf16Engine(const Product& product, int parts) : p(product), parts_(parts), kernels_(bf16_kernels()) {
    const bool amx = isa() == Isa::Amx;
    kc = step_range(parts);
    nc = 4096;
    // The block of A takes up to 3/8 of L2 and has to fit into scratch memory.
    const int64_t budget = std::min<int64_t>(int64_t(cpu().l2) * 3 / 8, int64_t(rt::worker_ctx(0).scratch_cap) - (96 << 10) - int64_t(kBlockScratch));
    mc = std::clamp<int64_t>(budget / panel_bytes(kc) * kLanes, kLanes, 512);
    sums_apart = p.out.type != Dtype::F32 && p.K > kc;
    ns_per_product_ = double(parts == 3 ? 6 : 2 * parts - 1) / (amx ? 1000 : isa() >= Isa::Avx512Base ? 40 : 0.5);
    configuration_ = amx ? amx_configuration() : 0;
    if (p.pA) { packed_a = static_cast<const char*>(p.pA->data); notes_a = reinterpret_cast<const Note*>(p.pA->opaque[0]); }
    if (p.pB) { packed_b = static_cast<const char*>(p.pB->data); notes_b = reinterpret_cast<const Note*>(p.pB->opaque[0]); }
  }

  int64_t panel_bytes(int64_t k) const { return dense::panel_bytes(k, parts_); }
  double nanoseconds(int64_t m, int64_t n, int64_t k) const { return double(m) * double(n) * double(k) * ns_per_product_; }
  void enter() const { if (isa() == Isa::Amx) rt::amx_use_config(configuration_); }

  Note pack_a(int64_t i, int64_t lanes, int64_t k0, int64_t k, char* dst) const { return split(p.A, kernels_.split_a, i, lanes, k0, k, dst); }
  Note pack_b(int64_t j, int64_t lanes, int64_t k0, int64_t k, char* dst) const { return split(p.B.transposed(), kernels_.split_b, j, lanes, k0, k, dst); }

  void block(const char* a, const Note& note_a, const char* b, const Note& note_b, int64_t k0, int64_t k, int64_t i, int64_t j, int32_t m, int32_t n, const Ahead& ahead,
             void* scratch, float* out) {
    if (parts_ > 1 && !fits(note_a, note_b, k)) {
      chain_block(p, i, j, m, n, k0, k, scratch, out);
      fallback_blocks.fetch_add(1, std::memory_order_relaxed);
      return;
    }
    kernels_.block[parts_ - 1]({divide_up(k, kGroup), a, b, out, ahead.b, ahead.b_lines, ahead.c, ahead.c_row});
  }

  void deliver(float* block, int64_t i, int64_t j, int32_t m, int32_t n, bool first, bool last) const {
    const bool plain = p.out.natural() && p.out.type == Dtype::F32 && p.out.alpha == 1 && !(p.out.epilogue && last) && (!first || p.out.beta == 0 || p.out.beta == 1);
    if (!plain) return p.out.deliver(block, i, j, m, n, first ? float(p.out.beta) : 1.0f, last);
    chain_kernels().sum_block({static_cast<float*>(element(p.out.mat(), Dtype::F32, i, j)), p.out.mat().rs, block, m, n, !first || p.out.beta != 0});
  }

  const Product& p;
  int64_t kc, mc, nc;
  bool sums_apart;
  const char *packed_a = nullptr, *packed_b = nullptr;
  const Note *notes_a = nullptr, *notes_b = nullptr;
  std::atomic<uint32_t> fallback_blocks{0};

 private:
  // Nothing that matters is lost in the tile unit. Two parts: only infinities and NaNs matter, whose products with a part that is zero would be NaN.
  // Three parts are to be as good as fp32: every lane needs an element whose last part is a normal number, products may not vanish next to the product of
  // the lanes' largest elements, and no intermediate sum may overflow.
  bool fits(const Note& a, const Note& b, int64_t k) const {
    if (a.largest >= 0x7f800000 || b.largest >= 0x7f800000) return false;
    if (parts_ < 3 || a.largest == 0 || b.largest == 0) return true;
    const int log_steps = 64 - __builtin_clzll(uint64_t(k));
    return exponent(a.largest) + exponent(b.largest) + log_steps + 2 <= 126 && exponent(a.weakest) >= -100 && exponent(b.weakest) >= -100 &&
           exponent(a.weakest) + exponent(b.weakest) >= -92;
  }

  // Rows of lanes_view are the lanes. The packing kernel for A wants the steps of a lane side by side, the one for B the lanes of a step.
  Note split(const Operand& lanes_view, void (*kernel)(const SplitPanel&), int64_t lane, int64_t lanes, int64_t k0, int64_t k, char* dst) const {
    alignas(64) uint32_t lane_largest[kLanes] = {};
    const bool steps_adjacent = kernel == kernels_.split_a;
    const Mat& m = lanes_view.mat();
    if (lanes_view.type == Dtype::F32 && lanes_view.plain() && (steps_adjacent ? m.cs : m.rs) == 1) {
      kernel({static_cast<const float*>(element(m, Dtype::F32, lane, k0)), steps_adjacent ? m.rs : m.cs, lanes, k, parts_, dst, lane_largest});
      return summary(lane_largest);
    }
    alignas(64) float stage[kStage * kStage];
    const Operand steps_view = lanes_view.transposed();
    for (int64_t s = 0; s < k; s += kStage) {
      const int64_t steps = std::min(kStage, k - s);
      if (steps_adjacent) read_panel(steps_view, k0 + s, steps, lane, lanes, int32_t(kStage), stage);
      else read_panel(lanes_view, lane, lanes, k0 + s, steps, int32_t(kStage), stage);
      kernel({stage, kStage, lanes, steps, parts_, dst + panel_bytes(s), lane_largest});
    }
    return summary(lane_largest);
  }

  int parts_;
  const Bf16Kernels& kernels_;
  double ns_per_product_;
  uint32_t configuration_;
};

}  // namespace

const Bf16Kernels& bf16_kernels() { return isa() == Isa::Amx ? kBf16Amx : isa() >= Isa::Avx512Base ? kBf16Avx512 : kBf16Generic; }

size_t bf16_workspace(const Product& p, int parts) {
  Bf16Engine engine(p, parts);
  return PanelLoop<Bf16Engine>(engine, nullptr).workspace_bytes();
}

Status bf16_product(const Product& p, int parts, void* workspace, Report* report) {
  Bf16Engine engine(p, parts);
  const Status s = PanelLoop<Bf16Engine>(engine, workspace).run();
  if (report) {
    report->blocks = uint32_t(divide_up(p.M, kLanes) * divide_up(p.N, kLanes) * divide_up(p.K, engine.kc));
    report->fallback_blocks = engine.fallback_blocks;
  }
  return s;
}

// ---- packed operands --------------------------------------------------------------------------------------------------------
//
// [panel][all steps in the layout of bf16.h], then [panel][step range] magnitudes, then, for two and three parts, the operand as fp32, row-major, for the blocks
// that are computed without tiles.

namespace {
struct PackedLayout {
  int64_t lanes, steps, panels, ranges;
  size_t parts_bytes, notes_bytes, source_bytes;
  PackedLayout(bool is_a, int64_t rows, int64_t cols, int parts)
      : lanes(is_a ? rows : cols), steps(is_a ? cols : rows), panels(divide_up(lanes, kLanes)), ranges(divide_up(steps, step_range(parts))), parts_bytes(size_t(panels * panel_bytes(steps, parts))),
        notes_bytes(size_t(round_up(panels * ranges * int64_t(sizeof(Magnitudes)), 64))), source_bytes(parts > 1 ? size_t(rows * cols * 4) : 0) {}
  size_t bytes() const { return parts_bytes + notes_bytes + source_bytes + 256; }
};
}  // namespace

size_t bf16_packed_bytes(bool is_a, int64_t rows, int64_t cols, int parts) { return PackedLayout(is_a, rows, cols, parts).bytes(); }

Operand bf16_source(const PackedMatrix& m) { return {src(reinterpret_cast<const void*>(m.opaque[1]), m.cols, 1), Dtype::F32}; }

Status bf16_pack(PackedMatrix* out, const Operand& x, int parts) {
  struct Context {
    Bf16Engine engine; PackedLayout layout; PackedMatrix* out; const Operand& x;
    Magnitudes* notes; float* source;
  };
  Product p;
  p.A = p.B = x;
  p.out.type = Dtype::F32;
  Context c{Bf16Engine(p, parts), PackedLayout(out->is_a, out->rows, out->cols, parts), out, x, nullptr, nullptr};
  c.notes = reinterpret_cast<Magnitudes*>(static_cast<char*>(out->data) + c.layout.parts_bytes);
  if (parts > 1) c.source = reinterpret_cast<float*>(reinterpret_cast<char*>(c.notes) + c.layout.notes_bytes);
  out->opaque[0] = uintptr_t(c.notes);
  out->opaque[1] = uintptr_t(c.source);
  const int64_t work = c.layout.panels;
  if (work > kMaxChunks) return Status::UNSUPPORTED;                                // 1.9 million lanes
  const bool ok = run_chunks(work, double(c.layout.lanes) * double(c.layout.steps) * 0.4, [](void* ctx, uint32_t begin, uint32_t end, uint32_t) {
    Context& c = *static_cast<Context*>(ctx);
    const PackedLayout& l = c.layout;
    for (int64_t panel = begin; panel < end; panel++) {
      const int64_t lane = panel * kLanes, lanes = std::min(kLanes, l.lanes - lane);
      char* const dst = static_cast<char*>(c.out->data) + panel * c.engine.panel_bytes(l.steps);
      for (int64_t range = 0; range < l.ranges; range++) {
        const int64_t k0 = range * c.engine.kc, k = std::min(c.engine.kc, l.steps - k0);
        char* const to = dst + c.engine.panel_bytes(k0);
        c.notes[panel * l.ranges + range] = c.out->is_a ? c.engine.pack_a(lane, lanes, k0, k, to) : c.engine.pack_b(lane, lanes, k0, k, to);
      }
      if (!c.source) continue;
      // Row-major fp32. For A the lanes are rows, for B columns.
      for (int64_t k0 = 0; k0 < l.steps; k0 += 64) {
        const int64_t k = std::min<int64_t>(64, l.steps - k0);
        alignas(64) float stage[64 * 64];
        const int64_t rows = c.out->is_a ? lanes : k, cols = c.out->is_a ? k : lanes, r0 = c.out->is_a ? lane : k0, c0 = c.out->is_a ? k0 : lane;
        read_panel(c.x.transposed(), c0, cols, r0, rows, 64, stage);
        for (int64_t r = 0; r < rows; r++) memcpy(c.source + (r0 + r) * c.out->cols + c0, stage + r * 64, size_t(cols) * 4);
      }
    }
  }, &c);
  return ok ? Status::OK : Status::FAULT;
}

}  // namespace gw::dense
