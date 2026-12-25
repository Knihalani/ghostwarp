#include "support/samples.h"

#include <gtest/gtest.h>

#include <cstring>

namespace gwt {
namespace {
gw::Slot param_slot(uint16_t param, uint32_t offset, uint8_t size, gw::ParamKind kind) { return {gw::Slot::Param, kind, size, param, offset}; }
}  // namespace

const std::string_view kSaxpyPtx = R"(.version 7.0
.target sm_70
.address_size 64
.visible .entry saxpy(.param .u32 p0, .param .u64 p1, .param .u64 p2, .param .f32 p3)
{
  .reg .pred %p<2>;
  .reg .b32 %r<6>;
  .reg .b64 %rd<8>;
  .reg .f32 %f<6>;
  ld.param.u32 %r1, [p0];
  ld.param.u64 %rd1, [p1];
  ld.param.u64 %rd2, [p2];
  ld.param.f32 %f1, [p3];
  mov.u32 %r2, %ctaid.x;
  mov.u32 %r3, %ntid.x;
  mov.u32 %r4, %tid.x;
  mad.lo.s32 %r5, %r2, %r3, %r4;
  setp.ge.s32 %p1, %r5, %r1;
  @%p1 bra $L_done;
  cvta.to.global.u64 %rd3, %rd1;
  cvta.to.global.u64 %rd4, %rd2;
  mul.wide.s32 %rd5, %r5, 4;
  add.s64 %rd6, %rd4, %rd5;
  add.s64 %rd7, %rd3, %rd5;
  ld.global.f32 %f2, [%rd6];
  ld.global.f32 %f3, [%rd7];
  mul.rn.f32 %f4, %f1, %f2;
  add.rn.f32 %f5, %f4, %f3;
  st.global.f32 [%rd7], %f5;
$L_done:
  ret;
}
)";

const std::string_view kSaxpyIR = R"(
define void @saxpy(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %n = load i32, ptr %params, align 4, !invariant.load !0
  %py = getelementptr i8, ptr %params, i64 8
  %y = load i64, ptr %py, align 8, !invariant.load !0
  %px = getelementptr i8, ptr %params, i64 16
  %x = load i64, ptr %px, align 8, !invariant.load !0
  %pa = getelementptr i8, ptr %params, i64 24
  %a = load float, ptr %pa, align 4, !invariant.load !0
  %c = call i32 @gw.ctaid.x()
  %w = call i32 @gw.ntid.x()
  %t = call i32 @gw.tid.x()
  %m = mul i32 %c, %w
  %i = add i32 %m, %t
  %in = icmp slt i32 %i, %n
  br i1 %in, label %body, label %done
body:
  %i64 = sext i32 %i to i64
  %off = shl i64 %i64, 2
  %xb = inttoptr i64 %x to ptr
  %yb = inttoptr i64 %y to ptr
  %xp = getelementptr i8, ptr %xb, i64 %off
  %yp = getelementptr i8, ptr %yb, i64 %off
  %xv = load float, ptr %xp, align 4
  %yv = load float, ptr %yp, align 4
  %p = fmul float %a, %xv
  %s = fadd float %p, %yv
  store float %s, ptr %yp, align 4
  br label %done
done:
  ret void
}
declare i32 @gw.ctaid.x() #0
declare i32 @gw.ntid.x() #0
declare i32 @gw.tid.x() #0
attributes #0 = { nounwind willreturn memory(none) }
!0 = !{}
)";

gw::KernelInfo saxpy_info() {
  gw::KernelInfo k;
  k.name = "saxpy";
  k.params = {{0, 4, 4, gw::ParamKind::Int}, {8, 8, 8, gw::ParamKind::Pointer}, {16, 8, 8, gw::ParamKind::Pointer}, {24, 4, 4, gw::ParamKind::Float}};
  k.param_bytes = 28;
  k.slots = {param_slot(0, 0, 4, gw::ParamKind::Int), param_slot(1, 8, 8, gw::ParamKind::Pointer), param_slot(2, 16, 8, gw::ParamKind::Pointer),
             param_slot(3, 24, 4, gw::ParamKind::Float)};
  k.gid_only = k.extent_free = true;
  return k;
}

