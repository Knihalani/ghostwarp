
define void @k(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = load i32, ptr %3, align 4, !invariant.load !0
  %5 = call i32 @gw.ctaid.x()
  %6 = call i32 @gw.ntid.x()
  %7 = call i32 @gw.tid.x()
  %8 = mul i32 %5, %6
  %9 = add i32 %8, %7
  %10 = icmp sge i32 %9, %4
  br i1 %10, label %L, label %ft

ft:                                               ; preds = %entry
  %11 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %11 to ptr
  %12 = load i64, ptr %2, align 8, !invariant.load !0
  %root1 = inttoptr i64 %12 to ptr
  %13 = sext i32 %9 to i64
  %14 = add i64 %11, %13
  %15 = getelementptr i8, ptr %root, i64 %13
  %16 = load i8, ptr %15, align 1
  %17 = zext i8 %16 to i32
  %18 = zext i32 %17 to i64
  %19 = mul i64 %18, 4
  %20 = add i64 %12, %19
  %21 = getelementptr i8, ptr %root1, i64 %19
  %22 = atomicrmw add ptr %21, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

declare i32 @gw.ctaid.x() #1

declare i32 @gw.ntid.x() #1

declare i32 @gw.tid.x() #1

attributes #0 = { nounwind }
attributes #1 = { nounwind willreturn memory(none) }

!0 = !{}
