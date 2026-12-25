// canonical_test.cpp - canonicalise(), verify_canonical() on hand-written IR in the form after lowering.
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/raw_ostream.h>

#include <cstring>

#include "jit/canonical.h"
#include "support/gw_test.h"
#include "support/mini_jit.h"
#include "support/reference.h"
#include "support/samples.h"

using namespace gw;

namespace {

const std::string kDeclarations = R"(
declare i32 @gw.tid.x()
declare i32 @gw.tid.y()
declare i32 @gw.ntid.x()
declare i32 @gw.ntid.y()
declare i32 @gw.ctaid.x()
declare i32 @gw.ctaid.y()
declare i32 @gw.nctaid.x()
declare i32 @gw.laneid()
declare void @gw.barrier(ptr)
declare void @gw.trap()
declare void @gw.exit()
declare i1 @gw.isspace.shared(i64)
declare i1 @gw.isspace.global(i64)
declare i32 @gw_rt_vprintf(ptr, ptr)
declare float @llvm.sqrt.f32(float)
)";

struct Result {
  llvm::LLVMContext ctx;
  std::unique_ptr<llvm::Module> m;
  KernelInfo info;
  llvm::Function* f = nullptr;
  std::string text() const { std::string s; llvm::raw_string_ostream os(s); f->print(os); return os.str(); }
  bool has(const std::string& what) const { return text().find(what) != std::string::npos; }
  unsigned count(unsigned opcode) const { unsigned n = 0; for (auto& i : llvm::instructions(*f)) n += i.getOpcode() == opcode; return n; }
};

KernelInfo info_with_params(std::vector<ParamInfo> params) {
  KernelInfo k;
  k.name = "k";
  k.params = std::move(params);
  return k;
}
const std::vector<ParamInfo> kTwoPointersAndInt = {{0, 8, 8, ParamKind::UInt}, {8, 8, 8, ParamKind::UInt}, {16, 4, 4, ParamKind::UInt}};

std::unique_ptr<Result> canonical(const std::string& body, KernelInfo info = info_with_params(kTwoPointersAndInt)) {
  auto r = std::make_unique<Result>();
  r->m = gwt::parse_ir(body + kDeclarations, r->ctx);
  r->info = std::move(info);
  auto f = jit::canonicalise(*r->m, &r->info);
  if (!f.ok()) { ADD_FAILURE() << f.error().detail; return r; }
  r->f = *f;
  const char* wrong = jit::verify_canonical(*r->f, r->info);
  EXPECT_EQ(wrong, nullptr) << wrong << "\n" << r->text();
  return r;
}
std::string print(const llvm::Module& m) { std::string s; llvm::raw_string_ostream os(s); m.print(os, nullptr); return os.str(); }

}  // namespace

TEST(Canonical, SamplesComeBackUnchangedAndWithTheSameFacts) {
  struct Sample { std::string_view ir; KernelInfo info; };
  const Sample samples[] = {{gwt::kSaxpyIR, gwt::saxpy_info()}, {gwt::kBlockSumIR, gwt::blocksum_info()}, {gwt::kAffineIR, gwt::affine_info()},
                            {gwt::kTellIR, gwt::tell_info()}, {gwt::kLockedIR, gwt::locked_info()}};
  for (const Sample& s : samples) {
    SCOPED_TRACE(s.info.name);
    llvm::LLVMContext ctx;
    auto m = gwt::parse_ir(s.ir, ctx);
    KernelInfo info = s.info;
    auto f = jit::canonicalise(*m, &info);
    ASSERT_TRUE(f.ok()) << f.error().detail;
    EXPECT_EQ(jit::verify_canonical(**f, info), nullptr) << jit::verify_canonical(**f, info) << print(*m);
    EXPECT_EQ(info.globals, s.info.globals);
    ASSERT_EQ(info.slots.size(), s.info.slots.size());
    for (size_t i = 0; i < info.slots.size(); i++) {
      EXPECT_EQ(info.slots[i].source, s.info.slots[i].source);
      EXPECT_EQ(info.slots[i].index, s.info.slots[i].index);
      EXPECT_EQ(info.slots[i].offset, s.info.slots[i].offset);
      EXPECT_EQ(info.slots[i].size, s.info.slots[i].size);
      EXPECT_EQ(info.slots[i].kind == ParamKind::Pointer, s.info.slots[i].kind == ParamKind::Pointer) << i;
    }
    EXPECT_EQ(info.uses_barrier, s.info.uses_barrier);
    EXPECT_EQ(info.uses_shared, s.info.uses_shared);
    EXPECT_EQ(info.uses_warp_ops, s.info.uses_warp_ops);
    EXPECT_EQ(info.uses_atomics, s.info.uses_atomics);
    EXPECT_EQ(info.uses_ordered_atomics, s.info.uses_ordered_atomics);
    EXPECT_EQ(info.may_spin, s.info.may_spin);
    EXPECT_EQ(info.host_visible_effects, s.info.host_visible_effects);
    EXPECT_EQ(info.gid_only, s.info.gid_only);
    EXPECT_EQ(info.extent_free, s.info.extent_free);
    EXPECT_EQ(info.local_bytes, s.info.local_bytes);
    // Idempotent: a second pass changes neither the code nor the facts.
    const std::string once = print(*m);
    const std::vector<Slot> slots = info.slots;
    ASSERT_TRUE(jit::canonicalise(*m, &info).ok());
    EXPECT_EQ(once, print(*m));
    EXPECT_EQ(slots, info.slots);
  }
}