const std::string_view kBlockSumIR = R"(
define void @blocksum(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %out = load i64, ptr %params, align 8, !invariant.load !0
  %pin = getelementptr i8, ptr %params, i64 8
  %in = load i64, ptr %pin, align 8, !invariant.load !0
  %c = call i32 @gw.ctaid.x()
  %w = call i32 @gw.ntid.x()
  %t = call i32 @gw.tid.x()
  %m = mul i32 %c, %w
  %g = add i32 %m, %t
  %g64 = sext i32 %g to i64
  %goff = shl i64 %g64, 2
  %inb = inttoptr i64 %in to ptr
  %ip = getelementptr i8, ptr %inb, i64 %goff
  %v = load i32, ptr %ip, align 4
  %t64 = zext i32 %t to i64
  %toff = shl i64 %t64, 2
  %sp = getelementptr i8, ptr %shared, i64 %toff
  store i32 %v, ptr %sp, align 4
  call void @gw.barrier(ptr %shared)
  %first = icmp eq i32 %t, 0
  br i1 %first, label %loop, label %done
loop:
  %k = phi i32 [ 0, %entry ], [ %k1, %loop ]
  %s = phi i32 [ 0, %entry ], [ %s1, %loop ]
  %k64 = zext i32 %k to i64
  %koff = shl i64 %k64, 2
  %kp = getelementptr i8, ptr %shared, i64 %koff
  %kv = load i32, ptr %kp, align 4
  %s1 = add i32 %s, %kv
  %k1 = add i32 %k, 1
  %more = icmp ult i32 %k1, %w
  br i1 %more, label %loop, label %store
store:
  %c64 = sext i32 %c to i64
  %coff = shl i64 %c64, 2
  %outb = inttoptr i64 %out to ptr
  %op = getelementptr i8, ptr %outb, i64 %coff
  store i32 %s1, ptr %op, align 4
  br label %done
done:
  ret void
}
declare i32 @gw.ctaid.x() #0
declare i32 @gw.ntid.x() #0
declare i32 @gw.tid.x() #0
declare void @gw.barrier(ptr) #1
attributes #0 = { nounwind willreturn memory(none) }
attributes #1 = { convergent nounwind }
!0 = !{}
)";

gw::KernelInfo blocksum_info() {
  gw::KernelInfo k;
  k.name = "blocksum";
  k.params = {{0, 8, 8, gw::ParamKind::Pointer}, {8, 8, 8, gw::ParamKind::Pointer}};
  k.param_bytes = 16;
  k.slots = {param_slot(0, 0, 8, gw::ParamKind::Pointer), param_slot(1, 8, 8, gw::ParamKind::Pointer)};
  k.static_shared = 256;
  k.uses_barrier = k.uses_shared = true;
  return k;
}

const std::string_view kAffinePtx = R"(.version 7.0
.target sm_70
.address_size 64
.visible .const .align 4 .f32 coef[2] = {0f40200000, 0fBF400000};
.visible .entry affine(.param .align 8 .b8 p0[24])
{
  .reg .pred %p<2>;
  .reg .b32 %r<6>;
  .reg .b64 %rd<8>;
  .reg .f32 %f<6>;
  ld.param.u64 %rd1, [p0];
  ld.param.u64 %rd2, [p0+8];
  ld.param.u32 %r1, [p0+16];
  mov.u32 %r2, %ctaid.x;
  mov.u32 %r3, %ntid.x;
  mov.u32 %r4, %tid.x;
  mad.lo.s32 %r5, %r2, %r3, %r4;
  setp.ge.s32 %p1, %r5, %r1;
  @%p1 bra $L_done;
  cvta.to.global.u64 %rd3, %rd1;
  cvta.to.global.u64 %rd4, %rd2;
  mul.wide.s32 %rd5, %r5, 4;
  add.s64 %rd6, %rd3, %rd5;
  add.s64 %rd7, %rd4, %rd5;
  ld.global.f32 %f1, [%rd6];
  ld.const.f32 %f2, [coef];
  ld.const.f32 %f3, [coef+4];
  mul.rn.f32 %f4, %f1, %f2;
  add.rn.f32 %f5, %f4, %f3;
  st.global.f32 [%rd7], %f5;
$L_done:
  ret;
}
)";

