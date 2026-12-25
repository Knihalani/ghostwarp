// Joint kernels: the IR of several kernels merged into one, against the kernels one after the other.
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Verifier.h>
#include <llvm/Linker/Linker.h>
#include <llvm/Support/raw_ostream.h>

#include "planner/joint.h"
#include "support/gw_test.h"
#include "support/mini_jit.h"
#include "support/reference.h"
#include "support/samples.h"

using namespace gw;
using planner::JointSpec;

namespace {

// Text of the joint module; empty if the parts cannot be joined that way.
std::string join(const std::vector<std::string>& texts, const std::vector<std::string>& names, const JointSpec& spec, KernelInfo* info) {
  llvm::LLVMContext ctx;
  auto m = gwt::parse_ir(texts[0], ctx);
  for (size_t i = 1; i < texts.size(); i++) EXPECT_FALSE(llvm::Linker::linkModules(*m, gwt::parse_ir(texts[i], ctx)));
  std::vector<llvm::Function*> f;
  for (const std::string& n : names) f.push_back(m->getFunction(n));
  if (planner::build_joint(*m, f, spec, info) != GW_OK) return "";
  std::string text, problems;
  llvm::raw_string_ostream why(problems), out(text);
  EXPECT_FALSE(llvm::verifyModule(*m, &why)) << why.str();
  for (llvm::Function* g : f) if (g->use_empty()) g->setLinkage(llvm::GlobalValue::InternalLinkage);
  m->print(out, nullptr);
  return out.str();
}

std::string renamed(std::string_view ir, const std::string& from, const std::string& to) {
  std::string s(ir);
  const std::string a = "@" + from + "(", b = "@" + to + "(";
  for (size_t at = 0; (at = s.find(a, at)) != s.npos; at += b.size()) s.replace(at, a.size(), b);
  return s;
}

struct SaxpyParams { int32_t n, pad; float *y, *x; float a, tail; };
void put(gwt::Call& c, uint32_t offset, const SaxpyParams& p) { std::memcpy(c.params + offset, &p, 28); }
int slot_at(const KernelInfo& k, uint32_t offset) {
  for (size_t s = 0; s < k.slots.size(); s++) if (k.slots[s].source == Slot::Param && k.slots[s].offset == offset) return int(s);
  return -1;
}

}  // namespace

TEST(Joint, RunsThePartsThreadByThread) {
  KernelInfo one = gwt::saxpy_info(), two = one;
  two.name = "saxpy2";
  JointSpec spec;
  spec.infos = {&one, &two};
  KernelInfo info;
  const std::string ir = join({std::string(gwt::kSaxpyIR), renamed(gwt::kSaxpyIR, "saxpy", "saxpy2")}, {"saxpy", "saxpy2"}, spec, &info);
  ASSERT_FALSE(ir.empty());
  EXPECT_EQ(info.params.size(), one.params.size() * 2);
  EXPECT_EQ(info.params[one.params.size()].offset, spec.param_offset(1));

  constexpr int kThreads = 24, n = 21;
  std::vector<float> x(kThreads), y(kThreads), z(kThreads), want_y, want_z;
  for (int i = 0; i < kThreads; i++) x[size_t(i)] = float(i) * 0.37f, y[size_t(i)] = float(i) - 7, z[size_t(i)] = 1.0f / float(i + 1);
  want_y = y, want_z = z;
  for (size_t i = 0; i < n; i++) want_y[i] = 3.0f * x[i] + want_y[i], want_z[i] = -2.0f * want_y[i] + want_z[i];
  gwt::Call call(3, 8);
  put(call, 0, {n, 0, y.data(), x.data(), 3.0f, 0});
  put(call, spec.param_offset(1), {n, 0, z.data(), y.data(), -2.0f, 0});
  gwt::run_reference(ir, info, call.launch);
  EXPECT_EQ(y, want_y);
  EXPECT_EQ(z, want_z);
}

