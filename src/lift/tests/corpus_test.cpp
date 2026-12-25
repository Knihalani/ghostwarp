// Lifted launches against the same launches run thread by thread, for a corpus of kernels: algorithms in many disguises, and near misses.
//
// Whatever is lifted must be right; what is refused is fine unless it is listed below.
#include <llvm/IR/Function.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include <cmath>
#include <complex>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

#include "corpus.h"
#include "lift/lift.h"
#include "support/gw_test.h"

using namespace gw;
using gwt::Case;
using gwt::Corpus;
using gwt::World;

namespace {

// Kernels that must not stop being lifted, and as what.
const std::map<std::string, std::string> kExact = {
    {"mm_ijk", "gemm"}, {"mm_rect", "gemm"}, {"mm_linear_id", "gemm"}, {"mm_row_ikj", "gemm"}, {"mm_row_ijk", "gemm"}, {"mm_col_jki", "gemm"}, {"mm_At_B", "gemm"},
    {"mm_A_Bt", "gemm"}, {"mm_AtBt", "gemm"}, {"mm_unroll4", "gemm"}, {"mm_ptrwalk", "gemm"}, {"mm_reverse", "gemm"}, {"mm_accum", "gemm"}, {"mm_alpha", "gemm"},
    {"mm_sub", "gemm"}, {"mm_u32idx", "gemm"}, {"mm_i64idx", "gemm"}, {"mm_tiled", "gemm"}, {"mm_f64", "gemm"}, {"imm_i32", "gemm"}, {"imm_u32_acc", "gemm"},
    {"gemv", "gemv"}, {"gemv_t", "gemv"}, {"sum_i32", "reduce"}, {"max_i32", "reduce"}, {"hist_u8", "histogram.u8"}, {"hist_u8_scaled", "histogram.u8"},
    {"hist_i32", "histogram"}, {"transpose", "transpose"}, {"transpose_u32", "transpose"},
    {"scan_incl", "scan"}, {"scan_excl", "scan"}, {"scan_i32", "scan"}, {"cummax", "scan"}, {"cummax_gt", "scan"}, {"suffix_i32", "scan"}, {"suffix_max", "scan"},
    {"running_dot", "scan"}, {"prefix_mean", "scan"}, {"ema", ""}, {"biquad", "recurrence"}, {"horner_hash", "recurrence"}, {"xorshift", "recurrence"},
    {"lcg_jump", "recurrence"}, {"minplus_f32", "min-plus.gemm"}, {"minplus_i32", "min-plus.gemm"}, {"minplus_lt", "min-plus.gemm"}, {"maxplus_macro", "max-plus.gemm"},
    {"mm_s8", "gemm"}, {"mm_s8_requant", "gemm"}, {"mm_u8_t", "gemm"}, {"mm_u8s8", "gemm"}, {"mm_relu", "gemm"}, {"mm_f64acc", "gemm"},
    {"hist_u16", "histogram.u16"}, {"hist_shift", "histogram"}, {"hist_weighted", "histogram"}, {"hist_2d", "histogram"}, {"joint_hist", "histogram"}, {"count_if", "reduce"},
    {"conv2d", "convolution"}, {"box_i32", "box"}, {"box_u8", "box"}, {"dilate_f32", "window"}, {"erode_clamp", "window"}, {"dilate_u8", "window"},
    {"gauss_clamp", "convolution"}, {"conv_wrap", "convolution"}, {"conv_zero", "convolution"}, {"conv_int", "convolution"}, {"fir_causal", "convolution"},
    {"fir_valid", "convolution"},
};
const std::map<std::string, std::string> kRelaxed = {
    {"dot_atomic", "reduce"}, {"sum_atomic", "reduce"}, {"box_interior", "box"}, {"movsum", "box"}, {"box_clamp", "box"}, {"box_zero", "box"},
    {"dft_mod", "dft"}, {"dft_plain", "dft"}, {"idft_split", "dft"}, {"dft_real", "dft"}, {"hartley", "dft"}, {"dft_long", "dft"}, {"dct2", "dft"},
    {"power_spectrum", "dft"}, {"dft_padded", "dft"}, {"dft_batch", "dft"}, {"dft_zoom", "dft"}, {"dft_sloppy_pi", "dft"}, {"cos_only", "dft"}, {"nbody", "nbody"},
};

// How far a lifted result may be from a plain run, relative to the largest value of the array, if the plan needs a contract. And what comes on top per thread, for
// kernels whose own rounding errors are larger than that: a_dft_pi5 lets its angles grow to 2 pi n, so for n = 4096 its fp32 result is 4e-4 away from its formula.
// Accuracy.OfUnreducedAngles shows that the lifted result is the better one.
constexpr double kTolerance = 2e-4;
const std::map<std::string, double> kOwnErrorPerThread = {{"a_dft_pi5", 3e-7}};

constexpr uint32_t kAllContracts = GW_CONTRACT_REASSOC | GW_CONTRACT_SPECTRAL | GW_CONTRACT_ALGEBRAIC | GW_CONTRACT_TOLERANCE;

std::string kind_wanted(const std::string& kernel, uint32_t contract) {
  if (const auto it = kExact.find(kernel); it != kExact.end()) return it->second;
  if (const auto it = kRelaxed.find(kernel); contract && it != kRelaxed.end()) return it->second;
  return {};
}

// LIFT_CASE=name: only this kernel. LIFT_VERBOSE=1: print every decision.
void check_corpus(const std::string& file, uint32_t contract, World::Memory memory, bool special_values) {
  const char* const only = std::getenv("LIFT_CASE");
  const bool verbose = std::getenv("LIFT_VERBOSE") != nullptr;
  if (verbose) std::setvbuf(stdout, nullptr, _IOLBF, 1 << 16);  // so that a crash does not swallow the last lines
  Corpus corpus(file);
  const bool variant = memory == World::Guarded || special_values;
  int lifted = 0, total = 0;
  std::set<std::string> seen;           // the first launch of every kernel is enough for the special variants
  for (const Case& c : gwt::read_cases(file)) {
    if (only && c.kernel != only) continue;
    if (variant && (!seen.insert(c.kernel).second || kind_wanted(c.kernel, contract).empty())) continue;
    SCOPED_TRACE(c.text);
    const llvm::Function* const f = corpus.function(c.kernel);
    ASSERT_NE(f, nullptr);
    total++;
    World plain(c, 1, memory, special_values), lift_world(c, 1, memory, special_values);
    const KernelInfo info = corpus.info(c);
    const std::string wanted = kind_wanted(c.kernel, contract);
    if (f->getName() == "w_lit3") continue;  // reads a module variable that the harness does not model
    auto plan = lift::lift(*f, info, lift_world.launch, {}, contract);
    if (!plan) {
      EXPECT_EQ(plan.code(), GW_ERROR_NOT_SUPPORTED);
      EXPECT_FALSE(plan.error().detail.empty());
      EXPECT_EQ(wanted, "") << plan.error().detail;
      if (verbose) std::printf("%-18s -- %s\n", c.kernel.c_str(), plan.error().detail.c_str());
      continue;
    }
    lifted++;
    if (verbose) std::printf("%-18s %s: %s\n", c.kernel.c_str(), plan->kind.c_str(), plan->detail.c_str());
    EXPECT_NE(plan->kind.find(wanted), std::string::npos) << plan->kind;
    EXPECT_EQ(plan->used_contract & ~contract, 0u);
    uint64_t slots[32];
    load_slots(info, lift_world.launch.params, {}, slots);
    if (!lift::bindable(*plan, slots)) {
      ADD_FAILURE() << "not bindable to its own launch";
      continue;
    }
    corpus.run_plain(c.kernel, plain.launch);
    EXPECT_EQ(plan->run(slots), rt::kNoFault);
    const auto own = kOwnErrorPerThread.find(c.kernel);
    const double tolerance = kTolerance + (own == kOwnErrorPerThread.end() ? 0 : own->second * c.grid[0] * c.block[0]);
    EXPECT_EQ(lift_world.difference(plain, plan->used_contract ? tolerance : 0), "") << plan->kind << ": " << plan->detail;
  }
  if (verbose) std::printf("%s: %d of %d lifted\n", file.c_str(), lifted, total);
  if (!only && !variant && file != "neg") EXPECT_GT(lifted, 0);
}

class Corpora : public testing::TestWithParam<const char*> {};
TEST_P(Corpora, Exact) { check_corpus(GetParam(), GW_CONTRACT_EXACT, World::Padded, false); }
TEST_P(Corpora, Relaxed) { check_corpus(GetParam(), kAllContracts, World::Padded, false); }
TEST_P(Corpora, SpecialValues) { check_corpus(GetParam(), GW_CONTRACT_EXACT, World::Padded, true); }
TEST_P(Corpora, NothingBehindTheArrays) { check_corpus(GetParam(), kAllContracts, World::Guarded, false); }
INSTANTIATE_TEST_SUITE_P(Lift, Corpora, testing::Values("pos", "neg", "new", "adv", "win"), [](const auto& i) { return std::string(i.param); });

// A Fourier transform with angles that are not reduced and a rough value of pi, against the same formula in fp64.
TEST(Accuracy, OfUnreducedAngles) {
  struct Complex { float re, im; };
  Corpus corpus("adv");
  int compared = 0;
  for (const Case& c : gwt::read_cases("adv")) {
    const int n = c.kernel == "a_dft_pi5" ? int(c.arguments[2].value) : 0;
    if (n == 0 || n > 4096) continue;
    World world(c, 1, World::Padded, false);
    const KernelInfo info = corpus.info(c);
    const auto plan = lift::lift(*corpus.function(c.kernel), info, world.launch, {}, GW_CONTRACT_SPECTRAL);
    ASSERT_TRUE(plan) << plan.error().detail;
    uint64_t slots[8];
    load_slots(info, world.launch.params, {}, slots);
    ASSERT_EQ(plan->run(slots), rt::kNoFault);
    const Complex *x = reinterpret_cast<const Complex*>(slots[0]), *y = reinterpret_cast<const Complex*>(slots[1]);
    const double step = double(2 * 3.14159f) / n;
    double error = 0, largest = 0;
    for (int i = 0; i < n; i += 1 + n / 64) {
      std::complex<double> sum = 0;
      for (int k = 0; k < n; k++) sum += std::complex<double>(x[k].re, x[k].im) * std::polar(1.0, -step * i * k);
      error = std::max(error, std::abs(sum - std::complex<double>(y[i].re, y[i].im)));
      largest = std::max(largest, std::abs(sum));
    }
    EXPECT_LT(error, 5e-6 * largest) << "n = " << n;
    compared++;
  }
  EXPECT_GT(compared, 2);
}

// A plan is found for one set of pointers and used with others.
TEST(Bindable, RefusesOverlappingOutputs) {
  Corpus corpus("pos");
  for (const Case& c : gwt::read_cases("pos")) {
    if (c.kernel != "mm_ijk") continue;
    World w(c, 1, World::Padded, false);
    const KernelInfo info = corpus.info(c);
    auto plan = lift::lift(*corpus.function(c.kernel), info, w.launch, {}, 0);
    ASSERT_TRUE(plan) << plan.error().detail;
    uint64_t slots[8], other[8];
    load_slots(info, w.launch.params, {}, slots);
    ASSERT_TRUE(lift::bindable(*plan, slots));
    const uint64_t bytes = uint64_t(c.arguments[0].value) * 4;
    const auto with = [&](int slot, uint64_t value) {
      std::copy_n(slots, 8, other);
      other[slot] = value;
      return lift::bindable(*plan, other);
    };
    EXPECT_TRUE(with(1, slots[0]));              // both inputs are one matrix
    EXPECT_FALSE(with(2, slots[0]));             // the output is an input
    EXPECT_FALSE(with(2, slots[0] + bytes - 4)); // or overlaps it in one element
    EXPECT_TRUE(with(2, slots[0] + bytes));
    EXPECT_FALSE(with(0, 0));
    break;
  }
}

}  // namespace
