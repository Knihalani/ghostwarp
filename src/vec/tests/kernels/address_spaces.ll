; p = g % 3 == 0 ? &in[g] : g % 3 == 1 ? &shared[g % 16] : &local[g & 3];   out[4 * g] = isshared(p) + 2 * islocal(p) + 4 * isglobal(p);
; and once more just behind the ends of the shared and of the thread's own memory
declare i32 @gw.tid.x() #0
declare i32 @gw.ntid.x() #0
declare i32 @gw.ctaid.x() #0
declare i1 @gw.isspace.shared(i64) #0
declare i1 @gw.isspace.local(i64) #0
declare i1 @gw.isspace.global(i64) #0

define void @k(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %local = alloca [4 x i32], align 4
  %in.bits = load i64, ptr %params, align 8, !invariant.load !0
  %out.at = getelementptr i8, ptr %params, i64 16
  %out.bits = load i64, ptr %out.at, align 8, !invariant.load !0
  %out = inttoptr i64 %out.bits to ptr
  %tid = call i32 @gw.tid.x()
  %ntid = call i32 @gw.ntid.x()
  %ctaid = call i32 @gw.ctaid.x()
  %start = mul i32 %ctaid, %ntid
  %g = add i32 %start, %tid
  %g.wide = zext i32 %g to i64
  %step = shl i64 %g.wide, 2
  %global.bits = add i64 %in.bits, %step
  %few = and i32 %g, 15
  %few.wide = zext i32 %few to i64
  %few.bytes = shl i64 %few.wide, 2
  %shared.start = ptrtoint ptr %shared to i64
  %shared.bits = add i64 %shared.start, %few.bytes
  %own = and i64 %few.bytes, 15
  %local.start = ptrtoint ptr %local to i64
  %local.bits = add i64 %local.start, %own
  %third = urem i32 %g, 3
  %first = icmp eq i32 %third, 0
  %second = icmp eq i32 %third, 1
  %other = select i1 %second, i64 %shared.bits, i64 %local.bits
  %p = select i1 %first, i64 %global.bits, i64 %other
  %is.shared = call i1 @gw.isspace.shared(i64 %p)
  %is.local = call i1 @gw.isspace.local(i64 %p)
  %is.global = call i1 @gw.isspace.global(i64 %p)
  %a = zext i1 %is.shared to i32
  %b = select i1 %is.local, i32 2, i32 0
  %c = select i1 %is.global, i32 4, i32 0
  %ab = add i32 %a, %b
  %abc = add i32 %ab, %c
  %behind.shared = add i64 %shared.start, 4096
  %past.shared = call i1 @gw.isspace.shared(i64 %behind.shared)
  %behind.local = add i64 %local.start, 16
  %past.local = call i1 @gw.isspace.local(i64 %behind.local)
  %past = or i1 %past.shared, %past.local
  %d = select i1 %past, i32 8, i32 0
  %all = add i32 %abc, %d
  %to = shl i64 %g.wide, 4
  %out.g = getelementptr i8, ptr %out, i64 %to
  store i32 %all, ptr %out.g, align 4
  ret void
}
attributes #0 = { nounwind willreturn memory(none) }
!0 = !{}