const std::string_view kAffineIR = R"(
@coef = external global [8 x i8], align 4
define void @affine(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %x = load i64, ptr %params, align 8, !invariant.load !0
  %py = getelementptr i8, ptr %params, i64 8
  %y = load i64, ptr %py, align 8, !invariant.load !0
  %pn = getelementptr i8, ptr %params, i64 16
  %n = load i32, ptr %pn, align 4, !invariant.load !0
  %a = load float, ptr @coef, align 4, !invariant.load !0, !gw.const !0
  %b = load float, ptr getelementptr (i8, ptr @coef, i64 4), align 4, !invariant.load !0, !gw.const !0
  %c = call i32 @gw.ctaid.x()
  %w = call i32 @gw.ntid.x()
  %t = call i32 @gw.tid.x()
  %m = mul i32 %c, %w
  %i = add i32 %m, %t
  %in = icmp slt i32 %i, %n
  br i1 %in, label %body, label %done
body:
  %i64 = sext i32 %i to i64
  %off = shl i64 %i64, 2
  %xb = inttoptr i64 %x to ptr
  %yb = inttoptr i64 %y to ptr
  %xp = getelementptr i8, ptr %xb, i64 %off
  %yp = getelementptr i8, ptr %yb, i64 %off
  %xv = load float, ptr %xp, align 4
  %p = fmul float %xv, %a
  %s = fadd float %p, %b
  store float %s, ptr %yp, align 4
  br label %done
done:
  ret void
}
declare i32 @gw.ctaid.x() #0
declare i32 @gw.ntid.x() #0
declare i32 @gw.tid.x() #0
attributes #0 = { nounwind willreturn memory(none) }
!0 = !{}
)";

gw::KernelInfo affine_info() {
  gw::KernelInfo k;
  k.name = "affine";
  k.params = {{0, 24, 8, gw::ParamKind::Bytes}};
  k.param_bytes = 24;
  k.globals = {"coef"};
  k.slots = {param_slot(0, 0, 8, gw::ParamKind::Pointer), param_slot(0, 8, 8, gw::ParamKind::Pointer), param_slot(0, 16, 4, gw::ParamKind::Int),
             {gw::Slot::Const, gw::ParamKind::Float, 4, 0, 0}, {gw::Slot::Const, gw::ParamKind::Float, 4, 0, 4}};
  k.gid_only = k.extent_free = true;
  return k;
}

const std::string_view kTellIR = R"(
@tell_format = external global [8 x i8], align 1
define void @tell(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %args = alloca [8 x i8], align 8
  %n = load i32, ptr %params, align 4, !invariant.load !0
  %c = call i32 @gw.ctaid.x()
  %w = call i32 @gw.ntid.x()
  %t = call i32 @gw.tid.x()
  %m = mul i32 %c, %w
  %i = add i32 %m, %t
  %third = urem i32 %i, 3
  %skip = icmp eq i32 %third, 1
  br i1 %skip, label %done, label %print
print:
  store i32 %i, ptr %args, align 8
  %second = getelementptr i8, ptr %args, i64 4
  store i32 %n, ptr %second, align 4
  %r = call i32 @gw_rt_vprintf(ptr @tell_format, ptr %args)
  br label %done
done:
  ret void
}
declare i32 @gw.ctaid.x() #0
declare i32 @gw.ntid.x() #0
declare i32 @gw.tid.x() #0
declare i32 @gw_rt_vprintf(ptr, ptr) #1
attributes #0 = { nounwind willreturn memory(none) }
attributes #1 = { nounwind }
!0 = !{}
)";

