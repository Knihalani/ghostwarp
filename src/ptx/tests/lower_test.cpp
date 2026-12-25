// The shape of lowered code: the promises of base/kernel_ir.h that running a kernel does not show.
#include <gtest/gtest.h>
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Operator.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Support/raw_ostream.h>

#include "base/kernel_ir.h"
#include "ptx/frontend.h"

namespace {

using namespace gw;

const std::string kHeader = ".version 8.5\n.target sm_90\n.address_size 64\n";

class Lowered {
 public:
  Lowered(const std::string& text, const char* kernel = "k", ptx::LowerOptions options = {}) {
    const std::string whole = kHeader + text;
    const std::string_view view = whole;
    auto source = ptx::Source::parse({&view, 1});
    if (!source) { ADD_FAILURE() << source.error().detail; return; }
    auto r = ptx::lower(**source, kernel, context_, options);
    if (!r) { error = r.error(); return; }
    module = std::move(r->module);
    info = std::move(r->info);
    f = module->getFunction(kernel);
  }
  template <class T> std::vector<const T*> all(const llvm::Function* in = nullptr) const {
    std::vector<const T*> r;
    if (!in) in = f;
    if (in) for (const llvm::Instruction& i : llvm::instructions(*in)) if (const auto* x = llvm::dyn_cast<T>(&i)) r.push_back(x);
    return r;
  }
  std::vector<const llvm::CallInst*> calls(std::string_view name) const {
    std::vector<const llvm::CallInst*> r;
    for (const auto* c : all<llvm::CallInst>()) if (c->getCalledFunction() && std::string_view(c->getCalledFunction()->getName()) == name) r.push_back(c);
    return r;
  }
  std::string print() const {
    std::string s;
    llvm::raw_string_ostream os(s);
    if (module) module->print(os, nullptr);
    return s;
  }

 private:
  llvm::LLVMContext context_;