// Registers as allocas, a device function called twice, addresses as integers: what lowering produces.
TEST(Canonical, InlinesPromotesAndRebuildsAddresses) {
  auto r = canonical(R"(
define internal void @scale(ptr %shared, ptr %ret0, ptr %arg0) {
  %v = load float, ptr %arg0
  %w = fmul float %v, 3.0
  store float %w, ptr %ret0
  ret void
}
define void @k(ptr %params, ptr %shared) {
  %x = alloca i64
  %y = alloca i64
  %i = alloca i32
  %f = alloca float
  %g = alloca float
  %p0 = load i64, ptr %params
  store i64 %p0, ptr %x
  %q1 = getelementptr i8, ptr %params, i64 8
  %p1 = load i64, ptr %q1
  store i64 %p1, ptr %y
  %t = call i32 @gw.tid.x()
  %c = call i32 @gw.ctaid.x()
  %n = call i32 @gw.ntid.x()
  %m = mul i32 %c, %n
  %g0 = add i32 %m, %t
  store i32 %g0, ptr %i
  %i1 = load i32, ptr %i
  %i2 = sext i32 %i1 to i64
  %i3 = shl i64 %i2, 2
  %x1 = load i64, ptr %x
  %a1 = add i64 %i3, %x1
  %a2 = add i64 %a1, 16
  %a3 = inttoptr i64 %a2 to ptr
  %v = load float, ptr %a3
  store float %v, ptr %f
  call void @scale(ptr %shared, ptr %g, ptr %f)
  call void @scale(ptr %shared, ptr %f, ptr %g)
  %y1 = load i64, ptr %y
  %b1 = add i64 %y1, %i3
  %b2 = inttoptr i64 %b1 to ptr
  %w = load float, ptr %f
  store float %w, ptr %b2
  ret void
})");
  ASSERT_NE(r->f, nullptr);
  EXPECT_EQ(r->count(llvm::Instruction::Alloca), 0u);
  EXPECT_FALSE(r->info.uses_recursion);
  EXPECT_TRUE(r->info.gid_only);
  EXPECT_TRUE(r->info.extent_free);
  ASSERT_EQ(r->info.slots.size(), 2u);
  EXPECT_EQ(r->info.slots[0].kind, ParamKind::Pointer);
  EXPECT_EQ(r->info.slots[1].kind, ParamKind::Pointer);
  // Every access is a chain of geps on inttoptr(slot).
  for (auto& i : llvm::instructions(*r->f)) {
    if (auto* c = llvm::dyn_cast<llvm::IntToPtrInst>(&i)) EXPECT_TRUE(llvm::isa<llvm::LoadInst>(c->getOperand(0))) << r->text();
  }
  EXPECT_EQ(r->count(llvm::Instruction::FMul), 2u);
}

