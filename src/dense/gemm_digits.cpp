// gemm_digits.cpp - Contract::FP32_FAITHFUL_INT8 on AMX: products of 24-bit fixed-point numbers, exact but for the rounding of the operands (digits.h).
//
// Blocks for which fixed point would be less accurate than fp32, because a lane has a few numbers that are much larger than the others, or infinities, NaNs or
// only tiny numbers, are computed with fp32 multiply-adds from the sources. If a look at two panels of each operand says that this would happen a lot, gemm() takes
// the bf16 driver, whose parts have exponents of their own.
#include <atomic>
#include <bit>

#include "dense/digits.h"
#include "dense/panel_loop.h"

namespace gw::dense {
namespace {

class DigitEngine {
 public:
  using Element = float;
  using Note = DigitNote;
  static constexpr int64_t kPiece = 512;                        // steps of a fallback block at a time
  static constexpr size_t kBlockScratch = chain_block_scratch(kPiece);

  explicit DigitEngine(const Product& product) : p(product) {
    // Long ranges average out the rounding errors and write C less often, so the last one must not be short: ranges of about 1024 steps, all alike.
    const int64_t ranges = std::max<int64_t>(1, (p.K + 512) / 1024);
    kc = std::clamp(round_up(divide_up(p.K, ranges), kDigitChunk), kDigitChunk, kMostChunks * kDigitChunk);
    nc = 4096;
    // The block of A takes up to 3/8 of L2 and has to fit into scratch memory.
    const int64_t budget = std::min<int64_t>(int64_t(cpu().l2) * 3 / 8, int64_t(rt::worker_ctx(0).scratch_cap) - (64 << 10) - int64_t(kBlockScratch));
    mc = std::clamp<int64_t>(budget / panel_bytes(kc) * kLanes, kLanes, 512);
    sums_apart = p.out.type != Dtype::F32 && p.K > kc;
    configuration_ = amx_configuration();
  }

  static int64_t panel_bytes(int64_t k) { return divide_up(k, kDigitChunk) * kDigitChunkBytes; }
  static double nanoseconds(int64_t m, int64_t n, int64_t k) { return double(m) * double(n) * double(k) / 180; }
  void enter() const { rt::amx_use_config(configuration_); }

  Note pack_a(int64_t i, int64_t lanes, int64_t k0, int64_t k, char* dst) const { return pack(p.A, true, i, lanes, k0, k, dst); }
  Note pack_b(int64_t j, int64_t lanes, int64_t k0, int64_t k, char* dst) const { return pack(p.B.transposed(), false, j, lanes, k0, k, dst); }

  // Estimated root-mean-square error of the elements of a block against 0.4 * 2^-24 * |a_i| |b_j|, which is what fp32 multiply-adds achieve. Two sources: every
  // number is off by up to half a unit, 2^-24 of the largest of its chunk, or by 0.58 of that in the mean. The digit products left out come to 0.48 * 2^-24 of the
  // product of the largest per step.
  static bool fits(const Note& a, const Note& b) {
    if (!a.possible || !b.possible) return false;
    const double rounding = 0.333 * (a.peak + b.peak), left_out = 0.227 * double(kDigitChunk) * std::min(a.peak * b.spread, a.spread * b.peak);
    return rounding + left_out <= 0.4 * 0.4;
  }

  void block(const char* a, const Note& note_a, const char* b, const Note& note_b, int64_t k0, int64_t k, int64_t i, int64_t j, int32_t m, int32_t n, const Ahead& ahead,
             void* scratch, float* out) {
    if (fits(note_a, note_b)) return kDigitsAmx.block({a, b, &note_a, &note_b, divide_up(k, kDigitChunk), out, ahead.b, ahead.b_lines, ahead.c, ahead.c_row});
    fallback_blocks.fetch_add(1, std::memory_order_relaxed);
    alignas(64) float piece[kLanes * kLanes];
    for (int64_t s = 0; s < k; s += kPiece) {
      chain_block(p, i, j, m, n, k0 + s, std::min(kPiece, k - s), scratch, s ? piece : out);
      if (s) chain_kernels().sum_block({out, kLanes, piece, m, n, true});
    }
  }
  void deliver(float* block, int64_t i, int64_t j, int32_t m, int32_t n, bool first, bool last) const { deliver_block(p.out, block, i, j, m, n, first, last); }

  const Product& p;
  int64_t kc, mc, nc;
  bool sums_apart;
  static constexpr const char *packed_a = nullptr, *packed_b = nullptr;
  static constexpr const Note *notes_a = nullptr, *notes_b = nullptr;
  std::atomic<uint32_t> fallback_blocks{0};