 public:
  std::unique_ptr<llvm::Module> module;
  KernelInfo info;
  const llvm::Function* f = nullptr;
  Error error;
};

std::string kernel(const std::string& params, const std::string& code) { return ".visible .entry k(" + params + ") {\n" + code + "  ret;\n}\n"; }

TEST(Lowering, ParametersAreLoadedOnceInTheEntryBlock) {
  const Lowered l(kernel(".param .u64 p, .param .u32 n",
                         "  .reg .b64 %p;\n  .reg .b32 %n, %i;\n  .reg .pred %c;\n  ld.param.u32 %i, [n];\n  mul.lo.u32 %i, %i, 0;\n$loop:\n  ld.param.u64 %p, [p];\n  st.global.u32 [%p], %i;\n"
                         "  ld.param.u32 %n, [n];\n  add.u32 %i, %i, 1;\n  setp.lt.u32 %c, %i, %n;\n  @%c bra $loop;\n"));
  ASSERT_TRUE(l.f) << l.error.detail;
  const auto loads = l.all<llvm::LoadInst>();
  ASSERT_EQ(loads.size(), 2u) << l.print();
  for (const auto* load : loads) {
    EXPECT_EQ(load->getParent(), &l.f->getEntryBlock());
    EXPECT_TRUE(load->hasMetadata(llvm::LLVMContext::MD_invariant_load));
  }
  EXPECT_TRUE(l.f->getArg(0)->hasAttribute(llvm::Attribute::NoAlias));
  EXPECT_TRUE(l.f->getArg(0)->hasAttribute(llvm::Attribute::ReadOnly));
  EXPECT_TRUE(l.f->getArg(1)->hasAttribute(llvm::Attribute::NoAlias));
  EXPECT_TRUE(l.all<llvm::AllocaInst>().empty()) << l.print();
}

// After address rebuild the root of every access is a parameter, whichever way the program walked there.
TEST(Lowering, AddressesStartAtTheirParameter) {
  const Lowered l(kernel(".param .u64 a, .param .u64 b, .param .u32 n",
                         "  .reg .b64 %a, %b, %x, %y, %o;\n  .reg .b32 %n, %i, %v;\n  .reg .pred %c;\n  ld.param.u64 %a, [a];\n  cvta.to.global.u64 %a, %a;\n  ld.param.u64 %b, [b];\n"
                         "  ld.param.u32 %n, [n];\n  mov.u32 %i, %tid.x;\n  mul.wide.s32 %o, %i, 4;\n  add.s64 %x, %o, %a;\n  sub.s64 %y, %b, %o;\n$loop:\n"
                         "  ld.global.u32 %v, [%x+4];\n  st.global.u32 [%y-8], %v;\n  add.s64 %x, %x, 16;\n  add.s64 %y, 4, %y;\n  add.u32 %n, %n, -1;\n  setp.ne.u32 %c, %n, 0;\n"
                         "  @%c bra $loop;\n"));
  ASSERT_TRUE(l.f) << l.error.detail;
  const auto root = [](const llvm::Value* p) {
    while (const auto* gep = llvm::dyn_cast<llvm::GEPOperator>(p)) p = gep->getPointerOperand();
    const auto* cast = llvm::dyn_cast<llvm::IntToPtrInst>(p);
    const auto* load = cast ? llvm::dyn_cast<llvm::LoadInst>(cast->getOperand(0)) : nullptr;
    int64_t offset = -1;
    if (!load) return offset;
    llvm::APInt at(64, 0);
    const llvm::Value* base = load->getPointerOperand()->stripAndAccumulateConstantOffsets(load->getModule()->getDataLayout(), at, true);
    return llvm::isa<llvm::Argument>(base) ? at.getSExtValue() : -1;
  };
  const auto stores = l.all<llvm::StoreInst>();
  ASSERT_EQ(stores.size(), 1u);
  EXPECT_EQ(root(stores[0]->getPointerOperand()), 8) << l.print();
  int loads = 0;
  for (const auto* x : l.all<llvm::LoadInst>()) {
    if (x->hasMetadata(llvm::LLVMContext::MD_invariant_load)) continue;
    loads++;
    EXPECT_EQ(root(x->getPointerOperand()), 0) << l.print();
  }
  EXPECT_EQ(loads, 1);
  EXPECT_EQ(l.info.params[0].kind, ParamKind::Pointer);
  EXPECT_EQ(l.info.params[1].kind, ParamKind::Pointer);
  EXPECT_NE(l.info.params[2].kind, ParamKind::Pointer);
}

TEST(Lowering, SharedMemoryIsAnOffsetFromTheArgument) {
  const Lowered l(".shared .align 4 .b8 box[64];\n" +
                  kernel(".param .u64 p", "  .reg .b32 %i, %v;\n  .reg .b64 %g;\n  mov.u32 %i, %tid.x;\n  shl.b32 %i, %i, 2;\n  st.shared.u32 [box+%i], %i;\n  bar.sync 0;\n"
                                          "  ld.shared.u32 %v, [box+4];\n  mov.u64 %g, box;\n  cvta.shared.u64 %g, %g;\n  st.u32 [%g+8], %v;\n"));
  ASSERT_TRUE(l.f) << l.error.detail;
  const auto barriers = l.calls("gw.barrier");
  ASSERT_EQ(barriers.size(), 1u);
  EXPECT_EQ(barriers[0]->getArgOperand(0), l.f->getArg(1));
  EXPECT_TRUE(barriers[0]->isConvergent());
  EXPECT_FALSE(barriers[0]->doesNotAccessMemory());
  for (const auto* s : l.all<llvm::StoreInst>()) EXPECT_EQ(llvm::getUnderlyingObject(s->getPointerOperand()), l.f->getArg(1)) << l.print();
  EXPECT_TRUE(l.info.uses_barrier);
  EXPECT_TRUE(l.info.uses_shared);
  EXPECT_EQ(l.info.static_shared, 64u);
}

TEST(Lowering, ConstantMemoryIsMarked) {
  const Lowered l(".const .align 4 .f32 c[2] = {1.0, 2.0};\n" +
                  kernel(".param .u64 p", "  .reg .b64 %a;\n  .reg .f32 %f, %g;\n  ld.const.f32 %f, [c+4];\n  ld.param.u64 %a, [p];\n  ld.global.nc.f32 %g, [%a];\n  add.f32 %f, %f, %g;\n"
                                          "  st.global.f32 [%a], %f;\n"));
  ASSERT_TRUE(l.f) << l.error.detail;
  int marked = 0;
  for (const auto* load : l.all<llvm::LoadInst>()) {
    const bool is_const = llvm::isa<llvm::GlobalVariable>(llvm::getUnderlyingObject(load->getPointerOperand()));
    const bool is_invariant = load->hasMetadata(llvm::LLVMContext::MD_invariant_load);
    EXPECT_EQ(load->hasMetadata(ir::kConstMD), is_const);
    marked += is_const;
    if (load->getType()->isFloatTy()) EXPECT_EQ(is_invariant, is_const);  // .nc is only a hint, other threads may write
  }
  EXPECT_EQ(marked, 1);
}

// Fusing is decided here and only for operations that did not ask for a rounding of their own.
TEST(Lowering, ContractionFlags) {
  const std::string text = kernel(".param .u64 p", "  .reg .b64 %a;\n  .reg .f32 %f;\n  ld.param.u64 %a, [p];\n  ld.global.f32 %f, [%a];\n  mul.f32 %f, %f, %f;\n  add.rn.f32 %f, %f, %f;\n"
                                                   "  sub.f32 %f, %f, 0f3F800000;\n  st.global.f32 [%a], %f;\n");
  for (const bool contract : {false, true}) {
    ptx::LowerOptions options;
    options.contract = contract;
    const Lowered l(text, "k", options);
    ASSERT_TRUE(l.f) << l.error.detail;
    int flagged = 0;
    for (const auto* op : l.all<llvm::BinaryOperator>()) {
      if (!op->getType()->isFloatTy()) continue;
      flagged += op->hasAllowContract();
      EXPECT_FALSE(op->hasNoNaNs() || op->hasAllowReassoc() || op->hasNoSignedZeros());
      if (op->getOpcode() == llvm::Instruction::FAdd) EXPECT_FALSE(op->hasAllowContract());
    }
    EXPECT_EQ(flagged, contract ? 2 : 0);
    EXPECT_EQ(l.info.contracted, contract);
  }
}

TEST(Lowering, FlushModes) {
  const auto mode = [](const std::string& ops) {
    const Lowered l(kernel(".param .u64 p", "  .reg .b64 %a;\n  .reg .f32 %f, %g;\n  .reg .f64 %d;\n  ld.param.u64 %a, [p];\n  ld.global.f32 %f, [%a];\n  ld.global.f64 %d, [%a+8];\n" + ops +
                                                "  st.global.f32 [%a], %f;\n  st.global.f64 [%a+8], %d;\n"));
    EXPECT_TRUE(l.f) << l.error.detail;
    EXPECT_EQ(l.print().find("ptx.flush"), std::string::npos);
    return l.info.ftz;
  };
  EXPECT_EQ(mode("  add.f32 %f, %f, %f;\n"), FtzMode::Ieee);
  EXPECT_EQ(mode("  add.ftz.f32 %f, %f, %f;\n  mul.ftz.f32 %f, %f, %f;\n"), FtzMode::Mxcsr);
  EXPECT_EQ(mode("  add.ftz.f32 %f, %f, %f;\n  mul.f32 %f, %f, %f;\n"), FtzMode::Mixed);
  EXPECT_EQ(mode("  add.ftz.f32 %f, %f, %f;\n  add.f64 %d, %d, %d;\n"), FtzMode::Mixed);
}

// Where the hardware flushes there is no need to do it again, except where LLVM may remove the operation: x * 1 is x to it.
TEST(Lowering, FlushesThatTheHardwareDoesNotDo) {
  const auto comparisons = [](const std::string& op) {
    const Lowered l(kernel(".param .u64 p", "  .reg .b64 %a;\n  .reg .f32 %f;\n  ld.param.u64 %a, [p];\n  ld.global.f32 %f, [%a];\n  " + op + ";\n  st.global.f32 [%a], %f;\n"));
    EXPECT_TRUE(l.f) << l.error.detail;
    return l.all<llvm::FCmpInst>().size();
  };
  EXPECT_EQ(comparisons("mul.ftz.f32 %f, %f, %f"), 0u);
  EXPECT_EQ(comparisons("mul.ftz.f32 %f, %f, 0f40000000"), 0u);
  EXPECT_EQ(comparisons("mul.ftz.f32 %f, %f, 0f3F800000"), 1u);
  EXPECT_EQ(comparisons("add.ftz.f32 %f, %f, 0f80000000"), 1u);
  EXPECT_EQ(comparisons("abs.ftz.f32 %f, %f"), 1u);
}

TEST(Lowering, IndirectCallsBecomeASwitch) {
  const Lowered l(".func (.param .b32 r) f(.param .b32 x) { ret; }\n.func (.param .b32 r) g(.param .b32 x) { ret; }\n.func (.param .b64 r) other(.param .b32 x) { ret; }\n"
                  ".func (.param .b32 r) unused(.param .b32 x) { ret; }\n.global .align 8 .u64 table[3] = {f, g, other};\n" +
                  kernel(".param .u64 p", "  .reg .b64 %a;\n  .reg .b32 %v;\n  ld.param.u64 %a, [p];\n  ld.global.u64 %a, [%a];\n"
                                          "  { .param .b32 x; .param .b32 y; st.param.b32 [x], 1; proto: .callprototype (.param .b32 _) _ (.param .b32 _); call (y), %a, (x), proto; }\n"));
  ASSERT_TRUE(l.f) << l.error.detail;
  const auto switches = l.all<llvm::SwitchInst>();
  ASSERT_EQ(switches.size(), 1u);
  EXPECT_EQ(switches[0]->getNumCases(), 2u);  // only functions whose address is taken and whose parameters fit
  EXPECT_EQ(l.calls("gw.trap").size(), 1u);
  EXPECT_EQ(l.module->getFunction("device.unused"), nullptr);
  EXPECT_TRUE(l.module->getFunction("device.f")->hasInternalLinkage());
}

TEST(Lowering, Atomics) {
  const Lowered l(".shared .align 4 .u32 s;\n" +
                  kernel(".param .u64 p", "  .reg .b64 %a;\n  .reg .b32 %v;\n  ld.param.u64 %a, [p];\n  atom.global.add.u32 %v, [%a], 1;\n  atom.shared.max.s32 %v, [s], %v;\n"
                                          "  red.global.add.f32 [%a], 0f3F800000;\n  atom.acquire.cta.global.cas.b32 %v, [%a], 0, 1;\n  fence.sc.cta;\n  membar.gl;\n"));
  ASSERT_TRUE(l.f) << l.error.detail;
  const auto rmw = l.all<llvm::AtomicRMWInst>();
  ASSERT_EQ(rmw.size(), 3u);
  llvm::SmallVector<llvm::StringRef> scopes;
  l.module->getContext().getSyncScopeNames(scopes);
  EXPECT_EQ(scopes[rmw[0]->getSyncScopeID()], "gw.device");
  EXPECT_EQ(scopes[rmw[1]->getSyncScopeID()], "gw.cta");
  EXPECT_EQ(rmw[0]->getOrdering(), llvm::AtomicOrdering::Monotonic);
  EXPECT_EQ(rmw[1]->getOperation(), llvm::AtomicRMWInst::Max);
  const auto cas = l.all<llvm::AtomicCmpXchgInst>();
  ASSERT_EQ(cas.size(), 1u);
  EXPECT_EQ(scopes[cas[0]->getSyncScopeID()], "gw.cta");
  EXPECT_EQ(cas[0]->getSuccessOrdering(), llvm::AtomicOrdering::Acquire);
  const auto fences = l.all<llvm::FenceInst>();
  ASSERT_EQ(fences.size(), 2u);
  EXPECT_EQ(scopes[fences[0]->getSyncScopeID()], "gw.cta");
  EXPECT_EQ(scopes[fences[1]->getSyncScopeID()], "gw.device");
  EXPECT_TRUE(l.info.uses_atomics);
  EXPECT_TRUE(l.info.uses_ordered_atomics);
}

TEST(Lowering, SpinningIsNoticed) {
  const auto spins = [](const std::string& code) {
    const Lowered l(kernel(".param .u64 p, .param .u32 n", "  .reg .b64 %a, %b;\n  .reg .b32 %v, %i, %n;\n  .reg .pred %c;\n  ld.param.u64 %a, [p];\n  ld.param.u32 %n, [n];\n  mov.u32 %i, 0;\n" + code));
    EXPECT_TRUE(l.f) << l.error.detail;
    return l.info.may_spin;
  };
  EXPECT_TRUE(spins("$l:\n  atom.global.cas.b32 %v, [%a], 0, 1;\n  setp.ne.u32 %c, %v, 0;\n  @%c bra $l;\n  st.global.u32 [%a], 0;\n"));
  EXPECT_TRUE(spins("$l:\n  ld.volatile.global.u32 %v, [%a];\n  setp.eq.u32 %c, %v, 0;\n  @%c bra $l;\n"));
  EXPECT_TRUE(spins("  st.global.u32 [%a+4], %n;\n$l:\n  ld.global.u32 %v, [%a];\n  setp.eq.u32 %c, %v, 0;\n  @%c bra $l;\n"));
  EXPECT_FALSE(spins("$l:\n  st.global.u32 [%a], %i;\n  add.u32 %i, %i, 1;\n  setp.lt.u32 %c, %i, %n;\n  @%c bra $l;\n"));
  EXPECT_FALSE(spins("$l:\n  atom.global.add.u32 %v, [%a], %i;\n  add.u32 %i, %i, 1;\n  setp.lt.u32 %c, %i, %n;\n  @%c bra $l;\n"));
}

// Reads of registers that nobody wrote give zero, not undef: undef lets LLVM delete whole paths.
TEST(Lowering, NothingIsUndefined) {
  const Lowered l(kernel(".param .u64 p, .param .u32 n",
                         "  .reg .b64 %a;\n  .reg .b32 %v, %w, %n;\n  .reg .f32 %f;\n  .reg .pred %c, %d;\n  ld.param.u64 %a, [p];\n  ld.param.u32 %n, [n];\n  setp.eq.u32 %c, %n, 0;\n"
                         "  @%c mov.u32 %v, 5;\n  add.u32 %v, %v, %w;\n  st.global.u32 [%a], %v;\n  @%d st.global.f32 [%a+4], %f;\n"));
  ASSERT_TRUE(l.f) << l.error.detail;
  for (const llvm::Instruction& i : llvm::instructions(*l.f)) {
    for (const llvm::Value* op : i.operands()) EXPECT_FALSE(llvm::isa<llvm::UndefValue>(op)) << l.print();
  }
}

TEST(Lowering, FactsAboutTheKernel) {
  const Lowered l(kernel(".param .u64 p", "  .local .align 4 .b8 big[256];\n  .reg .b64 %a, %l, %o;\n  .reg .b32 %v;\n  .reg .f64 %d;\n  ld.param.u64 %a, [p];\n  mov.u64 %l, big;\n"
                                          "  ld.global.u32 %v, [%a];\n  mul.wide.u32 %o, %v, 4;\n  add.u64 %l, %l, %o;\n  st.local.u32 [%l], %v;\n  ld.local.u32 %v, [big+8];\n"
                                          "  cvt.rn.f64.u32 %d, %v;\n  st.global.f64 [%a+8], %d;\n  shfl.sync.down.b32 %v, %v, 1, 31, -1;\n  st.global.u32 [%a], %v;\n"));
  ASSERT_TRUE(l.f) << l.error.detail;
  EXPECT_EQ(l.info.local_bytes, 256u);
  EXPECT_TRUE(l.info.uses_f64);
  EXPECT_TRUE(l.info.uses_warp_ops);
  EXPECT_FALSE(l.info.uses_barrier);
  EXPECT_FALSE(l.info.uses_atomics);
  EXPECT_FALSE(l.info.host_visible_effects);
  EXPECT_FALSE(l.info.uses_recursion);
}

TEST(Lowering, MalformedInstructionsAreNamed) {
  const struct { const char* code; const char* part; } cases[] = {
      {"  .reg .b32 %a;\n  .reg .pred %p;\n  add.u32 %a, %a, %p;\n", "line 7"},
      {"  .reg .b32 %a;\n  .reg .b16 %b;\n  mov.u32 %b, %a;\n", "line 7"},
      {"  bar.sync 0, 4;\n", "bar.sync 0, 4"},
      {"  bar.arrive 0, 4;\n", "bar.arrive"},
      {"  .reg .b64 %a;\n  .reg .b32 %v;\n  st.const.u32 [%a], %v;\n", "constant memory"},
      {"  .reg .b64 %a;\n  .reg .b32 %v;\n  ld.global.v2.u32 %v, [%a];\n", "vector"},
  };
  for (const auto& c : cases) {
    const Lowered l(kernel(".param .u64 p", c.code));
    EXPECT_FALSE(l.f) << c.code;
    EXPECT_NE(l.error.detail.find(c.part), std::string::npos) << l.error.detail;
    EXPECT_TRUE(l.error.code == GW_ERROR_INVALID_PTX || l.error.code == GW_ERROR_NOT_SUPPORTED) << l.error.detail;
  }
}

}  // namespace