// nvcc strength-reduces array walks to pointers that advance: the root must still be visible.
TEST(Canonical, PointerLoopsBecomeOffsetLoops) {
  auto r = canonical(R"(
define void @k(ptr %params, ptr %shared) {
entry:
  %x = load i64, ptr %params
  %q1 = getelementptr i8, ptr %params, i64 8
  %y = load i64, ptr %q1
  %q2 = getelementptr i8, ptr %params, i64 16
  %n = load i32, ptr %q2
  %n64 = sext i32 %n to i64
  %bytes = shl i64 %n64, 2
  %end = add i64 %x, %bytes
  br label %loop
loop:
  %p = phi i64 [ %x, %entry ], [ %p1, %loop ]
  %s = phi float [ 0.0, %entry ], [ %s1, %loop ]
  %a = inttoptr i64 %p to ptr
  %v = load float, ptr %a
  %s1 = fadd float %s, %v
  %p1 = add i64 %p, 4
  %done = icmp eq i64 %p1, %end
  br i1 %done, label %out, label %loop
out:
  %t = call i32 @gw.tid.x()
  %t64 = zext i32 %t to i64
  %to = shl i64 %t64, 2
  %b = add i64 %y, %to
  %bp = inttoptr i64 %b to ptr
  store float %s1, ptr %bp
  ret void
})");
  ASSERT_NE(r->f, nullptr);
  for (auto& i : llvm::instructions(*r->f)) {
    if (auto* c = llvm::dyn_cast<llvm::IntToPtrInst>(&i)) EXPECT_TRUE(llvm::isa<llvm::LoadInst>(c->getOperand(0))) << r->text();
  }
  EXPECT_FALSE(r->info.may_spin);
  EXPECT_FALSE(r->info.gid_only);  // tid alone
  EXPECT_EQ(r->info.slots[0].kind, ParamKind::Pointer);
  EXPECT_NE(r->info.slots[2].kind, ParamKind::Pointer);
}

// base + n with two 64-bit slots: the one that is known to be a pointer from elsewhere wins; without evidence there is no root.
TEST(Canonical, AmbiguousSumsNeedEvidence) {
  const std::string head = R"(
define void @k(ptr %params, ptr %shared) {
  %x = load i64, ptr %params
  %q1 = getelementptr i8, ptr %params, i64 8
  %n = load i64, ptr %q1
  %s = add i64 %x, %n
  %p = inttoptr i64 %s to ptr
  store i32 1, ptr %p
)";
  auto unknown = canonical(head + "  ret void\n}", info_with_params({{0, 8, 8, ParamKind::UInt}, {8, 8, 8, ParamKind::UInt}}));
  EXPECT_NE(unknown->info.slots[0].kind, ParamKind::Pointer);
  EXPECT_NE(unknown->info.slots[1].kind, ParamKind::Pointer);
  auto other = canonical(head + "  %p2 = inttoptr i64 %x to ptr\n  store i32 2, ptr %p2\n  ret void\n}", info_with_params({{0, 8, 8, ParamKind::UInt}, {8, 8, 8, ParamKind::UInt}}));
  EXPECT_EQ(other->info.slots[0].kind, ParamKind::Pointer);
  EXPECT_NE(other->info.slots[1].kind, ParamKind::Pointer);
  auto declared = canonical(head + "  ret void\n}", info_with_params({{0, 8, 8, ParamKind::Pointer}, {8, 8, 8, ParamKind::UInt}}));
  EXPECT_EQ(declared->info.slots[0].kind, ParamKind::Pointer);
  EXPECT_NE(declared->info.slots[1].kind, ParamKind::Pointer);
}

// Private arrays addressed through integers are promoted; what survives is in the entry block and counted.
TEST(Canonical, PrivateArrays) {
  auto r = canonical(R"(
define void @k(ptr %params, ptr %shared) {
  %depot = alloca [64 x i8], align 16
  %d = ptrtoint ptr %depot to i64
  %d8 = add i64 %d, 8
  %d8p = inttoptr i64 %d8 to ptr
  store i32 7, ptr %d8p
  %again = add i64 %d, 8
  %againp = inttoptr i64 %again to ptr
  %v = load i32, ptr %againp
  %x = load i64, ptr %params
  %xp = inttoptr i64 %x to ptr
  store i32 %v, ptr %xp
  ret void
})");
  EXPECT_EQ(r->count(llvm::Instruction::Alloca), 0u) << r->text();
  EXPECT_EQ(r->info.local_bytes, 0u);
  EXPECT_TRUE(r->has("store i32 7")) << r->text();
}

