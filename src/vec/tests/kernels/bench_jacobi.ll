
define void @k(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = call i32 @gw.ctaid.x()
  %6 = call i32 @gw.ntid.x()
  %7 = call i32 @gw.tid.x()
  %8 = mul i32 %5, %6
  %9 = add i32 %8, %7
  %10 = icmp slt i32 %9, 1
  br i1 %10, label %L, label %ft

ft:                                               ; preds = %entry
  %11 = load i32, ptr %4, align 4, !invariant.load !0
  %12 = load i32, ptr %3, align 4, !invariant.load !0
  %13 = call i32 @gw.ctaid.y()
  %14 = call i32 @gw.ntid.y()
  %15 = call i32 @gw.tid.y()
  %16 = mul i32 %13, %14
  %17 = add i32 %16, %15
  %18 = add i32 %12, -1
  %19 = icmp slt i32 %9, %18
  %20 = icmp sgt i32 %17, 0
  %21 = add i32 %11, -1
  %22 = icmp slt i32 %17, %21
  %23 = and i1 %19, %22
  %24 = and i1 %23, %20
  %25 = xor i1 %24, true
  br i1 %25, label %L, label %ft2

ft2:                                              ; preds = %ft
  br label %L1

L1:                                               ; preds = %ft2
  %26 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %26 to ptr
  %27 = load i64, ptr %2, align 8, !invariant.load !0
  %root3 = inttoptr i64 %27 to ptr
  %28 = mul i32 %17, %12
  %29 = add i32 %28, %9
  %30 = sext i32 %29 to i64
  %31 = mul i64 %30, 4
  %32 = add i64 %26, %31
  %33 = getelementptr i8, ptr %root, i64 %31
  %34 = getelementptr i8, ptr %33, i64 -4
  %35 = load float, ptr %34, align 4
  %36 = getelementptr i8, ptr %root, i64 %31
  %37 = getelementptr i8, ptr %36, i64 4
  %38 = load float, ptr %37, align 4
  %39 = fadd float %35, %38
  %40 = sub i32 %28, %12
  %41 = add i32 %40, %9
  %42 = sext i32 %41 to i64
  %43 = mul i64 %42, 4
  %44 = add i64 %26, %43
  %45 = getelementptr i8, ptr %root, i64 %43
  %46 = load float, ptr %45, align 4
  %47 = fadd float %39, %46
  %48 = shl i32 %12, 1
  %49 = select i1 true, i32 %48, i32 0
  %50 = add i32 %41, %49
  %51 = sext i32 %50 to i64
  %52 = mul i64 %51, 4
  %53 = add i64 %26, %52
  %54 = getelementptr i8, ptr %root, i64 %52
  %55 = load float, ptr %54, align 4
  %56 = fadd float %47, %55
  %57 = fmul float %56, 2.500000e-01
  %58 = add i64 %27, %31
  %59 = getelementptr i8, ptr %root3, i64 %31
  store float %57, ptr %59, align 4
  br label %L

L:                                                ; preds = %L1, %ft, %entry
  ret void
}

declare i32 @gw.ctaid.x() #1

declare i32 @gw.ntid.x() #1

declare i32 @gw.tid.x() #1

declare i32 @gw.ctaid.y() #1

declare i32 @gw.ntid.y() #1

declare i32 @gw.tid.y() #1

attributes #0 = { nounwind }
attributes #1 = { nounwind willreturn memory(none) }

!0 = !{}