gw::KernelInfo tell_info() {
  gw::KernelInfo k;
  k.name = "tell";
  k.params = {{0, 4, 4, gw::ParamKind::Int}};
  k.param_bytes = 4;
  k.local_bytes = 8;
  k.globals = {"tell_format"};
  k.slots = {param_slot(0, 0, 4, gw::ParamKind::Int)};
  k.host_visible_effects = true;
  k.gid_only = k.extent_free = true;
  return k;
}

const std::string_view kLockedIR = R"(
define void @locked(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %lock = load i64, ptr %params, align 8, !invariant.load !0
  %pc = getelementptr i8, ptr %params, i64 8
  %count = load i64, ptr %pc, align 8, !invariant.load !0
  %l = inttoptr i64 %lock to ptr
  %c = inttoptr i64 %count to ptr
  br label %spin
spin:
  %r = cmpxchg ptr %l, i32 0, i32 1 syncscope("gw.device") monotonic monotonic, align 4
  %old = extractvalue { i32, i1 } %r, 0
  %busy = icmp ne i32 %old, 0
  br i1 %busy, label %spin, label %critical
critical:
  fence syncscope("gw.device") acquire
  %v = load i32, ptr %c, align 4
  %v1 = add i32 %v, 1
  store i32 %v1, ptr %c, align 4
  fence syncscope("gw.device") release
  %x = atomicrmw xchg ptr %l, i32 0 syncscope("gw.device") monotonic, align 4
  ret void
}
!0 = !{}
)";

gw::KernelInfo locked_info() {
  gw::KernelInfo k;
  k.name = "locked";
  k.params = {{0, 8, 8, gw::ParamKind::Pointer}, {8, 8, 8, gw::ParamKind::Pointer}};
  k.param_bytes = 16;
  k.slots = {param_slot(0, 0, 8, gw::ParamKind::Pointer), param_slot(1, 8, 8, gw::ParamKind::Pointer)};
  k.uses_atomics = k.uses_ordered_atomics = k.may_spin = true;
  k.gid_only = k.extent_free = true;
  return k;
}

Call::Call(uint32_t grid, uint32_t block, uint32_t shared) {
  launch.params = params;
  launch.grid[0] = grid;
  launch.block[0] = block;
  launch.nblocks = grid;
  launch.threads_per_block = block;
  launch.shared_bytes = shared;
}
void Call::push(const void* value, size_t bytes, size_t align) {
  used_ = (used_ + align - 1) & ~(align - 1);
  ASSERT_LE(used_ + bytes, sizeof params - 64);
  std::memcpy(params + used_, value, bytes);
  used_ += bytes;
}

Saxpy::Saxpy(uint32_t grid, uint32_t block) {
  const uint32_t threads = grid * block;
  x.resize(threads + 64);
  y.resize(threads + 64);
  for (size_t i = 0; i < x.size(); i++) { x[i] = float(i) * 0.37f - 5.0f; y[i] = 1.0f / float(i + 3); }
  y0 = y;
  std::memset(&params, 0, sizeof params);
  params.n = int32_t(threads) - 5;
  params.y = y.data();
  params.x = x.data();
  params.a = 1.7f;
  launch.params = &params;
  launch.grid[0] = grid;
  launch.block[0] = block;
  launch.nblocks = grid;
  launch.threads_per_block = block;
}

void Saxpy::expect_done() const {
  for (size_t i = 0; i < y.size(); i++) {
    volatile float p = params.a * x[i];
    const float want = int64_t(i) < params.n ? p + y0[i] : y0[i];
    ASSERT_EQ(std::memcmp(&want, &y[i], 4), 0) << "element " << i << ": " << y[i] << " instead of " << want;
  }
}

}  // namespace gwt