TEST(Canonical, DenormalsAreFlushedByIdentitiesUnderFtzOnly) {
  const std::string body = R"(
define void @k(ptr %params, ptr %shared) {
  %x = load i64, ptr %params
  %p = inttoptr i64 %x to ptr
  %v = load float, ptr %p
  %w = fmul float %v, 1.0
  store float %w, ptr %p
  %p2 = getelementptr i8, ptr %p, i64 4
  %c = fmul float 0x3730000000000000, 0.5
  store float %c, ptr %p2
  ret void
})";
  for (FtzMode mode : {FtzMode::Ieee, FtzMode::Mxcsr}) {
    KernelInfo info = info_with_params(kTwoPointersAndInt);
    info.ftz = mode;
    auto r = canonical(body, info);
    ASSERT_NE(r->f, nullptr);
    float memory[2] = {1e-41f, 1.0f};
    gwt::Call call(1, 1);
    call.with(&memory[0]);
    auto text = print(*r->m);
    const unsigned saved = __builtin_ia32_stmxcsr();
    // The reference runs under the default mode: whatever it flushes, the IR flushes explicitly.
    gwt::run_reference(text, r->info, call.launch);
    __builtin_ia32_ldmxcsr(saved);
    if (mode == FtzMode::Ieee) {
      EXPECT_EQ(memory[0], 1e-41f);
      EXPECT_EQ(memory[1], 0x1p-141f);
    } else {
      EXPECT_EQ(memory[0], 0.0f) << r->text();
      EXPECT_EQ(memory[1], 0.0f) << r->text();
    }
  }
}

TEST(Canonical, ContractionIsDecidedOnce) {
  auto r = canonical(R"(
define void @k(ptr %params, ptr %shared) {
  %x = load i64, ptr %params
  %p = inttoptr i64 %x to ptr
  %a = load float, ptr %p
  %p1 = getelementptr i8, ptr %p, i64 4
  %b = load float, ptr %p1
  %m = fmul contract float %a, %b
  %s = fadd contract float %m, %a
  store float %s, ptr %p
  %n = fmul contract float %a, %a
  %d = fsub contract float %b, %n
  store float %d, ptr %p1
  %o = fmul contract float %b, %b
  %e = fadd contract float %o, %b
  %p2 = getelementptr i8, ptr %p, i64 8
  store float %e, ptr %p2
  store volatile float %o, ptr %p2
  %u = fmul float %b, 3.0
  %w = fadd contract float %u, %b
  %p3 = getelementptr i8, ptr %p, i64 12
  store float %w, ptr %p3
  ret void
})");
  EXPECT_EQ(r->count(llvm::Instruction::FMul), 2u) << r->text();  // %o has another use, %u may not be fused
  EXPECT_EQ(r->count(llvm::Instruction::FAdd), 2u) << r->text();
  EXPECT_EQ(r->count(llvm::Instruction::FSub), 0u) << r->text();
  EXPECT_FALSE(r->has("contract"));
}

TEST(Canonical, ExitsTrapsAndSwitches) {
  auto r = canonical(R"(
define internal void @check(ptr %shared, ptr %arg0) {
  %v = load i32, ptr %arg0
  %bad = icmp eq i32 %v, 77
  br i1 %bad, label %stop, label %go
stop:
  call void @gw.exit()
  unreachable
go:
  ret void
}
define void @k(ptr %params, ptr %shared) {
  %r = alloca i32
  %t = call i32 @gw.tid.x()
  store i32 %t, ptr %r
  call void @check(ptr %shared, ptr %r)
  %x = load i64, ptr %params
  %p = inttoptr i64 %x to ptr
  switch i32 %t, label %other [ i32 0, label %zero
                                i32 5, label %five ]
zero:
  store i32 100, ptr %p
  br label %done
five:
  store volatile i32 500, ptr %p
  ret void
other:
  %big = icmp ugt i32 %t, 1000
  br i1 %big, label %die, label %done
die:
  call void @gw.trap()
  unreachable
done:
  %v = phi i32 [ 1, %zero ], [ 2, %other ]
  %p1 = getelementptr i8, ptr %p, i64 4
  store volatile i32 %v, ptr %p1
  ret void
})");
  ASSERT_NE(r->f, nullptr);
  EXPECT_TRUE(r->has("gw.trap"));
  EXPECT_FALSE(r->has("gw.exit"));
  EXPECT_EQ(r->count(llvm::Instruction::Ret), 1u);
  EXPECT_EQ(r->count(llvm::Instruction::Switch), 0u);
}

