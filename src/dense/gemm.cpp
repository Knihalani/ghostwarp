// gemm.cpp - the entry points gemm(), pack() and their companions: checks the descriptor and chooses the driver.
#include <cmath>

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
  if (!is_float(d.in)) {
    // Exact modulo 2^32 under every contract. Packed operands and sums of matrices are only for floating point.
    const auto whole = [](double x) { return std::nearbyint(x) == x && std::abs(x) <= 0x1p32; };
    const auto plain = [](const SrcSum& s) { return s.n == 1 && s.t[0].coef == 1; };
    return d.out == Dtype::S32 && !d.pA && !d.pB && plain(d.A) && plain(d.B) && d.C.n == 1 && d.C.t[0].coef == 1 && whole(d.alpha) && whole(d.beta);
  }
  return d.contract != Contract::EXACT || d.out == Dtype::F32;                        // else sums would be rounded to 16 bits after every step
}

// What computes a product.
struct Driver {
  enum Kind { Chain, Bf16, Digits, Integers } kind = Chain;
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
  if (is_integer(p.A.type)) return {Driver::Integers, kFma, 0};
  if (p.K == 0) return {Driver::Chain, kFma, 0};
  const Driver large = driver_for_large(p.A.type, p.contract, p.rounding);
  if (p.pA || p.pB || large.kind == Driver::Chain || large.parts < 3) return large;
  // Splitting costs time in proportion to the operands, and tiles are always computed whole.
  if (p.M < 64 || p.N < 64 || p.K < 64 || p.M * p.N * p.K < (int64_t(1) << 24)) return {Driver::Chain, kFmaSums, 0};
  // Fixed point needs some length for its rounding errors to average out.
  return p.contract == Contract::FP32_FAITHFUL_INT8 && p.K >= 512 ? Driver{Driver::Digits, kFma, 0} : large;
}

constexpr Driver kThreeParts{Driver::Bf16, kFma, 3};
size_t workspace_of(const Product& p, const Driver& driver) {
  switch (driver.kind) {
    case Driver::Chain: return chain_workspace(p, driver.arithmetic);
    case Driver::Bf16: return bf16_workspace(p, driver.parts);
    case Driver::Digits: return std::max(digits_workspace(p), bf16_workspace(p, kThreeParts.parts));   // the operands decide which it will be
    case Driver::Integers: return int_workspace(p);
  }
  return 0;
}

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
  Driver driver = driver_for(p);
  if (report) *report = {driver.tier(), d.in == Dtype::F64 || !is_float(d.in) ? Contract::EXACT : d.contract, 0, 0};
  if (d.M == 0 || d.N == 0) return Status::OK;
  if (workspace_bytes < workspace_of(p, driver) || uintptr_t(workspace) % 64) return Status::WORKSPACE_TOO_SMALL;
  const CallScope scope;
  if (driver.kind == Driver::Digits) {
    bool suit = false;
    if (const Status s = digits_suit(p, &suit); s != Status::OK) return s;
    if (!suit) driver = kThreeParts;
  }
  if (report && driver.kind == Driver::Bf16 && driver.parts == 3) report->used = Contract::FP32_FAITHFUL_BF16X3;
  switch (driver.kind) {
    case Driver::Chain: return chain_product(p, driver.arithmetic, workspace);
    case Driver::Bf16: return bf16_product(p, driver.parts, workspace, report);
    case Driver::Digits: return digits_product(p, workspace, report);
    case Driver::Integers: return int_product(p, workspace);
  }
  return Status::UNSUPPORTED;
}

// Multiply-adds per nanosecond and slot, as measured with products of 1024^3 on Emerald Rapids at about 2.5 GHz, or in proportion to the vector length.
static double speed(const Driver& driver, Dtype in) {
  const bool amx = isa() == Isa::Amx;
  const double lanes = isa() >= Isa::Avx512Base ? 1 : isa() == Isa::Avx2 ? 0.5 : 0.04;
  switch (driver.kind) {
    case Driver::Chain: return 65 * lanes * (in == Dtype::F64 ? 0.5 : 1) * (driver.arithmetic == kMulAdd ? 0.55 : 1);
    case Driver::Bf16: return amx ? (driver.parts == 1 ? 420 : driver.parts == 2 ? 180 : 110) : 40 * lanes / (2 * driver.parts - 1);
    case Driver::Digits: return 160;
    case Driver::Integers: return in == Dtype::S32 ? (amx ? 130 : 25 * lanes) : (amx ? 900 : 60 * lanes);
  }
  return 1;
}

double gemm_estimate_ns(const GemmDesc& d) {
  if (check(d) != Status::OK || !supported(d) || d.M == 0 || d.N == 0) return 0;
  return 200 + double(d.M) * double(d.N) * double(d.K) / (speed(driver_for(make_product(d)), d.in) * usable_slots());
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