TEST(Joint, ATemporaryNeverReachesMemory) {
  // t[i] = a * x[i] + 0 is not a saxpy, so the first part reads its own temporary: a store first, then loads and stores of the second and third part.
  static const std::string kFillIR = R"(
define void @fill(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %t = load i64, ptr %params, align 8, !invariant.load !0
  %pv = getelementptr i8, ptr %params, i64 8
  %v = load float, ptr %pv, align 4, !invariant.load !0
  %c = call i32 @gw.ctaid.x()
  %w = call i32 @gw.ntid.x()
  %l = call i32 @gw.tid.x()
  %m = mul i32 %c, %w
  %i = add i32 %m, %l
  %i64 = sext i32 %i to i64
  %off = shl i64 %i64, 2
  %at = add i64 %t, %off
  %p = inttoptr i64 %at to ptr
  store float %v, ptr %p, align 4
  ret void
}
declare i32 @gw.ctaid.x() #0
declare i32 @gw.ntid.x() #0
declare i32 @gw.tid.x() #0
attributes #0 = { nounwind willreturn memory(none) }
!0 = !{}
)";
  KernelInfo fill;
  fill.name = "fill";
  fill.params = {{0, 8, 8, ParamKind::Pointer}, {8, 4, 4, ParamKind::Float}};
  fill.param_bytes = 12;
  fill.slots = {{Slot::Param, ParamKind::Pointer, 8, 0, 0}, {Slot::Param, ParamKind::Float, 4, 1, 8}};
  fill.gid_only = true;
  KernelInfo one = gwt::saxpy_info(), two = one;
  two.name = "saxpy2";
  const uint32_t y_slot = uint32_t(slot_at(one, 8)), x_slot = uint32_t(slot_at(one, 16));
  JointSpec spec;                    // t = v;  t = a x + t;  z = b t + z
  spec.infos = {&fill, &one, &two};
  spec.cell_bytes = {4};
  spec.private_slots = {{0, 0, 0}, {1, y_slot, 0}, {2, x_slot, 0}};
  KernelInfo info;
  const std::string ir = join({kFillIR, std::string(gwt::kSaxpyIR), renamed(gwt::kSaxpyIR, "saxpy", "saxpy2")}, {"fill", "saxpy", "saxpy2"}, spec, &info);
  ASSERT_FALSE(ir.empty());

  constexpr int n = 16;
  std::vector<float> x(n), z(n), want;
  for (int i = 0; i < n; i++) x[size_t(i)] = float(i) * 0.37f, z[size_t(i)] = 1.0f / float(i + 1);
  want = z;
  for (size_t i = 0; i < n; i++) want[i] = -2.0f * (3.0f * x[i] + 0.25f) + want[i];
  gwt::Call call(2, 8);
  float* nowhere = reinterpret_cast<float*>(uintptr_t(64));  // any access would crash
  std::memcpy(call.params, &nowhere, 8);
  const float v = 0.25f;
  std::memcpy(call.params + 8, &v, 4);
  put(call, spec.param_offset(1), {n, 0, nowhere, x.data(), 3.0f, 0});
  put(call, spec.param_offset(2), {n, 0, z.data(), nowhere, -2.0f, 0});
  gwt::run_reference(ir, info, call.launch);
  EXPECT_EQ(z, want);
}

TEST(Joint, RefusesPointersThatAreMoreThanAddresses) {
  static const std::string kLeakIR = R"(
define void @leak(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %t = load i64, ptr %params, align 8, !invariant.load !0
  %p = inttoptr i64 %t to ptr
  store i64 %t, ptr %p, align 8
  ret void
}
!0 = !{}
)";
  KernelInfo leak;
  leak.name = "leak";
  leak.params = {{0, 8, 8, ParamKind::Pointer}};
  leak.param_bytes = 8;
  leak.slots = {{Slot::Param, ParamKind::Pointer, 8, 0, 0}};
  JointSpec spec;
  spec.infos = {&leak};
  spec.cell_bytes = {8};
  spec.private_slots = {{0, 0, 0}};
  KernelInfo info;
  EXPECT_TRUE(join({kLeakIR}, {"leak"}, spec, &info).empty());
  spec.cell_bytes = {4};             // wrong size of a cell
  EXPECT_TRUE(join({kLeakIR}, {"leak"}, spec, &info).empty());
}