TEST(Canonical, RecursionSurvives) {
  auto r = canonical(R"(
define internal void @fact(ptr %shared, ptr %ret0, ptr %arg0) {
  %n = load i32, ptr %arg0
  %z = icmp eq i32 %n, 0
  br i1 %z, label %base, label %rec
base:
  store i32 1, ptr %ret0
  ret void
rec:
  %a = alloca i32
  %b = alloca i32
  %m = sub i32 %n, 1
  store i32 %m, ptr %a
  call void @fact(ptr %shared, ptr %b, ptr %a)
  %q = load i32, ptr %b
  %s = mul i32 %q, %n
  store i32 %s, ptr %ret0
  ret void
}
define void @k(ptr %params, ptr %shared) {
  %a = alloca i32
  %b = alloca i32
  store i32 5, ptr %a
  call void @fact(ptr %shared, ptr %b, ptr %a)
  %v = load i32, ptr %b
  %x = load i64, ptr %params
  %p = inttoptr i64 %x to ptr
  store i32 %v, ptr %p
  ret void
})");
  ASSERT_NE(r->f, nullptr);
  EXPECT_TRUE(r->info.uses_recursion);
  EXPECT_FALSE(r->info.gid_only);
  int32_t out = 0;
  gwt::Call call(1, 1);
  call.with(&out);
  gwt::run_reference(print(*r->m), r->info, call.launch);
  EXPECT_EQ(out, 120);
}

TEST(Canonical, GlobalIdInAnyOrder) {
  auto r = canonical(R"(
define void @k(ptr %params, ptr %shared) {
  %x = load i64, ptr %params
  %t = call i32 @gw.tid.x()
  %c = call i32 @gw.ctaid.x()
  %n = call i32 @gw.ntid.x()
  %q = getelementptr i8, ptr %params, i64 16
  %k = load i32, ptr %q
  %m = mul i32 %n, %c
  %u = add i32 %m, %k
  %g = add i32 %u, %t
  %ty = call i32 @gw.tid.y()
  %cy = call i32 @gw.ctaid.y()
  %ny = call i32 @gw.ntid.y()
  %tw = zext i32 %ty to i64
  %cw = zext i32 %cy to i64
  %nw = zext i32 %ny to i64
  %mw = mul i64 %cw, %nw
  %gw = add i64 %tw, %mw
  %gn = zext i32 %g to i64
  %i = mul i64 %gw, %gn
  %b = shl i64 %i, 2
  %a = add i64 %b, %x
  %p = inttoptr i64 %a to ptr
  store i32 %g, ptr %p
  ret void
})");
  EXPECT_TRUE(r->info.gid_only) << r->text();
  EXPECT_TRUE(r->info.extent_free) << r->text();
}

TEST(Canonical, SpinningLoopsAreFoundAndOthersAreNot) {
  auto spins = [](const std::string& loop) {
    auto r = canonical(R"(
define void @k(ptr %params, ptr %shared) {
entry:
  %x = load i64, ptr %params
  %q1 = getelementptr i8, ptr %params, i64 8
  %y = load i64, ptr %q1
  %q2 = getelementptr i8, ptr %params, i64 16
  %n = load i32, ptr %q2
  %p = inttoptr i64 %x to ptr
  %o = inttoptr i64 %y to ptr
  br label %loop
)" + loop + "\n  store i32 1, ptr %o\n  ret void\n}");
    return r->info.may_spin;
  };
  EXPECT_TRUE(spins("loop:\n  %v = load volatile i32, ptr %p\n  %z = icmp eq i32 %v, 0\n  br i1 %z, label %loop, label %out\nout:"));
  EXPECT_TRUE(spins("loop:\n  %v = load i32, ptr %p\n  %z = icmp eq i32 %v, 0\n  br i1 %z, label %loop, label %out\nout:"));  // %o may be %p
  EXPECT_TRUE(spins("loop:\n  %v = atomicrmw or ptr %p, i32 0 syncscope(\"gw.device\") monotonic\n  %z = icmp eq i32 %v, 0\n  br i1 %z, label %loop, label %out\nout:"));
  // A bound on the number of iterations.
  EXPECT_FALSE(spins("loop:\n  %i = phi i32 [ 0, %entry ], [ %j, %loop ]\n  %v = load volatile i32, ptr %p\n  %j = add i32 %i, 1\n  %a = icmp eq i32 %v, 0\n"
                     "  %b = icmp slt i32 %j, 100\n  %z = and i1 %a, %b\n  br i1 %z, label %loop, label %out\nout:"));
  // Lock-free update.
  EXPECT_FALSE(spins("loop:\n  %old = phi i32 [ 0, %entry ], [ %seen, %loop ]\n  %new = mul i32 %old, 3\n"
                     "  %r = cmpxchg ptr %p, i32 %old, i32 %new syncscope(\"gw.device\") monotonic monotonic\n  %seen = extractvalue { i32, i1 } %r, 0\n"
                     "  %z = icmp ne i32 %seen, %old\n  br i1 %z, label %loop, label %out\nout:"));
  // Work queue.
  EXPECT_FALSE(spins("loop:\n  %v = atomicrmw add ptr %p, i32 1 syncscope(\"gw.device\") monotonic\n  %z = icmp ult i32 %v, %n\n  br i1 %z, label %loop, label %out\nout:"));
  // All threads meet in every iteration.
  EXPECT_FALSE(spins("loop:\n  call void @gw.barrier(ptr %shared)\n  %v = load i32, ptr %p\n  %z = icmp eq i32 %v, 0\n  br i1 %z, label %loop, label %out\nout:"));
}

