
define void @k(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 12
  %4 = getelementptr inbounds i8, ptr %0, i64 16
  %5 = getelementptr inbounds i8, ptr %0, i64 20
  %6 = getelementptr inbounds i8, ptr %0, i64 24
  %7 = getelementptr inbounds i8, ptr %0, i64 28
  %8 = load i32, ptr %2, align 4, !invariant.load !0
  %9 = load i32, ptr %3, align 4, !invariant.load !0
  %10 = call i32 @gw.ctaid.x()
  %11 = call i32 @gw.ntid.x()
  %12 = call i32 @gw.tid.x()
  %13 = mul i32 %10, %11
  %14 = add i32 %13, %12
  %15 = call i32 @gw.ctaid.y()
  %16 = call i32 @gw.ntid.y()
  %17 = call i32 @gw.tid.y()
  %18 = mul i32 %15, %16
  %19 = add i32 %18, %17
  %20 = icmp sge i32 %14, %8
  %21 = icmp sge i32 %19, %9
  %22 = or i1 %20, %21
  br i1 %22, label %L, label %ft

ft:                                               ; preds = %entry
  %23 = load i32, ptr %7, align 4, !invariant.load !0
  %24 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %24 to ptr
  %25 = icmp slt i32 %23, 1
  br i1 %25, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %26 = load float, ptr %6, align 4, !invariant.load !0
  %27 = load float, ptr %5, align 4, !invariant.load !0
  %28 = load float, ptr %4, align 4, !invariant.load !0
  %29 = sitofp i32 %14 to float
  %30 = call float @llvm.fma.f32(float %29, float %26, float %28)
  %31 = sitofp i32 %19 to float
  %32 = call float @llvm.fma.f32(float %31, float %26, float %27)
  br label %L2

L2:                                               ; preds = %L2, %ft3
  %.08 = phi i32 [ 0, %ft3 ], [ %37, %L2 ]
  %.07 = phi float [ 0.000000e+00, %ft3 ], [ %39, %L2 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %38, %L2 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %36, %L2 ]
  %.0 = phi float [ 0.000000e+00, %ft3 ], [ %34, %L2 ]
  %33 = fsub float %.06, %.07
  %34 = fadd float %30, %33
  %35 = fadd float %.0, %.0
  %36 = call float @llvm.fma.f32(float %35, float %.05, float %32)
  %37 = add i32 %.08, 1
  %38 = fmul float %34, %34
  %39 = fmul float %36, %36
  %40 = call float @llvm.fma.f32(float %34, float %34, float %39)
  %41 = fcmp olt float %40, 4.000000e+00
  %42 = icmp slt i32 %37, %23
  %43 = and i1 %41, %42
  br i1 %43, label %L2, label %ft4

ft4:                                              ; preds = %L2
  br label %L1

L1:                                               ; preds = %ft4, %ft
  %.1 = phi i32 [ 0, %ft ], [ %37, %ft4 ]
  %44 = icmp eq i32 %.1, %23
  %45 = trunc i32 %.1 to i16
  %46 = xor i16 %45, -1
  %47 = select i1 %44, i16 0, i16 %46
  %48 = mul i32 %19, %8
  %49 = add i32 %48, %14
  %50 = sext i32 %49 to i64
  %51 = add i64 %24, %50
  %52 = getelementptr i8, ptr %root, i64 %50
  %53 = trunc i16 %47 to i8
  store i8 %53, ptr %52, align 1
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

declare i32 @gw.ctaid.x() #1

declare i32 @gw.ntid.x() #1

declare i32 @gw.tid.x() #1

declare i32 @gw.ctaid.y() #1

declare i32 @gw.ntid.y() #1

declare i32 @gw.tid.y() #1

declare float @llvm.fma.f32(float, float, float) #2

attributes #0 = { nounwind }
attributes #1 = { nounwind willreturn memory(none) }
attributes #2 = { nocallback nofree nosync nounwind speculatable willreturn memory(none) }

!0 = !{}
