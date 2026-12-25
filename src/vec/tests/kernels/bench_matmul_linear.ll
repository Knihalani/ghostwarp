; matmul(a, b, c, n) as many programs write it: launched along one axis, with  x = i % n, y = i / n
declare i32 @gw.ctaid.x() #1
declare i32 @gw.ntid.x() #1
declare i32 @gw.tid.x() #1
declare float @llvm.fma.f32(float, float, float) #1

define void @k(ptr noalias readonly %params, ptr noalias %shared) #0 {
entry:
  %a.bits = load i64, ptr %params, align 8, !invariant.load !0
  %b.at = getelementptr i8, ptr %params, i64 8
  %b.bits = load i64, ptr %b.at, align 8, !invariant.load !0
  %c.at = getelementptr i8, ptr %params, i64 16
  %c.bits = load i64, ptr %c.at, align 8, !invariant.load !0
  %n.at = getelementptr i8, ptr %params, i64 24
  %n = load i32, ptr %n.at, align 4, !invariant.load !0
  %a = inttoptr i64 %a.bits to ptr
  %b = inttoptr i64 %b.bits to ptr
  %c = inttoptr i64 %c.bits to ptr
  %ctaid = call i32 @gw.ctaid.x()
  %ntid = call i32 @gw.ntid.x()
  %tid = call i32 @gw.tid.x()
  %start = mul i32 %ctaid, %ntid
  %i = add i32 %start, %tid
  %size = mul i32 %n, %n
  %inside = icmp slt i32 %i, %size
  br i1 %inside, label %work, label %leave
work:
  %y = sdiv i32 %i, %n
  %y.start = mul i32 %y, %n
  %x = sub i32 %i, %y.start
  %any = icmp sgt i32 %n, 0
  br i1 %any, label %loop, label %done
loop:
  %k = phi i32 [ 0, %work ], [ %k.next, %loop ]
  %s = phi float [ 0.0, %work ], [ %s.next, %loop ]
  %a.i = add nsw i32 %y.start, %k
  %a.wide = sext i32 %a.i to i64
  %a.p = getelementptr float, ptr %a, i64 %a.wide
  %a.v = load float, ptr %a.p, align 4
  %b.row = mul nsw i32 %k, %n
  %b.i = add nsw i32 %b.row, %x
  %b.wide = sext i32 %b.i to i64
  %b.p = getelementptr float, ptr %b, i64 %b.wide
  %b.v = load float, ptr %b.p, align 4
  %s.next = call float @llvm.fma.f32(float %a.v, float %b.v, float %s)
  %k.next = add nuw nsw i32 %k, 1
  %again = icmp slt i32 %k.next, %n
  br i1 %again, label %loop, label %done
done:
  %sum = phi float [ 0.0, %work ], [ %s.next, %loop ]
  %i.wide = sext i32 %i to i64
  %c.p = getelementptr float, ptr %c, i64 %i.wide
  store float %sum, ptr %c.p, align 4
  br label %leave
leave:
  ret void
}
attributes #0 = { nounwind }
attributes #1 = { nounwind willreturn memory(none) }
!0 = !{}