TEST(Canonical, RefusesWhatItCannotDo) {
  llvm::LLVMContext ctx;
  auto m = gwt::parse_ir("define void @k(ptr %p, ptr %s) {\n  %f = load ptr, ptr %p\n  call void %f()\n  ret void\n}", ctx);
  KernelInfo info = info_with_params(kTwoPointersAndInt);
  auto f = jit::canonicalise(*m, &info);
  ASSERT_FALSE(f.ok());
  EXPECT_EQ(f.code(), GW_ERROR_NOT_SUPPORTED);
  EXPECT_NE(f.error().detail.find("indirect call"), std::string::npos) << f.error().detail;
  auto forever = gwt::parse_ir("define void @k(ptr %p, ptr %s) {\n  br label %l\nl:\n  br label %l\n}", ctx);
  EXPECT_EQ(jit::canonicalise(*forever, &info).code(), GW_ERROR_NOT_SUPPORTED);
  info.name = "missing";
  EXPECT_EQ(jit::canonicalise(*m, &info).code(), GW_ERROR_NOT_FOUND);
}

TEST(Canonical, VerifierSeesViolations) {
  auto wrong = [](std::string_view ir, const std::string& from, const std::string& to, KernelInfo info) -> std::string {
    std::string text(ir);
    const size_t at = text.find(from);
    if (at == text.npos) return "pattern not found";
    text.replace(at, from.size(), to);
    llvm::LLVMContext ctx;
    auto m = gwt::parse_ir(text, ctx);
    const char* w = jit::verify_canonical(*m->getFunction(info.name), info);
    return w ? w : "";
  };
  EXPECT_EQ(wrong(gwt::kSaxpyIR, "x", "x", gwt::saxpy_info()), "");
  EXPECT_NE(wrong(gwt::kSaxpyIR, "ptr noalias %shared", "ptr %shared", gwt::saxpy_info()), "");
  EXPECT_NE(wrong(gwt::kSaxpyIR, "%a = load float, ptr %pa, align 4, !invariant.load !0", "%a = load float, ptr %pa, align 4", gwt::saxpy_info()), "");
  EXPECT_NE(wrong(gwt::kSaxpyIR, "%p = fmul float", "%again = load i32, ptr %params, align 4, !invariant.load !0\n  %p = fmul float", gwt::saxpy_info()), "");
  EXPECT_NE(wrong(gwt::kBlockSumIR, "@gw.barrier(ptr %shared)", "@gw.barrier(ptr null)", gwt::blocksum_info()), "");
  EXPECT_NE(wrong(gwt::kAffineIR, ", !invariant.load !0, !gw.const !0", ", !gw.const !0", gwt::affine_info()), "");
  KernelInfo missing = gwt::saxpy_info();
  missing.slots.pop_back();
  EXPECT_NE(wrong(gwt::kSaxpyIR, "x", "x", missing), "");
}
