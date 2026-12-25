// gemm.cpp - the entry points gemm(), pack() and their companions: checks the descriptor and chooses the driver.
#include "dense/check.h"
#include "dense/product.h"
#include "ghostwarp/dense.h"

namespace gw::dense {
namespace {

Tier tier_of(Isa isa) { return isa == Isa::Amx ? Tier::AMX : isa >= Isa::Avx512Base ? Tier::AVX512 : isa == Isa::Avx2 ? Tier::AVX2 : Tier::GENERIC; }
constexpr bool is_float(Dtype t) { return !is_integer(t); }

Status check_source(const SrcSum& s, const PackedMatrix* packed, bool is_a, int64_t rows, int64_t cols, const GemmDesc& d) {
  if (packed) {
    const bool fits = packed->data && packed->is_a == is_a && packed->rows == rows && packed->cols == cols && packed->src == d.in && packed->contract == d.contract && packed->tier == tier_of(isa());
    return fits ? Status::OK : Status::BAD_ARG;
  }
  if (s.n < 1 || s.n > 8) return Status::BAD_ARG;
  for (uint32_t t = 0; t < s.n; t++) if (!s.t[t].m.p && rows > 0 && cols > 0) return Status::BAD_ARG;
  return Status::OK;
}

Status check(const GemmDesc& d) {
  if (!valid_extent(d.M) || !valid_extent(d.N) || !valid_extent(d.K)) return Status::BAD_ARG;
  if (uint8_t(d.in) > uint8_t(Dtype::U8) || uint8_t(d.out) > uint8_t(Dtype::U8) || uint8_t(d.contract) > uint8_t(Contract::BF16)) return Status::BAD_ARG;
  if (const Status s = check_source(d.A, d.pA, true, d.M, d.K, d); s != Status::OK) return s;
  if (const Status s = check_source(d.B, d.pB, false, d.K, d.N, d); s != Status::OK) return s;
  if (d.C.n < 1 || d.C.n > 8) return Status::BAD_ARG;
  const bool into_c = d.contract == Contract::EXACT && d.accum == Accum::INTO_C;
  if (into_c && d.alpha != 1) return Status::BAD_ARG;
  if (into_c && (d.C.n != 1 || d.C.t[0].coef != 1)) return Status::BAD_ARG;           // whose old value would the sums start from?
  if (d.epilogue && (d.C.n != 1 || d.out != Dtype::F32)) return Status::BAD_ARG;      // it takes fp32 blocks, and one result
  if (d.M == 0 || d.N == 0) return Status::OK;

  Footprint targets[8];
  for (uint32_t t = 0; t < d.C.n; t++) {
    const MatW& c = d.C.t[t].m;
    if (!c.p) {                                      // an epilogue that stores every block itself needs no C
      if (d.epilogue && d.beta == 0) continue;
      return Status::BAD_ARG;
    }
    if (aliases_itself(d.M, d.N, c.rs, c.cs)) return Status::BAD_ARG;
    targets[t] = Footprint::of(c.p, d.M, d.N, c.rs, c.cs, size_of(d.out));
    for (uint32_t u = 0; u < t; u++) if (overlap(targets[t], targets[u])) return Status::BAD_ARG;
    const auto hits = [&](const SrcSum& s, const PackedMatrix* packed, int64_t rows, int64_t cols) {
      if (packed) return overlap(targets[t], {uintptr_t(packed->data), uintptr_t(packed->data) + packed->bytes});
      for (uint32_t u = 0; u < s.n; u++) if (overlap(targets[t], Footprint::of(s.t[u].m.p, rows, cols, s.t[u].m.rs, s.t[u].m.cs, size_of(d.in)))) return true;
      return false;
    };
    if (hits(d.A, d.pA, d.M, d.K) || hits(d.B, d.pB, d.K, d.N)) return Status::BAD_ARG;
  }
  return Status::OK;
}

// What the library can compute at all.
bool supported(const GemmDesc& d) {
  if (is_float(d.in) != is_float(d.out)) return false;
  if (d.in == Dtype::F64 || d.out == Dtype::F64) return d.in == d.out;
  if (d.contract == Contract::EXACT && d.out != Dtype::F32) return false;            // sums rounded to 16 bits after every step
  return is_float(d.in);
}

// What computes a product.
struct Driver {
  enum Kind { Chain, Bf16 } kind = Chain;
  Arithmetic arithmetic = kFma;                      // Chain
  int parts = 0;                                     // Bf16
  Tier tier() const { return kind == Chain && isa() == Isa::Amx ? Tier::AVX512 : tier_of(isa()); }
};

// Operands packed for a contract have the format of the driver that is best for large products.
Driver driver_for_large(Dtype in, Contract contract, Rounding rounding) {
  const Driver exact{Driver::Chain, rounding == Rounding::FMA ? kFma : kMulAdd, 0};
  if (contract == Contract::EXACT || in == Dtype::F64) return exact;
  if (contract == Contract::BF16) return {Driver::Bf16, kFma, 1};
  if (contract == Contract::BF16X2) return {Driver::Bf16, kFma, 2};
  if (isa() == Isa::Amx) return {Driver::Bf16, kFma, 3};
  return {Driver::Chain, kFmaSums, 0};
}
Product make_product(const GemmDesc& d) {
  Product p;
  p.M = d.M; p.N = d.N; p.K = d.K;
  p.A = {d.A, d.in};
  p.B = {d.B, d.in};
  p.pA = d.pA;
  p.pB = d.pB;
  p.out = {d.C, d.out, d.alpha, d.beta, d.rounding, d.epilogue, d.epilogue_ctx};
  p.rounding = d.rounding;
  p.contract = d.contract;
  const auto has_source = [&](const PackedMatrix* m) { return m && driver_for_large(d.in, d.contract, d.rounding).kind == Driver::Bf16; };
  if (has_source(d.pA)) p.A = bf16_source(*d.pA);
  if (has_source(d.pB)) p.B = bf16_source(*d.pB);
  p.into_c = d.contract == Contract::EXACT && d.accum == Accum::INTO_C;
  // Kernels write rows. A target stored by columns is the transpose of a target stored by rows: C' = B' A'.
  const MatW& c = d.C.t[0].m;
  if (!d.epilogue && !d.pA && !d.pB && c.cs != 1 && c.rs == 1) {
    std::swap(p.M, p.N);
    const Operand a = p.A;
    p.A = p.B.transposed();
    p.B = a.transposed();
    for (uint32_t t = 0; t < p.out.targets.n; t++) std::swap(p.out.targets.t[t].m.rs, p.out.targets.t[t].m.cs);
  }
  return p;
}

// The choice depends on the shape and the processor, never on the number of slots, because the results of the drivers differ within the contract.
Driver driver_for(const Product& p) {
  if (p.K == 0) return {Driver::Chain, kFma, 0};
  const Driver large = driver_for_large(p.A.type, p.contract, p.rounding);
  if (p.pA || p.pB || large.kind == Driver::Chain || large.parts < 3) return large;
  // Splitting costs time in proportion to the operands, and tiles are always computed whole.
  return p.M >= 64 && p.N >= 64 && p.K >= 64 && p.M * p.N * p.K >= (int64_t(1) << 24) ? large : Driver{Driver::Chain, kFmaSums, 0};
}

size_t workspace_of(const Product& p, const Driver& driver) { return driver.kind == Driver::Chain ? chain_workspace(p, driver.arithmetic) : bf16_workspace(p, driver.parts); }

}  // namespace

gwResult to_result(Status s) {
  switch (s) {
    case Status::OK: return GW_OK;
    case Status::BAD_ARG: case Status::WORKSPACE_TOO_SMALL: return GW_ERROR_INVALID_VALUE;
    case Status::UNSUPPORTED: return GW_ERROR_NOT_SUPPORTED;
    case Status::FAULT: return GW_ERROR_ILLEGAL_ADDRESS;
    case Status::NOT_IMPLEMENTED: return GW_ERROR_NOT_IMPLEMENTED;
  }
  return GW_ERROR_UNKNOWN;
}

size_t gemm_workspace(const GemmDesc& d) {
  if (check(d) != Status::OK || !supported(d) || d.M == 0 || d.N == 0) return 0;
  const Product p = make_product(d);
  return workspace_of(p, driver_for(p));
}

Status gemm(const GemmDesc& d, void* workspace, size_t workspace_bytes, Report* report) {
  if (const Status s = check(d); s != Status::OK) return s;
  if (!supported(d)) return Status::UNSUPPORTED;
  const Product p = make_product(d);
  const Driver driver = driver_for(p);
  if (report) *report = {driver.tier(), driver.kind == Driver::Bf16 && driver.parts == 3 ? Contract::FP32_FAITHFUL_BF16X3 : d.in == Dtype::F64 ? Contract::EXACT : d.contract, 0, 0};
  if (d.M == 0 || d.N == 0) return Status::OK;
  if (workspace_bytes < workspace_of(p, driver) || uintptr_t(workspace) % 64) return Status::WORKSPACE_TOO_SMALL;
  const CallScope scope;
  return driver.kind == Driver::Chain ? chain_product(p, driver.arithmetic, workspace) : bf16_product(p, driver.parts, workspace, report);
}

double gemm_estimate_ns(const GemmDesc& d) {
  if (check(d) != Status::OK || !supported(d)) return 0;
  const double per_cycle = (d.in == Dtype::F64 ? 0.5 : 1.0) * (isa() >= Isa::Avx512Base ? 26 : isa() == Isa::Avx2 ? 13 : 1);
  return 200 + double(d.M) * double(d.N) * double(d.K) / (per_cycle * 2.5 * usable_slots());
}

size_t packed_bytes(bool is_a, int64_t rows, int64_t cols, Dtype src, Contract c) {
  if (!valid_extent(rows) || !valid_extent(cols) || !is_float(src)) return 0;
  const Driver driver = driver_for_large(src, c, Rounding::FMA);
  return driver.kind == Driver::Chain ? chain_packed_bytes(is_a, rows, cols, src) : bf16_packed_bytes(is_a, rows, cols, driver.parts);
}

Status pack(PackedMatrix* out, void* storage, size_t storage_bytes, bool is_a, int64_t rows, int64_t cols, const SrcSum& x, Dtype src, Contract c) {
  if (!out || !storage || uintptr_t(storage) % 64 || !valid_extent(rows) || !valid_extent(cols) || x.n < 1 || x.n > 8) return Status::BAD_ARG;
  if (!is_float(src)) return Status::UNSUPPORTED;
  const size_t need = packed_bytes(is_a, rows, cols, src, c);
  if (storage_bytes < need) return Status::WORKSPACE_TOO_SMALL;
  for (uint32_t t = 0; t < x.n; t++) {
    if (rows && cols && !x.t[t].m.p) return Status::BAD_ARG;
    if (overlap({uintptr_t(storage), uintptr_t(storage) + need}, Footprint::of(x.t[t].m.p, rows, cols, x.t[t].m.rs, x.t[t].m.cs, size_of(src)))) return Status::BAD_ARG;
  }
  *out = {};
  out->data = storage;
  out->bytes = need;
  out->rows = rows;
  out->cols = cols;
  out->src = src;
  out->contract = c;
  out->is_a = is_a;
  out->tier = tier_of(isa());
  const CallScope scope;
  const Driver driver = driver_for_large(src, c, Rounding::FMA);
  return driver.kind == Driver::Chain ? chain_pack(out, {x, src}) : bf16_pack(out, {x, src}, driver.parts);
}

}  // namespace gw::dense