 private:
  // Rows of lanes_view are the lanes. For A the steps of a lane are to lie side by side, for B the lanes of a step.
  Note pack(const Operand& lanes_view, bool is_a, int64_t lane, int64_t lanes, int64_t k0, int64_t k, char* dst) const {
    Note note;
    double norm[32] = {}, peak[32] = {}, spread[32] = {};       // squares: the norms of the lanes, the largest numbers of their chunks
    note.possible = true;
    const Mat& m = lanes_view.mat();
    const bool in_place = is_a && lanes_view.type == Dtype::F32 && lanes_view.plain() && m.cs == 1;
    const Operand steps_view = lanes_view.transposed();
    alignas(64) float stage[kDigitChunk * kLanes];
    for (int64_t chunk = 0; chunk * kDigitChunk < k; chunk++) {
      const int64_t at = k0 + chunk * kDigitChunk;
      DigitChunk c{{}, is_a ? 64 : kLanes, lanes, std::min(kDigitChunk, k - chunk * kDigitChunk), dst + chunk * kDigitChunkBytes};
      if (in_place) c.line = m.rs;
      for (int64_t g = 0; g * 64 < c.steps; g++) {
        const int64_t steps = std::min<int64_t>(64, c.steps - g * 64);
        float* const part = stage + g * 64 * kLanes;
        if (in_place) { c.group[g] = static_cast<const float*>(element(m, Dtype::F32, lane, at + g * 64)); continue; }
        if (is_a) read_panel(steps_view, at + g * 64, steps, lane, lanes, 64, part);
        else read_panel(lanes_view, lane, lanes, at + g * 64, steps, int32_t(kLanes), part);
        c.group[g] = part;
      }
      ChunkScales scales;
      (is_a ? kDigitsAmx.pack_a : kDigitsAmx.pack_b)(c, &scales);
      for (int64_t l = 0; l < lanes; l++) {
        note.possible &= digits_possible(scales.largest[l]);
        const double unit = scales.unit[l] / 256, largest = double(std::bit_cast<float>(scales.largest[l]));
        norm[l] += double(scales.squares[l]) * unit * unit;
        peak[l] = std::max(peak[l], largest * largest);
        spread[l] += largest * largest;
      }
      std::copy_n(scales.unit, 32, note.unit[chunk]);
    }
    note.peak = note.spread = 0;
    for (int64_t l = 0; l < lanes && note.possible; l++) {
      if (peak[l] == 0) continue;
      note.peak = std::max(note.peak, peak[l] / norm[l]);
      note.spread = std::max(note.spread, spread[l] / norm[l]);
    }
    return note;
  }

  uint32_t configuration_;
};

}  // namespace

size_t digits_workspace(const Product& p) {
  DigitEngine engine(p);
  return PanelLoop<DigitEngine>(engine, nullptr).workspace_bytes();
}

Status digits_product(const Product& p, void* workspace, Report* report) {
  DigitEngine engine(p);
  const Status s = PanelLoop<DigitEngine>(engine, workspace).run();
  if (report) {
    report->blocks = uint32_t(divide_up(p.M, kLanes) * divide_up(p.N, kLanes) * divide_up(p.K, engine.kc));
    report->fallback_blocks = engine.fallback_blocks;
  }
  return s;
}

Status digits_suit(const Product& p, bool* suit) {
  struct Look { DigitEngine engine; bool suit; } look{DigitEngine(p), true};
  const bool ok = run_chunks(1, 0, [](void* ctx, uint32_t, uint32_t, uint32_t slot) {
    Look& look = *static_cast<Look*>(ctx);
    const DigitEngine& e = look.engine;
    char* const unused = reinterpret_cast<char*>(round_up(int64_t(rt::worker_ctx(slot).scratch), 64));
    // The first and the last whole panel and range, which any structure in the operands is unlikely to spare both.
    const int64_t last = (divide_up(e.p.K, e.kc) - 1) * e.kc;
    const int64_t panels = e.p.M * e.p.N * e.p.K >= int64_t(1) << 28 ? 2 : 1;       // a look costs up to 2% of the smaller products
    for (int64_t n = 0; n < panels && look.suit; n++) {
      const int64_t k0 = n ? last : 0, k = std::min(e.kc, e.p.K - k0);
      const DigitNote a = e.pack_a(n ? e.p.M - kLanes : 0, kLanes, k0, k, unused);
      const DigitNote b = e.pack_b(n ? e.p.N - kLanes : 0, kLanes, k0, k, unused);
      look.suit = DigitEngine::fits(a, b);
    }
  }, &look);
  *suit = look.suit;
  return ok ? Status::OK : Status::FAULT;
}

}  // namespace gw::dense
