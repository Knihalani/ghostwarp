; if (in[g] & 1) out[atomicAdd(&cnt[0], 1 + (g & 3))] = g;   with g the global id along x
declare i32 @gw.tid.x() #0
declare i32 @gw.ntid.x() #0
declare i32 @gw.ctaid.x() #0

define void @k(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %in.bits = load i64, ptr %params, align 8, !invariant.load !0
  %out.at = getelementptr i8, ptr %params, i64 16
  %out.bits = load i64, ptr %out.at, align 8, !invariant.load !0
  %cnt.at = getelementptr i8, ptr %params, i64 32
  %cnt.bits = load i64, ptr %cnt.at, align 8, !invariant.load !0
  %in = inttoptr i64 %in.bits to ptr
  %out = inttoptr i64 %out.bits to ptr
  %cnt = inttoptr i64 %cnt.bits to ptr
  %tid = call i32 @gw.tid.x()
  %ntid = call i32 @gw.ntid.x()
  %ctaid = call i32 @gw.ctaid.x()
  %start = mul i32 %ctaid, %ntid
  %g = add i32 %start, %tid
  %g.wide = zext i32 %g to i64
  %from = shl i64 %g.wide, 2
  %in.g = getelementptr i8, ptr %in, i64 %from
  %x = load i32, ptr %in.g, align 4
  %bit = and i32 %x, 1
  %odd = icmp ne i32 %bit, 0
  br i1 %odd, label %append, label %done
append:
  %low = and i32 %g, 3
  %n = add i32 %low, 1
  %i = atomicrmw add ptr %cnt, i32 %n syncscope("gw.device") monotonic, align 4
  %i.wide = zext i32 %i to i64
  %to = shl i64 %i.wide, 2
  %out.i = getelementptr i8, ptr %out, i64 %to
  store i32 %g, ptr %out.i, align 4
  br label %done
done:
  ret void
}
attributes #0 = { nounwind willreturn memory(none) }
!0 = !{}
