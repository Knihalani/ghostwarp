// gemm_int.cpp - products of integers, exact modulo 2^32.
#include "dense/check.h"
#include "dense/int_kernels.h"
#include "dense/panel_loop.h"

namespace gw::dense {
namespace {

class IntEngine {
 public:
  using Element = int32_t;
  struct Note {};
  static constexpr size_t kBlockScratch = 0;

  explicit IntEngine(const Product& product)
      : p(product), kernels_(int_kernels()), bytes_(p.A.type != Dtype::S32), alpha_(uint32_t(int64_t(p.out.alpha))), beta_(uint32_t(int64_t(p.out.beta))) {
    const bool amx = isa() == Isa::Amx;
    kc = bytes_ ? 1024 : 256;
    nc = 4096;
    const int64_t budget = std::min<int64_t>(int64_t(cpu().l2) * 3 / 8, int64_t(rt::worker_ctx(0).scratch_cap) - (64 << 10));
    mc = std::clamp<int64_t>(budget / panel_bytes(kc) * kLanes, kLanes, 512);
    ns_per_product_ = bytes_ ? (amx ? 1.0 / 1500 : isa() >= Isa::Avx512Base ? 1.0 / 60 : 0.1) : (amx ? 1.0 / 150 : isa() >= Isa::Avx512Base ? 1.0 / 25 : 0.2);
    configuration_ = amx ? amx_configuration() : 0;
  }

  int64_t panel_bytes(int64_t k) const { return divide_up(k, kIntGroup) * (bytes_ ? kernels_.byte_group : kWordGroup); }
  double nanoseconds(int64_t m, int64_t n, int64_t k) const { return double(m) * double(n) * double(k) * ns_per_product_; }
  void enter() const { if (isa() == Isa::Amx) rt::amx_use_config(configuration_); }

  Note pack_a(int64_t i, int64_t lanes, int64_t k0, int64_t k, char* dst) const {
    const Mat& m = p.A.mat();
    (bytes_ ? kernels_.pack_a8[is_signed()] : kernels_.pack_a32)({element(m, p.A.type, i, k0), m.rs, m.cs, lanes, k, dst});
    return {};
  }
  Note pack_b(int64_t j, int64_t lanes, int64_t k0, int64_t k, char* dst) const {
    const Mat& m = p.B.mat();
    (bytes_ ? kernels_.pack_b8[is_signed()] : kernels_.pack_b32)({element(m, p.B.type, k0, j), m.cs, m.rs, lanes, k, dst});
    return {};
  }
  void block(const char* a, const Note&, const char* b, const Note&, int64_t, int64_t k, int64_t, int64_t, int32_t, int32_t, const Ahead& ahead, void*, int32_t* out) const {
    (bytes_ ? kernels_.block8[is_signed() ? kS8S8 : kU8U8] : kernels_.block32)({divide_up(k, kIntGroup), a, b, out, ahead.b, ahead.b_lines, ahead.c, ahead.c_row});
  }

  // C = alpha * block + C, with beta * C in place of C the first time.
  void deliver(int32_t* block, int64_t i, int64_t j, int32_t m, int32_t n, bool first, bool) const {
    const MatW& c = p.out.mat();
    auto* const to = static_cast<int32_t*>(element(c, Dtype::S32, i, j));
    const uint32_t keep = first ? beta_ : 1;
    if (c.cs == 1 && alpha_ == 1 && keep <= 1) return kernels_.sum_block({to, c.rs, block, m, n, keep == 1});
    for (int32_t r = 0; r < m; r++) {
      for (int32_t q = 0; q < n; q++) {
        int32_t& x = to[r * c.rs + q * c.cs];
        x = int32_t(alpha_ * uint32_t(block[r * kBlockRow + q]) + (keep ? keep * uint32_t(x) : 0));
      }
    }
  }

  const Product& p;
  int64_t kc, mc, nc;
  static constexpr bool sums_apart = false;
  static constexpr const char *packed_a = nullptr, *packed_b = nullptr;
  static constexpr const Note *notes_a = nullptr, *notes_b = nullptr;

 private:
  bool is_signed() const { return p.A.type == Dtype::S8; }
  const IntKernels& kernels_;
  bool bytes_;
  uint32_t alpha_, beta_;                                      // modulo 2^32, like everything here
  double ns_per_product_;
  uint32_t configuration_;
};

}  // namespace

const IntKernels& int_kernels() {
  static const IntKernels table = [] {
    IntKernels t = kIntGeneric;
    const auto take = [](auto& entry, auto better) { if (better) entry = better; };
    const auto improve = [&](const IntKernels& k) {
      t.byte_group = k.byte_group;
      for (int s = 0; s < 2; s++) { take(t.pack_a8[s], k.pack_a8[s]); take(t.pack_b8[s], k.pack_b8[s]); }
      for (int b = 0; b < kByteTypes; b++) take(t.block8[b], k.block8[b]);
      take(t.pack_a32, k.pack_a32);
      take(t.pack_b32, k.pack_b32);
      take(t.block32, k.block32);
      take(t.sum_block, k.sum_block);
    };
    if (isa() >= Isa::Avx512Base) improve(kIntAvx512);
    if (isa() == Isa::Amx) improve(kIntAmx);
    return t;
  }();
  return table;
}

size_t int_workspace(const Product& p) {
  IntEngine engine(p);
  return PanelLoop<IntEngine>(engine, nullptr).workspace_bytes();
}

Status int_product(const Product& p, void* workspace) {
  IntEngine engine(p);
  if (p.K > 0) return PanelLoop<IntEngine>(engine, workspace).run();
  const bool ok = run_chunks(1, 0, [](void* ctx, uint32_t, uint32_t, uint32_t) {     // C = beta * C
    const IntEngine& e = *static_cast<const IntEngine*>(ctx);
    alignas(64) int32_t zero[kLanes * kLanes] = {};
    for (int64_t i = 0; i < e.p.M; i += kLanes) {
      for (int64_t j = 0; j < e.p.N; j += kLanes) e.deliver(zero, i, j, int32_t(std::min(kLanes, e.p.M - i)), int32_t(std::min(kLanes, e.p.N - j)), true, true);
    }
  }, &engine);
  return ok ? Status::OK : Status::FAULT;
}

size_t gemm_u32_workspace(int64_t M, int64_t N, int64_t K) {
  if (!valid_extent(M) || !valid_extent(N) || !valid_extent(K) || M == 0 || N == 0) return 0;
  Product p;
  p.M = M; p.N = N; p.K = K;
  p.A.type = p.B.type = p.out.type = Dtype::S32;
  const size_t as_given = int_workspace(p);
  std::swap(p.M, p.N);                                                                // what gemm() does if C is stored by columns
  return std::max(as_given, int_workspace(p));
}

Status gemm_u32(int64_t M, int64_t N, int64_t K, const uint32_t* A, int64_t rsA, int64_t csA, const uint32_t* B, int64_t rsB, int64_t csB, uint32_t* C, int64_t rsC, int64_t csC, bool add,
                void* workspace, size_t workspace_bytes) {
  GemmDesc d;
  d.M = M; d.N = N; d.K = K;
  d.in = d.out = Dtype::S32;
  d.A = src(A, rsA, csA);
  d.B = src(B, rsB, csB);
  d.C = dst(C, rsC, csC);
  d.beta = add ? 1 : 0;
  return gemm(d, workspace, workspace_bytes);
}

}  // namespace gw::dense
