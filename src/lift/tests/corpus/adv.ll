; ModuleID = 'ptx'
source_filename = "ptx"

; Function Attrs: nounwind
define void @a_square(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = load i32, ptr %3, align 4, !invariant.load !0
  %5 = call i32 @gw.ctaid.y()
  %6 = call i32 @gw.ntid.y()
  %7 = call i32 @gw.tid.y()
  %8 = mul i32 %5, %6
  %9 = add i32 %8, %7
  %10 = call i32 @gw.ctaid.x()
  %11 = call i32 @gw.ntid.x()
  %12 = call i32 @gw.tid.x()
  %13 = mul i32 %10, %11
  %14 = add i32 %13, %12
  %15 = call i32 @llvm.smax.i32(i32 %9, i32 %14)
  %16 = icmp sge i32 %15, %4
  br i1 %16, label %L, label %ft

ft:                                               ; preds = %entry
  %17 = load i64, ptr %2, align 8, !invariant.load !0
  %root8 = inttoptr i64 %17 to ptr
  %18 = icmp slt i32 %4, 1
  br i1 %18, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %19 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %19 to ptr
  %20 = mul i32 %9, %4
  %21 = sext i32 %20 to i64
  %22 = mul i64 %21, 4
  %23 = add i64 %19, %22
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %14, %ft3 ], [ %33, %ft4 ]
  %.06 = phi i32 [ %4, %ft3 ], [ %32, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %31, %ft4 ]
  %.0 = phi i64 [ %23, %ft3 ], [ %34, %ft4 ]
  %24 = inttoptr i64 %.0 to ptr
  %25 = load float, ptr %24, align 4
  %26 = sext i32 %.07 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %19, %27
  %29 = getelementptr i8, ptr %root, i64 %27
  %30 = load float, ptr %29, align 4
  %31 = call float @llvm.fma.f32(float %25, float %30, float %.05)
  %32 = add i32 %.06, -1
  %33 = add i32 %.07, %4
  %34 = add i64 %.0, 4
  %35 = icmp eq i32 %32, 0
  br i1 %35, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %31, %L2 ]
  %36 = mul i32 %9, %4
  %37 = add i32 %36, %14
  %38 = sext i32 %37 to i64
  %39 = mul i64 %38, 4
  %40 = add i64 %17, %39
  %41 = getelementptr i8, ptr %root8, i64 %39
  store float %.1, ptr %41, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ctaid.y() #1

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ntid.y() #1

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.tid.y() #1

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ctaid.x() #1

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ntid.x() #1

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.tid.x() #1

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smax.i32(i32, i32) #2

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.fma.f32(float, float, float) #2

; Function Attrs: nounwind
define void @a_negzero(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = mul i32 %10, %5
  %23 = sext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %20, %24
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %15, %ft3 ], [ %35, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %34, %ft4 ]
  %.05 = phi float [ -0.000000e+00, %ft3 ], [ %33, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %36, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load float, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load float, ptr %31, align 4
  %33 = call float @llvm.fma.f32(float %27, float %32, float %.05)
  %34 = add i32 %.06, -1
  %35 = add i32 %.07, %5
  %36 = add i64 %.0, 4
  %37 = icmp eq i32 %34, 0
  br i1 %37, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ -0.000000e+00, %ft ], [ %33, %L2 ]
  %38 = mul i32 %10, %5
  %39 = add i32 %38, %15
  %40 = sext i32 %39 to i64
  %41 = mul i64 %40, 4
  %42 = add i64 %18, %41
  %43 = getelementptr i8, ptr %root8, i64 %41
  store float %.1, ptr %43, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_dblacc(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root10 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  br i1 %19, label %L1, label %ft4

ft4:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = mul i32 %10, %5
  %23 = sext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %20, %24
  br label %L2

L2:                                               ; preds = %ft5, %ft4
  %.09 = phi i32 [ %15, %ft4 ], [ %37, %ft5 ]
  %.08 = phi i32 [ %5, %ft4 ], [ %36, %ft5 ]
  %.06 = phi i64 [ %25, %ft4 ], [ %38, %ft5 ]
  %.0 = phi double [ 0.000000e+00, %ft4 ], [ %35, %ft5 ]
  %26 = inttoptr i64 %.06 to ptr
  %27 = load float, ptr %26, align 4
  %28 = fpext float %27 to double
  %29 = sext i32 %.09 to i64
  %30 = mul i64 %29, 4
  %31 = add i64 %21, %30
  %32 = getelementptr i8, ptr %root, i64 %30
  %33 = load float, ptr %32, align 4
  %34 = fpext float %33 to double
  %35 = call double @llvm.fma.f64(double %28, double %34, double %.0)
  %36 = add i32 %.08, -1
  %37 = add i32 %.09, %5
  %38 = add i64 %.06, 4
  %39 = icmp eq i32 %36, 0
  br i1 %39, label %L3, label %ft5

ft5:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %40 = fptrunc double %35 to float
  br label %L1

L1:                                               ; preds = %L3, %ft
  %.07 = phi float [ 0.000000e+00, %ft ], [ %40, %L3 ]
  %41 = mul i32 %10, %5
  %42 = add i32 %41, %15
  %43 = sext i32 %42 to i64
  %44 = mul i64 %43, 4
  %45 = add i64 %18, %44
  %46 = getelementptr i8, ptr %root10, i64 %44
  store float %.07, ptr %46, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare double @llvm.fma.f64(double, double, double) #2

; Function Attrs: nounwind
define void @a_syrk_lo(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = load i32, ptr %3, align 4, !invariant.load !0
  %5 = call i32 @gw.ctaid.y()
  %6 = call i32 @gw.ntid.y()
  %7 = call i32 @gw.tid.y()
  %8 = mul i32 %5, %6
  %9 = add i32 %8, %7
  %10 = call i32 @gw.ctaid.x()
  %11 = call i32 @gw.ntid.x()
  %12 = call i32 @gw.tid.x()
  %13 = mul i32 %10, %11
  %14 = add i32 %13, %12
  %15 = icmp sge i32 %9, %4
  %16 = icmp sgt i32 %14, %9
  %17 = or i1 %16, %15
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %4, 1
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %21 = mul i32 %9, %4
  %22 = mul i32 %14, %4
  %23 = sext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %20, %24
  %26 = sext i32 %21 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %20, %27
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %4, %ft3 ], [ %34, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %33, %ft4 ]
  %.05 = phi i64 [ %28, %ft3 ], [ %36, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %35, %ft4 ]
  %29 = inttoptr i64 %.05 to ptr
  %30 = load float, ptr %29, align 4
  %31 = inttoptr i64 %.0 to ptr
  %32 = load float, ptr %31, align 4
  %33 = call float @llvm.fma.f32(float %30, float %32, float %.06)
  %34 = add i32 %.07, -1
  %35 = add i64 %.0, 4
  %36 = add i64 %.05, 4
  %37 = icmp eq i32 %34, 0
  br i1 %37, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %33, %L2 ]
  %38 = mul i32 %9, %4
  %39 = add i32 %38, %14
  %40 = sext i32 %39 to i64
  %41 = mul i64 %40, 4
  %42 = add i64 %18, %41
  %43 = getelementptr i8, ptr %root, i64 %41
  store float %.1, ptr %43, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_trmm(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %1, align 8, !invariant.load !0
  %19 = load i64, ptr %3, align 8, !invariant.load !0
  %root6 = inttoptr i64 %19 to ptr
  %20 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %20 to ptr
  %21 = mul i32 %10, %5
  %22 = add i32 %15, %21
  %23 = add i32 %10, %21
  %24 = sext i32 %23 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %18, %25
  br label %L1

L1:                                               ; preds = %L1, %ft
  %.05 = phi i32 [ %22, %ft ], [ %36, %L1 ]
  %.04 = phi i32 [ %10, %ft ], [ %35, %L1 ]
  %.03 = phi float [ 0.000000e+00, %ft ], [ %34, %L1 ]
  %.0 = phi i64 [ %26, %ft ], [ %37, %L1 ]
  %27 = inttoptr i64 %.0 to ptr
  %28 = load float, ptr %27, align 4
  %29 = sext i32 %.05 to i64
  %30 = mul i64 %29, 4
  %31 = add i64 %20, %30
  %32 = getelementptr i8, ptr %root, i64 %30
  %33 = load float, ptr %32, align 4
  %34 = call float @llvm.fma.f32(float %28, float %33, float %.03)
  %35 = add i32 %.04, 1
  %36 = add i32 %.05, %5
  %37 = add i64 %.0, 4
  %38 = icmp slt i32 %35, %5
  br i1 %38, label %L1, label %ft2

ft2:                                              ; preds = %L1
  %39 = sext i32 %22 to i64
  %40 = mul i64 %39, 4
  %41 = add i64 %19, %40
  %42 = getelementptr i8, ptr %root6, i64 %40
  store float %34, ptr %42, align 4
  br label %L

L:                                                ; preds = %ft2, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_mm_Ct(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %20 to ptr
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %22 = mul i32 %15, %5
  %23 = sext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %21, %24
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %10, %ft3 ], [ %36, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %34, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %33, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %35, %ft4 ]
  %26 = sext i32 %.07 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %20, %27
  %29 = getelementptr i8, ptr %root, i64 %27
  %30 = load float, ptr %29, align 4
  %31 = inttoptr i64 %.0 to ptr
  %32 = load float, ptr %31, align 4
  %33 = call float @llvm.fma.f32(float %30, float %32, float %.05)
  %34 = add i32 %.06, -1
  %35 = add i64 %.0, 4
  %36 = add i32 %.07, %5
  %37 = icmp eq i32 %34, 0
  br i1 %37, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %33, %L2 ]
  %38 = mul i32 %15, %5
  %39 = add i32 %38, %10
  %40 = sext i32 %39 to i64
  %41 = mul i64 %40, 4
  %42 = add i64 %18, %41
  %43 = getelementptr i8, ptr %root8, i64 %41
  store float %.1, ptr %43, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_mm_window(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = getelementptr inbounds i8, ptr %0, i64 32
  %7 = getelementptr inbounds i8, ptr %0, i64 36
  %8 = load i32, ptr %5, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.y()
  %10 = load i32, ptr %6, align 4, !invariant.load !0
  %11 = call i32 @gw.ntid.y()
  %12 = load i32, ptr %7, align 4, !invariant.load !0
  %13 = call i32 @gw.tid.y()
  %14 = mul i32 %9, %11
  %15 = add i32 %14, %13
  %16 = call i32 @gw.ctaid.x()
  %17 = call i32 @gw.ntid.x()
  %18 = call i32 @gw.tid.x()
  %19 = mul i32 %16, %17
  %20 = add i32 %19, %18
  %21 = icmp sge i32 %15, %8
  %22 = icmp sge i32 %20, %10
  %23 = and i1 %21, %22
  %24 = add i32 %12, %8
  %25 = icmp slt i32 %15, %24
  %26 = and i1 %23, %25
  %27 = add i32 %12, %10
  %28 = icmp slt i32 %20, %27
  %29 = and i1 %26, %28
  %30 = xor i1 %29, true
  br i1 %30, label %L, label %ft

ft:                                               ; preds = %entry
  br label %L1

L1:                                               ; preds = %ft
  %31 = load i32, ptr %4, align 4, !invariant.load !0
  %32 = load i64, ptr %3, align 8, !invariant.load !0
  %root = inttoptr i64 %32 to ptr
  %33 = mul i32 %15, %31
  %34 = add i32 %33, %20
  %35 = sext i32 %34 to i64
  %36 = mul i64 %35, 4
  %37 = add i64 %32, %36
  %38 = getelementptr i8, ptr %root, i64 %36
  %39 = load float, ptr %38, align 4
  %40 = icmp slt i32 %31, 6
  br i1 %40, label %L2, label %ft4

ft4:                                              ; preds = %L1
  %41 = load i64, ptr %1, align 8, !invariant.load !0
  %42 = load i64, ptr %2, align 8, !invariant.load !0
  %root9 = inttoptr i64 %42 to ptr
  %43 = add i32 %31, -2
  %44 = mul i32 %31, 3
  %45 = add i32 %20, %44
  %46 = add i32 %33, 3
  %47 = sext i32 %46 to i64
  %48 = mul i64 %47, 4
  %49 = add i64 %41, %48
  br label %L3

L3:                                               ; preds = %L3, %ft4
  %.08 = phi i32 [ %45, %ft4 ], [ %59, %L3 ]
  %.07 = phi i32 [ 3, %ft4 ], [ %58, %L3 ]
  %.06 = phi float [ %39, %ft4 ], [ %57, %L3 ]
  %.0 = phi i64 [ %49, %ft4 ], [ %60, %L3 ]
  %50 = inttoptr i64 %.0 to ptr
  %51 = load float, ptr %50, align 4
  %52 = sext i32 %.08 to i64
  %53 = mul i64 %52, 4
  %54 = add i64 %42, %53
  %55 = getelementptr i8, ptr %root9, i64 %53
  %56 = load float, ptr %55, align 4
  %57 = call float @llvm.fma.f32(float %51, float %56, float %.06)
  %58 = add i32 %.07, 3
  %59 = add i32 %.08, %44
  %60 = add i64 %.0, 12
  %61 = icmp slt i32 %58, %43
  br i1 %61, label %L3, label %ft5

ft5:                                              ; preds = %L3
  br label %L2

L2:                                               ; preds = %ft5, %L1
  %.1 = phi float [ %39, %L1 ], [ %57, %ft5 ]
  %62 = getelementptr i8, ptr %root, i64 %36
  store float %.1, ptr %62, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_mm_const(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = mul i32 %10, %5
  %23 = sext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %20, %24
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %15, %ft3 ], [ %37, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %35, %ft4 ]
  %.05 = phi float [ 2.500000e+00, %ft3 ], [ %34, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %36, %ft4 ]
  %26 = sext i32 %.07 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %21, %27
  %29 = getelementptr i8, ptr %root, i64 %27
  %30 = load float, ptr %29, align 4
  %31 = inttoptr i64 %.0 to ptr
  %32 = load float, ptr %31, align 4
  %33 = fneg float %30
  %34 = call float @llvm.fma.f32(float %33, float %32, float %.05)
  %35 = add i32 %.06, -1
  %36 = add i64 %.0, 4
  %37 = add i32 %.07, %5
  %38 = icmp eq i32 %35, 0
  br i1 %38, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 2.500000e+00, %ft ], [ %34, %L2 ]
  %39 = mul i32 %10, %5
  %40 = add i32 %39, %15
  %41 = sext i32 %40 to i64
  %42 = mul i64 %41, 4
  %43 = add i64 %18, %42
  %44 = getelementptr i8, ptr %root8, i64 %42
  store float %.1, ptr %44, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_mm_batched(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = load i32, ptr %4, align 4, !invariant.load !0
  %7 = load i32, ptr %5, align 4, !invariant.load !0
  %8 = call i32 @gw.ctaid.x()
  %9 = call i32 @gw.ntid.x()
  %10 = call i32 @gw.tid.x()
  %11 = mul i32 %8, %9
  %12 = add i32 %11, %10
  %13 = call i32 @gw.ctaid.y()
  %14 = call i32 @gw.ntid.y()
  %15 = call i32 @gw.tid.y()
  %16 = mul i32 %13, %14
  %17 = add i32 %16, %15
  %18 = icmp eq i32 %6, 0
  %19 = icmp eq i32 %17, -2147483648
  %20 = icmp eq i32 %6, -1
  %21 = and i1 %19, %20
  %22 = or i1 %18, %21
  %23 = select i1 %22, i32 1, i32 %6
  %24 = sdiv i32 %17, %23
  %25 = select i1 %18, i32 -1, i32 %24
  %26 = icmp sge i32 %12, %7
  %27 = icmp sge i32 %25, %6
  %28 = or i1 %26, %27
  br i1 %28, label %L, label %ft

ft:                                               ; preds = %entry
  %29 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %29 to ptr
  %30 = mul i32 %25, %6
  %31 = sub i32 %17, %30
  %32 = icmp slt i32 %6, 1
  br i1 %32, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %33 = load i64, ptr %1, align 8, !invariant.load !0
  %34 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %34 to ptr
  %35 = mul i32 %12, %6
  %36 = add i32 %25, %35
  %37 = mul i32 %36, %6
  %38 = sext i32 %37 to i64
  %39 = mul i64 %38, 4
  %40 = add i64 %33, %39
  %41 = sub i32 %35, %25
  %42 = mul i32 %6, %41
  %43 = add i32 %42, %17
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %43, %ft3 ], [ %54, %ft4 ]
  %.06 = phi i32 [ %6, %ft3 ], [ %52, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %51, %ft4 ]
  %.0 = phi i64 [ %40, %ft3 ], [ %53, %ft4 ]
  %44 = inttoptr i64 %.0 to ptr
  %45 = load float, ptr %44, align 4
  %46 = sext i32 %.07 to i64
  %47 = mul i64 %46, 4
  %48 = add i64 %34, %47
  %49 = getelementptr i8, ptr %root, i64 %47
  %50 = load float, ptr %49, align 4
  %51 = call float @llvm.fma.f32(float %45, float %50, float %.05)
  %52 = add i32 %.06, -1
  %53 = add i64 %.0, 4
  %54 = add i32 %.07, %6
  %55 = icmp eq i32 %52, 0
  br i1 %55, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %51, %L2 ]
  %56 = mul i32 %12, %6
  %57 = add i32 %56, %25
  %58 = mul i32 %57, %6
  %59 = add i32 %58, %31
  %60 = sext i32 %59 to i64
  %61 = mul i64 %60, 4
  %62 = add i64 %29, %61
  %63 = getelementptr i8, ptr %root8, i64 %61
  store float %.1, ptr %63, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_mm_relu(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = mul i32 %10, %5
  %23 = sext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %20, %24
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %15, %ft3 ], [ %35, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %34, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %33, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %36, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load float, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load float, ptr %31, align 4
  %33 = call float @llvm.fma.f32(float %27, float %32, float %.05)
  %34 = add i32 %.06, -1
  %35 = add i32 %.07, %5
  %36 = add i64 %.0, 4
  %37 = icmp eq i32 %34, 0
  br i1 %37, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %33, %L2 ]
  %38 = call float @gw.fmax.f32(float %.1, float 0.000000e+00)
  %39 = mul i32 %10, %5
  %40 = add i32 %39, %15
  %41 = sext i32 %40 to i64
  %42 = mul i64 %41, 4
  %43 = add i64 %18, %42
  %44 = getelementptr i8, ptr %root8, i64 %42
  store float %38, ptr %44, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind willreturn memory(none)
declare float @gw.fmax.f32(float, float) #1

; Function Attrs: nounwind
define void @a_mm_skip0(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root10 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  br i1 %19, label %L1, label %ft4

ft4:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = mul i32 %10, %5
  %23 = sext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %20, %24
  br label %L2

L3:                                               ; preds = %ft6, %L2
  %.07 = phi float [ %.1, %L2 ], [ %38, %ft6 ]
  %26 = add i32 %.08, -1
  %27 = add i32 %.09, %5
  %28 = add i64 %.0, 4
  %29 = icmp eq i32 %26, 0
  br i1 %29, label %L1, label %ft5

ft5:                                              ; preds = %L3
  br label %L2

L2:                                               ; preds = %ft5, %ft4
  %.09 = phi i32 [ %15, %ft4 ], [ %27, %ft5 ]
  %.08 = phi i32 [ %5, %ft4 ], [ %26, %ft5 ]
  %.1 = phi float [ 0.000000e+00, %ft4 ], [ %.07, %ft5 ]
  %.0 = phi i64 [ %25, %ft4 ], [ %28, %ft5 ]
  %30 = inttoptr i64 %.0 to ptr
  %31 = load float, ptr %30, align 4
  %32 = fcmp oeq float %31, 0.000000e+00
  br i1 %32, label %L3, label %ft6

ft6:                                              ; preds = %L2
  %33 = sext i32 %.09 to i64
  %34 = mul i64 %33, 4
  %35 = add i64 %21, %34
  %36 = getelementptr i8, ptr %root, i64 %34
  %37 = load float, ptr %36, align 4
  %38 = call float @llvm.fma.f32(float %31, float %37, float %.1)
  br label %L3

L1:                                               ; preds = %L3, %ft
  %.2 = phi float [ 0.000000e+00, %ft ], [ %.07, %L3 ]
  %39 = mul i32 %10, %5
  %40 = add i32 %39, %15
  %41 = sext i32 %40 to i64
  %42 = mul i64 %41, 4
  %43 = add i64 %18, %42
  %44 = getelementptr i8, ptr %root10, i64 %42
  store float %.2, ptr %44, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_mm_i8(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = mul i32 %10, %5
  %23 = sext i32 %22 to i64
  %24 = add i64 %20, %23
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %15, %ft3 ], [ %36, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %35, %ft4 ]
  %.05 = phi i32 [ 0, %ft3 ], [ %34, %ft4 ]
  %.0 = phi i64 [ %24, %ft3 ], [ %37, %ft4 ]
  %25 = inttoptr i64 %.0 to ptr
  %26 = load i8, ptr %25, align 1
  %27 = sext i8 %26 to i32
  %28 = sext i32 %.07 to i64
  %29 = add i64 %21, %28
  %30 = getelementptr i8, ptr %root, i64 %28
  %31 = load i8, ptr %30, align 1
  %32 = sext i8 %31 to i32
  %33 = mul i32 %32, %27
  %34 = add i32 %33, %.05
  %35 = add i32 %.06, -1
  %36 = add i32 %.07, %5
  %37 = add i64 %.0, 1
  %38 = icmp eq i32 %35, 0
  br i1 %38, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ 0, %ft ], [ %34, %L2 ]
  %39 = mul i32 %10, %5
  %40 = add i32 %39, %15
  %41 = sext i32 %40 to i64
  %42 = mul i64 %41, 4
  %43 = add i64 %18, %42
  %44 = getelementptr i8, ptr %root8, i64 %42
  store i32 %.1, ptr %44, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_mm_isub(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %22 = mul i32 %10, %5
  %23 = mul i32 %15, %5
  %24 = sext i32 %23 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %21, %25
  %27 = sext i32 %22 to i64
  %28 = mul i64 %27, 4
  %29 = add i64 %20, %28
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %5, %ft3 ], [ %36, %ft4 ]
  %.06 = phi i32 [ 77, %ft3 ], [ %35, %ft4 ]
  %.05 = phi i64 [ %29, %ft3 ], [ %38, %ft4 ]
  %.0 = phi i64 [ %26, %ft3 ], [ %37, %ft4 ]
  %30 = inttoptr i64 %.05 to ptr
  %31 = load i32, ptr %30, align 4
  %32 = inttoptr i64 %.0 to ptr
  %33 = load i32, ptr %32, align 4
  %34 = mul i32 %33, %31
  %35 = sub i32 %.06, %34
  %36 = add i32 %.07, -1
  %37 = add i64 %.0, 4
  %38 = add i64 %.05, 4
  %39 = icmp eq i32 %36, 0
  br i1 %39, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ 77, %ft ], [ %35, %L2 ]
  %40 = mul i32 %10, %5
  %41 = add i32 %40, %15
  %42 = sext i32 %41 to i64
  %43 = mul i64 %42, 4
  %44 = add i64 %18, %43
  %45 = getelementptr i8, ptr %root, i64 %43
  store i32 %.1, ptr %45, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_mm_iinc(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = mul i32 %10, %5
  %23 = sext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %20, %24
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %15, %ft3 ], [ %37, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %36, %ft4 ]
  %.05 = phi i32 [ 0, %ft3 ], [ %35, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %38, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load i32, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load i32, ptr %31, align 4
  %33 = mul i32 %32, %27
  %34 = add i32 %33, %.05
  %35 = add i32 %34, 1
  %36 = add i32 %.06, -1
  %37 = add i32 %.07, %5
  %38 = add i64 %.0, 4
  %39 = icmp eq i32 %36, 0
  br i1 %39, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ 0, %ft ], [ %35, %L2 ]
  %40 = mul i32 %10, %5
  %41 = add i32 %40, %15
  %42 = sext i32 %41 to i64
  %43 = mul i64 %42, 4
  %44 = add i64 %18, %43
  %45 = getelementptr i8, ptr %root8, i64 %43
  store i32 %.1, ptr %45, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_minplus(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = mul i32 %10, %5
  %23 = sext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %20, %24
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %15, %ft3 ], [ %36, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %35, %ft4 ]
  %.05 = phi i32 [ 1073741824, %ft3 ], [ %34, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %37, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load i32, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load i32, ptr %31, align 4
  %33 = add i32 %32, %27
  %34 = call i32 @llvm.smin.i32(i32 %33, i32 %.05)
  %35 = add i32 %.06, -1
  %36 = add i32 %.07, %5
  %37 = add i64 %.0, 4
  %38 = icmp eq i32 %35, 0
  br i1 %38, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ 1073741824, %ft ], [ %34, %L2 ]
  %39 = mul i32 %10, %5
  %40 = add i32 %39, %15
  %41 = sext i32 %40 to i64
  %42 = mul i64 %41, 4
  %43 = add i64 %18, %42
  %44 = getelementptr i8, ptr %root8, i64 %42
  store i32 %.1, ptr %44, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smin.i32(i32, i32) #2

; Function Attrs: nounwind
define void @a_wrap32(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = load i32, ptr %4, align 4, !invariant.load !0
  %7 = call i32 @gw.ctaid.y()
  %8 = call i32 @gw.ntid.y()
  %9 = call i32 @gw.tid.y()
  %10 = mul i32 %7, %8
  %11 = add i32 %10, %9
  %12 = call i32 @gw.ctaid.x()
  %13 = call i32 @gw.ntid.x()
  %14 = call i32 @gw.tid.x()
  %15 = mul i32 %12, %13
  %16 = add i32 %15, %14
  %17 = call i32 @llvm.smax.i32(i32 %11, i32 %16)
  %18 = icmp sge i32 %17, %6
  br i1 %18, label %L, label %ft

ft:                                               ; preds = %entry
  %19 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %19 to ptr
  %20 = icmp slt i32 %6, 1
  br i1 %20, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %21 = load i32, ptr %5, align 4, !invariant.load !0
  %22 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %22 to ptr
  %23 = load i64, ptr %2, align 8, !invariant.load !0
  %root7 = inttoptr i64 %23 to ptr
  %24 = mul i32 %11, %21
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %16, %ft3 ], [ %38, %ft4 ]
  %.05 = phi i32 [ 0, %ft3 ], [ %37, %ft4 ]
  %.0 = phi float [ 0.000000e+00, %ft3 ], [ %36, %ft4 ]
  %25 = add i32 %24, %.05
  %26 = zext i32 %25 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %22, %27
  %29 = getelementptr i8, ptr %root, i64 %27
  %30 = load float, ptr %29, align 4
  %31 = sext i32 %.06 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %23, %32
  %34 = getelementptr i8, ptr %root7, i64 %32
  %35 = load float, ptr %34, align 4
  %36 = call float @llvm.fma.f32(float %30, float %35, float %.0)
  %37 = add i32 %.05, 1
  %38 = add i32 %.06, %6
  %39 = icmp eq i32 %6, %37
  br i1 %39, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %36, %L2 ]
  %40 = mul i32 %11, %6
  %41 = add i32 %40, %16
  %42 = sext i32 %41 to i64
  %43 = mul i64 %42, 4
  %44 = add i64 %19, %43
  %45 = getelementptr i8, ptr %root8, i64 %43
  store float %.1, ptr %45, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_gemv_abs(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = load i32, ptr %4, align 4, !invariant.load !0
  %7 = call i32 @gw.ctaid.x()
  %8 = call i32 @gw.ntid.x()
  %9 = call i32 @gw.tid.x()
  %10 = mul i32 %7, %8
  %11 = add i32 %10, %9
  %12 = icmp sge i32 %11, %6
  br i1 %12, label %L, label %ft

ft:                                               ; preds = %entry
  %13 = load i32, ptr %5, align 4, !invariant.load !0
  %14 = load i64, ptr %3, align 8, !invariant.load !0
  %root = inttoptr i64 %14 to ptr
  %15 = icmp slt i32 %13, 1
  br i1 %15, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %16 = load i64, ptr %1, align 8, !invariant.load !0
  %17 = load i64, ptr %2, align 8, !invariant.load !0
  %18 = mul i32 %11, %13
  %19 = sext i32 %18 to i64
  %20 = mul i64 %19, 4
  %21 = add i64 %16, %20
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %13, %ft3 ], [ %28, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %27, %ft4 ]
  %.05 = phi i64 [ %17, %ft3 ], [ %30, %ft4 ]
  %.0 = phi i64 [ %21, %ft3 ], [ %29, %ft4 ]
  %22 = inttoptr i64 %.0 to ptr
  %23 = load float, ptr %22, align 4
  %24 = call float @llvm.fabs.f32(float %23)
  %25 = inttoptr i64 %.05 to ptr
  %26 = load float, ptr %25, align 4
  %27 = call float @llvm.fma.f32(float %24, float %26, float %.06)
  %28 = add i32 %.07, -1
  %29 = add i64 %.0, 4
  %30 = add i64 %.05, 4
  %31 = icmp eq i32 %28, 0
  br i1 %31, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %27, %L2 ]
  %32 = sext i32 %11 to i64
  %33 = mul i64 %32, 4
  %34 = add i64 %14, %33
  %35 = getelementptr i8, ptr %root, i64 %33
  store float %.1, ptr %35, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.fabs.f32(float) #2

; Function Attrs: nounwind
define void @a_gemv_yx(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = load i32, ptr %3, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.x()
  %7 = call i32 @gw.ntid.x()
  %8 = call i32 @gw.tid.x()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = icmp sge i32 %10, %5
  br i1 %11, label %L, label %ft

ft:                                               ; preds = %entry
  %12 = load i32, ptr %4, align 4, !invariant.load !0
  %13 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %13 to ptr
  %14 = icmp slt i32 %12, 1
  br i1 %14, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %15 = load i64, ptr %1, align 8, !invariant.load !0
  %16 = mul i32 %10, %12
  %17 = sext i32 %16 to i64
  %18 = mul i64 %17, 4
  %19 = add i64 %15, %18
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %12, %ft3 ], [ %25, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %24, %ft4 ]
  %.05 = phi i64 [ %13, %ft3 ], [ %27, %ft4 ]
  %.0 = phi i64 [ %19, %ft3 ], [ %26, %ft4 ]
  %20 = inttoptr i64 %.0 to ptr
  %21 = load float, ptr %20, align 4
  %22 = inttoptr i64 %.05 to ptr
  %23 = load float, ptr %22, align 4
  %24 = call float @llvm.fma.f32(float %21, float %23, float %.06)
  %25 = add i32 %.07, -1
  %26 = add i64 %.0, 4
  %27 = add i64 %.05, 4
  %28 = icmp eq i32 %25, 0
  br i1 %28, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %24, %L2 ]
  %29 = add i32 %10, %12
  %30 = sext i32 %29 to i64
  %31 = mul i64 %30, 4
  %32 = add i64 %13, %31
  %33 = getelementptr i8, ptr %root, i64 %31
  store float %.1, ptr %33, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_scan_suffix(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %12 to ptr
  %13 = sext i32 %9 to i64
  %14 = sext i32 %9 to i64
  %15 = mul i64 %14, 4
  %16 = add i64 %11, %15
  br label %L1

L1:                                               ; preds = %L1, %ft
  %.04 = phi i32 [ %9, %ft ], [ %20, %L1 ]
  %.03 = phi float [ 0.000000e+00, %ft ], [ %19, %L1 ]
  %.0 = phi i64 [ %16, %ft ], [ %21, %L1 ]
  %17 = inttoptr i64 %.0 to ptr
  %18 = load float, ptr %17, align 4
  %19 = fadd float %.03, %18
  %20 = add i32 %.04, 1
  %21 = add i64 %.0, 4
  %22 = icmp slt i32 %20, %4
  br i1 %22, label %L1, label %ft2

ft2:                                              ; preds = %L1
  %23 = shl i64 %13, 2
  %24 = select i1 true, i64 %23, i64 0
  %25 = add i64 %12, %24
  %26 = getelementptr i8, ptr %root, i64 %24
  store float %19, ptr %26, align 4
  br label %L

L:                                                ; preds = %ft2, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_scan_w(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.x()
  %7 = call i32 @gw.ntid.x()
  %8 = call i32 @gw.tid.x()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = icmp sge i32 %10, %5
  br i1 %11, label %L, label %ft

ft:                                               ; preds = %entry
  %12 = load i64, ptr %3, align 8, !invariant.load !0
  %root = inttoptr i64 %12 to ptr
  %13 = icmp slt i32 %10, 0
  br i1 %13, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %14 = load i64, ptr %1, align 8, !invariant.load !0
  %15 = load i64, ptr %2, align 8, !invariant.load !0
  %16 = add i32 %10, 1
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %16, %ft3 ], [ %22, %ft4 ]
  %.06 = phi float [ 1.000000e+00, %ft3 ], [ %21, %ft4 ]
  %.05 = phi i64 [ %15, %ft3 ], [ %24, %ft4 ]
  %.0 = phi i64 [ %14, %ft3 ], [ %23, %ft4 ]
  %17 = inttoptr i64 %.0 to ptr
  %18 = load float, ptr %17, align 4
  %19 = inttoptr i64 %.05 to ptr
  %20 = load float, ptr %19, align 4
  %21 = call float @llvm.fma.f32(float %18, float %20, float %.06)
  %22 = add i32 %.07, -1
  %23 = add i64 %.0, 4
  %24 = add i64 %.05, 4
  %25 = icmp eq i32 %22, 0
  br i1 %25, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 1.000000e+00, %ft ], [ %21, %L2 ]
  %26 = sext i32 %10 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %12, %27
  %29 = getelementptr i8, ptr %root, i64 %27
  store float %.1, ptr %29, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_scan_decay(ptr noalias readonly %0, ptr %shared) #0 {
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
  %11 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %11 to ptr
  %12 = icmp slt i32 %9, 0
  br i1 %12, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %13 = load i64, ptr %1, align 8, !invariant.load !0
  %14 = add i32 %9, 1
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %14, %ft3 ], [ %18, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %17, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %19, %ft4 ]
  %15 = inttoptr i64 %.0 to ptr
  %16 = load float, ptr %15, align 4
  %17 = call float @llvm.fma.f32(float %.05, float 7.500000e-01, float %16)
  %18 = add i32 %.06, -1
  %19 = add i64 %.0, 4
  %20 = icmp eq i32 %18, 0
  br i1 %20, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %17, %L2 ]
  %21 = sext i32 %9 to i64
  %22 = mul i64 %21, 4
  %23 = add i64 %11, %22
  %24 = getelementptr i8, ptr %root, i64 %22
  store float %.1, ptr %24, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_scan_back(ptr noalias readonly %0, ptr %shared) #0 {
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
  %11 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %11 to ptr
  %12 = icmp slt i32 %9, 0
  br i1 %12, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %13 = load i64, ptr %1, align 8, !invariant.load !0
  %14 = add i32 %9, 1
  %15 = zext i32 %9 to i64
  %16 = mul i64 %15, 4
  %17 = add i64 %13, %16
  br label %L2

L2:                                               ; preds = %L2, %ft3
  %.06 = phi i32 [ %14, %ft3 ], [ %21, %L2 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %20, %L2 ]
  %.0 = phi i64 [ %17, %ft3 ], [ %22, %L2 ]
  %18 = inttoptr i64 %.0 to ptr
  %19 = load float, ptr %18, align 4
  %20 = fadd float %.05, %19
  %21 = add i32 %.06, -1
  %22 = add i64 %.0, -4
  %23 = icmp sgt i32 %21, 0
  br i1 %23, label %L2, label %ft4

ft4:                                              ; preds = %L2
  br label %L1

L1:                                               ; preds = %ft4, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %20, %ft4 ]
  %24 = sext i32 %9 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %11, %25
  %27 = getelementptr i8, ptr %root, i64 %25
  store float %.1, ptr %27, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_scan_dep(ptr noalias readonly %0, ptr %shared) #0 {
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
  %11 = load i64, ptr %2, align 8, !invariant.load !0
  %root7 = inttoptr i64 %11 to ptr
  %12 = icmp slt i32 %9, 0
  br i1 %12, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %13 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %13 to ptr
  %14 = zext i32 %9 to i64
  %15 = mul i64 %14, 4
  %16 = add i64 %13, %15
  %17 = getelementptr i8, ptr %root, i64 %15
  %18 = load float, ptr %17, align 4
  %19 = add i32 %9, 1
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %19, %ft3 ], [ %24, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %23, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %25, %ft4 ]
  %20 = inttoptr i64 %.0 to ptr
  %21 = load float, ptr %20, align 4
  %22 = fsub float %21, %18
  %23 = fadd float %.05, %22
  %24 = add i32 %.06, -1
  %25 = add i64 %.0, 4
  %26 = icmp eq i32 %24, 0
  br i1 %26, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %23, %L2 ]
  %27 = sext i32 %9 to i64
  %28 = mul i64 %27, 4
  %29 = add i64 %11, %28
  %30 = getelementptr i8, ptr %root7, i64 %28
  store float %.1, ptr %30, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_scan_2(ptr noalias readonly %0, ptr %shared) #0 {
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
  %11 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %11 to ptr
  %12 = icmp slt i32 %9, -1
  br i1 %12, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %13 = load i64, ptr %1, align 8, !invariant.load !0
  %14 = add i32 %9, 2
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %14, %ft3 ], [ %18, %ft4 ]
  %.05 = phi i32 [ 5, %ft3 ], [ %17, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %19, %ft4 ]
  %15 = inttoptr i64 %.0 to ptr
  %16 = load i32, ptr %15, align 4
  %17 = add i32 %16, %.05
  %18 = add i32 %.06, -1
  %19 = add i64 %.0, 4
  %20 = icmp eq i32 %18, 0
  br i1 %20, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ 5, %ft ], [ %17, %L2 ]
  %21 = sext i32 %9 to i64
  %22 = mul i64 %21, 4
  %23 = add i64 %11, %22
  %24 = getelementptr i8, ptr %root, i64 %22
  store i32 %.1, ptr %24, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_scan_u8(ptr noalias readonly %0, ptr %shared) #0 {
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
  %11 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %11 to ptr
  %12 = icmp slt i32 %9, 1
  br i1 %12, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %13 = load i64, ptr %1, align 8, !invariant.load !0
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %9, %ft3 ], [ %19, %ft4 ]
  %.05 = phi i32 [ 0, %ft3 ], [ %18, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %20, %ft4 ]
  %14 = inttoptr i64 %.0 to ptr
  %15 = load i8, ptr %14, align 1
  %16 = zext i8 %15 to i32
  %17 = mul i32 %16, %16
  %18 = add i32 %17, %.05
  %19 = add i32 %.06, -1
  %20 = add i64 %.0, 1
  %21 = icmp eq i32 %19, 0
  br i1 %21, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ 0, %ft ], [ %18, %L2 ]
  %22 = sext i32 %9 to i64
  %23 = mul i64 %22, 4
  %24 = add i64 %11, %23
  %25 = getelementptr i8, ptr %root, i64 %23
  store i32 %.1, ptr %25, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_scan_max(ptr noalias readonly %0, ptr %shared) #0 {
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
  %11 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %11 to ptr
  %12 = icmp slt i32 %9, 0
  br i1 %12, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %13 = load i64, ptr %1, align 8, !invariant.load !0
  %14 = add i32 %9, 1
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %14, %ft3 ], [ %18, %ft4 ]
  %.05 = phi i32 [ -2147483648, %ft3 ], [ %17, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %19, %ft4 ]
  %15 = inttoptr i64 %.0 to ptr
  %16 = load i32, ptr %15, align 4
  %17 = call i32 @llvm.smax.i32(i32 %16, i32 %.05)
  %18 = add i32 %.06, -1
  %19 = add i64 %.0, 4
  %20 = icmp eq i32 %18, 0
  br i1 %20, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ -2147483648, %ft ], [ %17, %L2 ]
  %21 = sext i32 %9 to i64
  %22 = mul i64 %21, 4
  %23 = add i64 %11, %22
  %24 = getelementptr i8, ptr %root, i64 %22
  store i32 %.1, ptr %24, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_hist_inc(ptr noalias readonly %0, ptr %shared) #0 {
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
  %11 = load i64, ptr %2, align 8, !invariant.load !0
  %root1 = inttoptr i64 %11 to ptr
  %12 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %12 to ptr
  %13 = sext i32 %9 to i64
  %14 = add i64 %12, %13
  %15 = getelementptr i8, ptr %root, i64 %13
  %16 = load i8, ptr %15, align 1
  %17 = zext i8 %16 to i32
  %18 = zext i32 %17 to i64
  %19 = mul i64 %18, 4
  %20 = add i64 %11, %19
  %21 = getelementptr i8, ptr %root1, i64 %19
  %22 = atomicrmw uinc_wrap ptr %21, i32 6 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_hist_and(ptr noalias readonly %0, ptr %shared) #0 {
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
  %18 = and i32 %17, 15
  %19 = zext i32 %18 to i64
  %20 = mul i64 %19, 4
  %21 = add i64 %12, %20
  %22 = getelementptr i8, ptr %root1, i64 %20
  %23 = atomicrmw add ptr %22, i32 3 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_hist_hash(ptr noalias readonly %0, ptr %shared) #0 {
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
  %18 = mul i32 %17, 7
  %19 = add i32 %18, 3
  %20 = zext i32 %19 to i64
  %21 = mul i64 %20, 138547333
  %22 = lshr i64 %21, 32
  %23 = trunc i64 %22 to i32
  %24 = mul i32 %23, 31
  %25 = sub i32 %19, %24
  %26 = zext i32 %25 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %12, %27
  %29 = getelementptr i8, ptr %root1, i64 %27
  %30 = atomicrmw add ptr %29, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_hist_s8(ptr noalias readonly %0, ptr %shared) #0 {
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
  %17 = sext i8 %16 to i64
  %18 = add i64 %17, 128
  %19 = and i64 %18, 4294967295
  %20 = shl i64 %19, 2
  %21 = select i1 true, i64 %20, i64 0
  %22 = add i64 %12, %21
  %23 = getelementptr i8, ptr %root1, i64 %21
  %24 = atomicrmw add ptr %23, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_hist_s8g(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = sext i32 %9 to i64
  %13 = add i64 %11, %12
  %14 = getelementptr i8, ptr %root, i64 %12
  %15 = load i8, ptr %14, align 1
  %16 = sext i8 %15 to i16
  %17 = icmp slt i16 %16, 0
  br i1 %17, label %L, label %ft1

ft1:                                              ; preds = %ft
  %18 = load i64, ptr %2, align 8, !invariant.load !0
  %root2 = inttoptr i64 %18 to ptr
  %19 = zext i16 %16 to i32
  %20 = and i32 %19, 255
  %21 = zext i32 %20 to i64
  %22 = mul i64 %21, 4
  %23 = add i64 %18, %22
  %24 = getelementptr i8, ptr %root2, i64 %22
  %25 = atomicrmw add ptr %24, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft1, %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_hist_sub(ptr noalias readonly %0, ptr %shared) #0 {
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
  %22 = atomicrmw add ptr %21, i32 -2 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_hist_u16(ptr noalias readonly %0, ptr %shared) #0 {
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
  %14 = mul i64 %13, 2
  %15 = add i64 %11, %14
  %16 = getelementptr i8, ptr %root, i64 %14
  %17 = load i16, ptr %16, align 2
  %18 = zext i16 %17 to i32
  %19 = zext i32 %18 to i64
  %20 = mul i64 %19, 4
  %21 = add i64 %12, %20
  %22 = getelementptr i8, ptr %root1, i64 %20
  %23 = atomicrmw add ptr %22, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_hist_w(ptr noalias readonly %0, ptr %shared) #0 {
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
  %22 = atomicrmw add ptr %21, i32 %17 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_hist_pair(ptr noalias readonly %0, ptr %shared) #0 {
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
  %10 = add i32 %4, -1
  %11 = icmp sge i32 %9, %10
  br i1 %11, label %L, label %ft

ft:                                               ; preds = %entry
  %12 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %12 to ptr
  %13 = load i64, ptr %2, align 8, !invariant.load !0
  %root1 = inttoptr i64 %13 to ptr
  %14 = sext i32 %9 to i64
  %15 = add i64 %12, %14
  %16 = getelementptr i8, ptr %root, i64 %14
  %17 = load i8, ptr %16, align 1
  %18 = zext i8 %17 to i16
  %19 = getelementptr i8, ptr %root, i64 %14
  %20 = getelementptr i8, ptr %19, i64 1
  %21 = load i8, ptr %20, align 1
  %22 = zext i8 %21 to i16
  %23 = xor i16 %22, %18
  %24 = zext i16 %23 to i32
  %25 = and i32 %24, 255
  %26 = zext i32 %25 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %13, %27
  %29 = getelementptr i8, ptr %root1, i64 %27
  %30 = atomicrmw add ptr %29, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_hist_u32g(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = load i32, ptr %3, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.x()
  %7 = call i32 @gw.ntid.x()
  %8 = call i32 @gw.tid.x()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = icmp sge i32 %10, %5
  br i1 %11, label %L, label %ft

ft:                                               ; preds = %entry
  %12 = load i32, ptr %4, align 4, !invariant.load !0
  %13 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %13 to ptr
  %14 = sext i32 %10 to i64
  %15 = mul i64 %14, 4
  %16 = add i64 %13, %15
  %17 = getelementptr i8, ptr %root, i64 %15
  %18 = load i32, ptr %17, align 4
  %19 = icmp uge i32 %18, %12
  br i1 %19, label %L, label %ft1

ft1:                                              ; preds = %ft
  %20 = load i64, ptr %2, align 8, !invariant.load !0
  %root2 = inttoptr i64 %20 to ptr
  %21 = zext i32 %18 to i64
  %22 = mul i64 %21, 4
  %23 = add i64 %20, %22
  %24 = getelementptr i8, ptr %root2, i64 %22
  %25 = atomicrmw add ptr %24, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft1, %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_hist_i32le(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = load i32, ptr %3, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.x()
  %7 = call i32 @gw.ntid.x()
  %8 = call i32 @gw.tid.x()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = icmp sge i32 %10, %5
  br i1 %11, label %L, label %ft

ft:                                               ; preds = %entry
  %12 = load i32, ptr %4, align 4, !invariant.load !0
  %13 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %13 to ptr
  %14 = sext i32 %10 to i64
  %15 = mul i64 %14, 4
  %16 = add i64 %13, %15
  %17 = getelementptr i8, ptr %root, i64 %15
  %18 = load i32, ptr %17, align 4
  %19 = icmp slt i32 %18, 1
  %20 = icmp sgt i32 %18, %12
  %21 = or i1 %19, %20
  br i1 %21, label %L, label %ft1

ft1:                                              ; preds = %ft
  %22 = load i64, ptr %2, align 8, !invariant.load !0
  %root2 = inttoptr i64 %22 to ptr
  %23 = zext i32 %18 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %22, %24
  %26 = getelementptr i8, ptr %root2, i64 %24
  %27 = atomicrmw add ptr %26, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft1, %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_min_i32(ptr noalias readonly %0, ptr %shared) #0 {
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
  %13 = sext i32 %9 to i64
  %14 = mul i64 %13, 4
  %15 = add i64 %11, %14
  %16 = getelementptr i8, ptr %root, i64 %14
  %17 = load i32, ptr %16, align 4
  %18 = inttoptr i64 %12 to ptr
  %19 = atomicrmw min ptr %18, i32 %17 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_max_u32(ptr noalias readonly %0, ptr %shared) #0 {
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
  %13 = sext i32 %9 to i64
  %14 = mul i64 %13, 4
  %15 = add i64 %11, %14
  %16 = getelementptr i8, ptr %root, i64 %14
  %17 = load i32, ptr %16, align 4
  %18 = inttoptr i64 %12 to ptr
  %19 = atomicrmw umax ptr %18, i32 %17 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_sum_two(ptr noalias readonly %0, ptr %shared) #0 {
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
  %14 = mul i64 %13, 4
  %15 = add i64 %11, %14
  %16 = getelementptr i8, ptr %root, i64 %14
  %17 = load i32, ptr %16, align 4
  %18 = inttoptr i64 %12 to ptr
  %19 = atomicrmw add ptr %18, i32 %17 syncscope("gw.device") monotonic, align 4
  %20 = add i64 %12, 4
  %21 = getelementptr i8, ptr %root, i64 %14
  %22 = load i32, ptr %21, align 4
  %23 = mul i32 %22, %22
  %24 = getelementptr i8, ptr %root1, i64 4
  %25 = atomicrmw add ptr %24, i32 %23 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_sum_same(ptr noalias readonly %0, ptr %shared) #0 {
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
  %13 = and i32 %9, 1
  %14 = zext i32 %13 to i64
  %15 = mul i64 %14, 4
  %16 = add i64 %12, %15
  %17 = sext i32 %9 to i64
  %18 = mul i64 %17, 4
  %19 = add i64 %11, %18
  %20 = getelementptr i8, ptr %root, i64 %18
  %21 = load i32, ptr %20, align 4
  %22 = getelementptr i8, ptr %root1, i64 %15
  %23 = atomicrmw add ptr %22, i32 %21 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_box_clamp(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = load i32, ptr %4, align 4, !invariant.load !0
  %7 = load i32, ptr %3, align 4, !invariant.load !0
  %8 = call i32 @gw.ctaid.y()
  %9 = call i32 @gw.ntid.y()
  %10 = call i32 @gw.tid.y()
  %11 = mul i32 %8, %9
  %12 = add i32 %11, %10
  %13 = call i32 @gw.ctaid.x()
  %14 = call i32 @gw.ntid.x()
  %15 = call i32 @gw.tid.x()
  %16 = mul i32 %13, %14
  %17 = add i32 %16, %15
  %18 = icmp sge i32 %12, %7
  %19 = icmp sge i32 %17, %6
  %20 = or i1 %18, %19
  br i1 %20, label %L, label %ft

ft:                                               ; preds = %entry
  %21 = load i32, ptr %5, align 4, !invariant.load !0
  %22 = load i64, ptr %2, align 8, !invariant.load !0
  %root11 = inttoptr i64 %22 to ptr
  %23 = icmp slt i32 %21, 0
  %24 = shl i32 %21, 1
  %25 = select i1 true, i32 %24, i32 0
  br i1 %23, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %26 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %26 to ptr
  %27 = sub i32 0, %21
  %28 = add i32 %7, -1
  %29 = add i32 %6, -1
  %30 = or i32 %25, 1
  %31 = sub i32 %17, %21
  br label %L2

L2:                                               ; preds = %ft7, %ft5
  %.010 = phi i32 [ %27, %ft5 ], [ %52, %ft7 ]
  %.0 = phi float [ 0.000000e+00, %ft5 ], [ %48, %ft7 ]
  %32 = add i32 %.010, %12
  %33 = icmp slt i32 %32, 0
  %34 = icmp slt i32 %32, %7
  %35 = select i1 %34, i32 %32, i32 %28
  %36 = select i1 %33, i32 0, i32 %35
  %37 = mul i32 %36, %6
  br label %L3

L3:                                               ; preds = %ft6, %L2
  %.09 = phi i32 [ %31, %L2 ], [ %50, %ft6 ]
  %.08 = phi i32 [ %30, %L2 ], [ %49, %ft6 ]
  %.1 = phi float [ %.0, %L2 ], [ %48, %ft6 ]
  %38 = icmp slt i32 %.09, 0
  %39 = icmp slt i32 %.09, %6
  %40 = select i1 %39, i32 %.09, i32 %29
  %41 = select i1 %38, i32 0, i32 %40
  %42 = add i32 %41, %37
  %43 = sext i32 %42 to i64
  %44 = mul i64 %43, 4
  %45 = add i64 %26, %44
  %46 = getelementptr i8, ptr %root, i64 %44
  %47 = load float, ptr %46, align 4
  %48 = fadd float %.1, %47
  %49 = add i32 %.08, -1
  %50 = add i32 %.09, 1
  %51 = icmp eq i32 %49, 0
  br i1 %51, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L3

L4:                                               ; preds = %L3
  %52 = add i32 %.010, 1
  %53 = icmp eq i32 %.010, %21
  br i1 %53, label %L1, label %ft7

ft7:                                              ; preds = %L4
  br label %L2

L1:                                               ; preds = %L4, %ft
  %.2 = phi float [ 0.000000e+00, %ft ], [ %48, %L4 ]
  %54 = or i32 %25, 1
  %55 = mul i32 %54, %54
  %56 = sitofp i32 %55 to float
  %57 = fdiv float %.2, %56
  %58 = mul i32 %12, %6
  %59 = add i32 %58, %17
  %60 = sext i32 %59 to i64
  %61 = mul i64 %60, 4
  %62 = add i64 %22, %61
  %63 = getelementptr i8, ptr %root11, i64 %61
  store float %57, ptr %63, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_box_dil(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = load i32, ptr %3, align 4, !invariant.load !0
  %7 = call i32 @gw.ctaid.x()
  %8 = call i32 @gw.ntid.x()
  %9 = call i32 @gw.tid.x()
  %10 = mul i32 %7, %8
  %11 = add i32 %10, %9
  %12 = shl i32 %5, 1
  %13 = select i1 true, i32 %12, i32 0
  %14 = add i32 %13, %11
  %15 = icmp sgt i32 %14, %6
  br i1 %15, label %L, label %ft

ft:                                               ; preds = %entry
  %16 = load i64, ptr %2, align 8, !invariant.load !0
  %root7 = inttoptr i64 %16 to ptr
  %17 = icmp slt i32 %5, 1
  br i1 %17, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %18 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %18 to ptr
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %5, %ft3 ], [ %26, %ft4 ]
  %.05 = phi i32 [ %11, %ft3 ], [ %25, %ft4 ]
  %.0 = phi i32 [ 0, %ft3 ], [ %24, %ft4 ]
  %19 = sext i32 %.05 to i64
  %20 = mul i64 %19, 4
  %21 = add i64 %18, %20
  %22 = getelementptr i8, ptr %root, i64 %20
  %23 = load i32, ptr %22, align 4
  %24 = add i32 %23, %.0
  %25 = add i32 %.05, 2
  %26 = add i32 %.06, -1
  %27 = icmp eq i32 %26, 0
  br i1 %27, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ 0, %ft ], [ %24, %L2 ]
  %28 = sext i32 %11 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %16, %29
  %31 = getelementptr i8, ptr %root7, i64 %29
  store i32 %.1, ptr %31, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_box_rect(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = getelementptr inbounds i8, ptr %0, i64 28
  %7 = load i32, ptr %6, align 4, !invariant.load !0
  %8 = load i32, ptr %5, align 4, !invariant.load !0
  %9 = load i32, ptr %4, align 4, !invariant.load !0
  %10 = load i32, ptr %3, align 4, !invariant.load !0
  %11 = call i32 @gw.ctaid.y()
  %12 = call i32 @gw.ntid.y()
  %13 = call i32 @gw.tid.y()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @gw.ctaid.x()
  %17 = call i32 @gw.ntid.x()
  %18 = call i32 @gw.tid.x()
  %19 = mul i32 %16, %17
  %20 = add i32 %19, %18
  %21 = add i32 %15, %8
  %22 = icmp sgt i32 %21, %10
  %23 = add i32 %20, %7
  %24 = icmp sgt i32 %23, %9
  %25 = or i1 %22, %24
  br i1 %25, label %L, label %ft

ft:                                               ; preds = %entry
  %26 = load i64, ptr %2, align 8, !invariant.load !0
  %root13 = inttoptr i64 %26 to ptr
  %27 = icmp slt i32 %7, 1
  br i1 %27, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %28 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %28 to ptr
  %29 = mul i32 %9, %15
  %30 = add i32 %29, %20
  %31 = icmp slt i32 %8, 1
  br label %L2

L3:                                               ; preds = %L4, %L2
  %.010 = phi i32 [ %.1, %L2 ], [ %40, %L4 ]
  %32 = add i32 %.011, 1
  %33 = add i32 %.012, 1
  %34 = icmp eq i32 %32, %7
  br i1 %34, label %L1, label %ft6

ft6:                                              ; preds = %L3
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.012 = phi i32 [ %30, %ft5 ], [ %33, %ft6 ]
  %.011 = phi i32 [ 0, %ft5 ], [ %32, %ft6 ]
  %.1 = phi i32 [ 9, %ft5 ], [ %.010, %ft6 ]
  br i1 %31, label %L3, label %ft7

ft7:                                              ; preds = %L2
  br label %L4

L4:                                               ; preds = %ft8, %ft7
  %.2 = phi i32 [ %.1, %ft7 ], [ %40, %ft8 ]
  %.09 = phi i32 [ %.012, %ft7 ], [ %42, %ft8 ]
  %.0 = phi i32 [ %8, %ft7 ], [ %41, %ft8 ]
  %35 = sext i32 %.09 to i64
  %36 = mul i64 %35, 4
  %37 = add i64 %28, %36
  %38 = getelementptr i8, ptr %root, i64 %36
  %39 = load i32, ptr %38, align 4
  %40 = add i32 %39, %.2
  %41 = add i32 %.0, -1
  %42 = add i32 %.09, %9
  %43 = icmp eq i32 %41, 0
  br i1 %43, label %L3, label %ft8

ft8:                                              ; preds = %L4
  br label %L4

L1:                                               ; preds = %L3, %ft
  %.3 = phi i32 [ 9, %ft ], [ %.010, %L3 ]
  %44 = mul i32 %15, %9
  %45 = add i32 %44, %20
  %46 = sext i32 %45 to i64
  %47 = mul i64 %46, 4
  %48 = add i64 %26, %47
  %49 = getelementptr i8, ptr %root13, i64 %47
  store i32 %.3, ptr %49, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_conv_flip(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = load i32, ptr %5, align 4, !invariant.load !0
  %7 = load i32, ptr %4, align 4, !invariant.load !0
  %8 = call i32 @gw.ctaid.x()
  %9 = call i32 @gw.ntid.x()
  %10 = call i32 @gw.tid.x()
  %11 = mul i32 %8, %9
  %12 = add i32 %11, %10
  %13 = add i32 %12, %6
  %14 = icmp sgt i32 %13, %7
  br i1 %14, label %L, label %ft

ft:                                               ; preds = %entry
  %15 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %15 to ptr
  %16 = icmp slt i32 %6, 1
  br i1 %16, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %17 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %17 to ptr
  %18 = load i64, ptr %2, align 8, !invariant.load !0
  %19 = sext i32 %6 to i64
  %20 = mul i64 %19, 4
  %21 = add i64 %20, %18
  %22 = add i64 %21, -4
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %12, %ft3 ], [ %32, %ft4 ]
  %.06 = phi i32 [ %6, %ft3 ], [ %31, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %30, %ft4 ]
  %.0 = phi i64 [ %22, %ft3 ], [ %33, %ft4 ]
  %23 = inttoptr i64 %.0 to ptr
  %24 = load float, ptr %23, align 4
  %25 = sext i32 %.07 to i64
  %26 = mul i64 %25, 4
  %27 = add i64 %17, %26
  %28 = getelementptr i8, ptr %root, i64 %26
  %29 = load float, ptr %28, align 4
  %30 = call float @llvm.fma.f32(float %24, float %29, float %.05)
  %31 = add i32 %.06, -1
  %32 = add i32 %.07, 1
  %33 = add i64 %.0, -4
  %34 = icmp eq i32 %31, 0
  br i1 %34, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %30, %L2 ]
  %35 = sext i32 %12 to i64
  %36 = mul i64 %35, 4
  %37 = add i64 %15, %36
  %38 = getelementptr i8, ptr %root8, i64 %36
  store float %.1, ptr %38, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_conv_sq(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = load i32, ptr %3, align 4, !invariant.load !0
  %7 = call i32 @gw.ctaid.x()
  %8 = call i32 @gw.ntid.x()
  %9 = call i32 @gw.tid.x()
  %10 = mul i32 %7, %8
  %11 = add i32 %10, %9
  %12 = add i32 %11, %5
  %13 = icmp sgt i32 %12, %6
  br i1 %13, label %L, label %ft

ft:                                               ; preds = %entry
  %14 = load i64, ptr %2, align 8, !invariant.load !0
  %root7 = inttoptr i64 %14 to ptr
  %15 = icmp slt i32 %5, 1
  br i1 %15, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %16 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %16 to ptr
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %11, %ft3 ], [ %24, %ft4 ]
  %.05 = phi i32 [ %5, %ft3 ], [ %23, %ft4 ]
  %.0 = phi float [ 0.000000e+00, %ft3 ], [ %22, %ft4 ]
  %17 = sext i32 %.06 to i64
  %18 = mul i64 %17, 4
  %19 = add i64 %16, %18
  %20 = getelementptr i8, ptr %root, i64 %18
  %21 = load float, ptr %20, align 4
  %22 = call float @llvm.fma.f32(float %21, float %21, float %.0)
  %23 = add i32 %.05, -1
  %24 = add i32 %.06, 1
  %25 = icmp eq i32 %23, 0
  br i1 %25, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %22, %L2 ]
  %26 = sext i32 %11 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %14, %27
  %29 = getelementptr i8, ptr %root7, i64 %27
  store float %.1, ptr %29, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_autocorr(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = load i32, ptr %3, align 4, !invariant.load !0
  %7 = call i32 @gw.ctaid.x()
  %8 = call i32 @gw.ntid.x()
  %9 = call i32 @gw.tid.x()
  %10 = mul i32 %7, %8
  %11 = add i32 %10, %9
  %12 = add i32 %11, %5
  %13 = icmp sgt i32 %12, %6
  br i1 %13, label %L, label %ft

ft:                                               ; preds = %entry
  %14 = load i64, ptr %2, align 8, !invariant.load !0
  %root7 = inttoptr i64 %14 to ptr
  %15 = icmp slt i32 %5, 1
  %16 = sext i32 %11 to i64
  %17 = mul i64 %16, 4
  br i1 %15, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %18 = load i64, ptr %1, align 8, !invariant.load !0
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %5, %ft3 ], [ %25, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %24, %ft4 ]
  %.0 = phi i64 [ %18, %ft3 ], [ %26, %ft4 ]
  %root = inttoptr i64 %.0 to ptr
  %19 = inttoptr i64 %.0 to ptr
  %20 = load float, ptr %19, align 4
  %21 = add i64 %.0, %17
  %22 = getelementptr i8, ptr %root, i64 %17
  %23 = load float, ptr %22, align 4
  %24 = call float @llvm.fma.f32(float %20, float %23, float %.05)
  %25 = add i32 %.06, -1
  %26 = add i64 %.0, 4
  %27 = icmp eq i32 %25, 0
  br i1 %27, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %24, %L2 ]
  %28 = add i64 %14, %17
  %29 = getelementptr i8, ptr %root7, i64 %17
  store float %.1, ptr %29, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_lap5(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = load i32, ptr %3, align 4, !invariant.load !0
  %7 = call i32 @gw.ctaid.y()
  %8 = call i32 @gw.ntid.y()
  %9 = call i32 @gw.tid.y()
  %10 = mul i32 %7, %8
  %11 = add i32 %10, %9
  %12 = call i32 @gw.ctaid.x()
  %13 = call i32 @gw.ntid.x()
  %14 = call i32 @gw.tid.x()
  %15 = mul i32 %12, %13
  %16 = add i32 %15, %14
  %17 = call i32 @llvm.smin.i32(i32 %11, i32 %16)
  %18 = icmp sgt i32 %17, 0
  %19 = add i32 %6, -1
  %20 = icmp slt i32 %11, %19
  %21 = add i32 %5, -1
  %22 = icmp slt i32 %16, %21
  %23 = and i1 %20, %22
  %24 = and i1 %23, %18
  %25 = xor i1 %24, true
  br i1 %25, label %L, label %ft

ft:                                               ; preds = %entry
  br label %L1

L1:                                               ; preds = %ft
  %26 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %26 to ptr
  %27 = load i64, ptr %2, align 8, !invariant.load !0
  %root2 = inttoptr i64 %27 to ptr
  %28 = mul i32 %11, %5
  %29 = add i32 %28, %16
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
  %40 = sub i32 %29, %5
  %41 = sext i32 %40 to i64
  %42 = mul i64 %41, 4
  %43 = add i64 %26, %42
  %44 = getelementptr i8, ptr %root, i64 %42
  %45 = load float, ptr %44, align 4
  %46 = fadd float %39, %45
  %47 = sext i32 %5 to i64
  %48 = mul i64 %47, 4
  %49 = add i64 %32, %48
  %50 = getelementptr i8, ptr %root, i64 %31
  %51 = getelementptr i8, ptr %50, i64 %48
  %52 = load float, ptr %51, align 4
  %53 = fadd float %46, %52
  %54 = fmul float %53, 2.500000e-01
  %55 = add i64 %27, %31
  %56 = getelementptr i8, ptr %root2, i64 %31
  store float %54, ptr %56, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_sobel(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = load i32, ptr %3, align 4, !invariant.load !0
  %7 = call i32 @gw.ctaid.y()
  %8 = call i32 @gw.ntid.y()
  %9 = call i32 @gw.tid.y()
  %10 = mul i32 %7, %8
  %11 = add i32 %10, %9
  %12 = call i32 @gw.ctaid.x()
  %13 = call i32 @gw.ntid.x()
  %14 = call i32 @gw.tid.x()
  %15 = mul i32 %12, %13
  %16 = add i32 %15, %14
  %17 = call i32 @llvm.smin.i32(i32 %11, i32 %16)
  %18 = icmp sgt i32 %17, 0
  %19 = add i32 %6, -1
  %20 = icmp slt i32 %11, %19
  %21 = add i32 %5, -1
  %22 = icmp slt i32 %16, %21
  %23 = and i1 %20, %22
  %24 = and i1 %23, %18
  %25 = xor i1 %24, true
  br i1 %25, label %L, label %ft

ft:                                               ; preds = %entry
  br label %L1

L1:                                               ; preds = %ft
  %26 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %26 to ptr
  %27 = load i64, ptr %2, align 8, !invariant.load !0
  %root2 = inttoptr i64 %27 to ptr
  %28 = mul i32 %11, %5
  %29 = add i32 %28, %16
  %30 = sub i32 %29, %5
  %31 = sext i32 %30 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %26, %32
  %34 = getelementptr i8, ptr %root, i64 %32
  %35 = getelementptr i8, ptr %34, i64 4
  %36 = load float, ptr %35, align 4
  %37 = sext i32 %29 to i64
  %38 = mul i64 %37, 4
  %39 = add i64 %26, %38
  %40 = getelementptr i8, ptr %root, i64 %38
  %41 = getelementptr i8, ptr %40, i64 4
  %42 = load float, ptr %41, align 4
  %43 = call float @llvm.fma.f32(float %42, float 2.000000e+00, float %36)
  %44 = sext i32 %5 to i64
  %45 = mul i64 %44, 4
  %46 = add i64 %39, %45
  %47 = getelementptr i8, ptr %root, i64 %38
  %48 = getelementptr i8, ptr %47, i64 %45
  %49 = getelementptr i8, ptr %48, i64 4
  %50 = load float, ptr %49, align 4
  %51 = fadd float %50, %43
  %52 = getelementptr i8, ptr %root, i64 %32
  %53 = getelementptr i8, ptr %52, i64 -4
  %54 = load float, ptr %53, align 4
  %55 = fsub float %51, %54
  %56 = getelementptr i8, ptr %root, i64 %38
  %57 = getelementptr i8, ptr %56, i64 -4
  %58 = load float, ptr %57, align 4
  %59 = call float @llvm.fma.f32(float %58, float -2.000000e+00, float %55)
  %60 = getelementptr i8, ptr %root, i64 %38
  %61 = getelementptr i8, ptr %60, i64 %45
  %62 = getelementptr i8, ptr %61, i64 -4
  %63 = load float, ptr %62, align 4
  %64 = fsub float %59, %63
  %65 = add i64 %27, %38
  %66 = getelementptr i8, ptr %root2, i64 %38
  store float %64, ptr %66, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_dft_pi5(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = alloca [4 x i8], align 8
  %5 = alloca [4 x i8], align 8
  %6 = alloca [4 x i8], align 8
  %7 = alloca [4 x i8], align 8
  %8 = load i32, ptr %3, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.x()
  %10 = call i32 @gw.ntid.x()
  %11 = call i32 @gw.tid.x()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = icmp sge i32 %13, %8
  br i1 %14, label %L, label %ft

ft:                                               ; preds = %entry
  %15 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %15 to ptr
  %16 = icmp slt i32 %8, 1
  br i1 %16, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %17 = load i64, ptr %1, align 8, !invariant.load !0
  %18 = sitofp i32 %13 to float
  %19 = fmul float %18, 0x401921FA00000000
  %20 = sitofp i32 %8 to float
  %21 = add i64 %17, 4
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.08 = phi i32 [ 0, %ft3 ], [ %43, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %38, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %42, %ft4 ]
  %.0 = phi i64 [ %21, %ft3 ], [ %44, %ft4 ]
  %22 = sitofp i32 %.08 to float
  %23 = fmul float %19, %22
  %24 = fdiv float %23, %20
  store float %24, ptr %4, align 4
  %25 = load float, ptr %4, align 4
  %26 = call float @__gw_cosf(float %25)
  store float %26, ptr %5, align 4
  %27 = load float, ptr %5, align 4
  store float %24, ptr %6, align 4
  %28 = load float, ptr %6, align 4
  %29 = call float @__gw_sinf(float %28)
  store float %29, ptr %7, align 4
  %30 = load float, ptr %7, align 4
  %31 = inttoptr i64 %.0 to ptr
  %32 = getelementptr i8, ptr %31, i64 -4
  %33 = load float, ptr %32, align 4
  %34 = getelementptr inbounds i8, ptr %32, i64 4
  %35 = load float, ptr %34, align 4
  %36 = fmul float %30, %35
  %37 = call float @llvm.fma.f32(float %27, float %33, float %36)
  %38 = fadd float %.06, %37
  %39 = fmul float %30, %33
  %40 = fneg float %39
  %41 = call float @llvm.fma.f32(float %27, float %35, float %40)
  %42 = fadd float %.05, %41
  %43 = add i32 %.08, 1
  %44 = add i64 %.0, 8
  %45 = icmp eq i32 %8, %43
  br i1 %45, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.17 = phi float [ 0.000000e+00, %ft ], [ %38, %L2 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %42, %L2 ]
  %46 = sext i32 %13 to i64
  %47 = mul i64 %46, 8
  %48 = add i64 %15, %47
  %49 = getelementptr i8, ptr %root, i64 %47
  store float %.17, ptr %49, align 4
  %50 = getelementptr inbounds i8, ptr %49, i64 4
  store float %.1, ptr %50, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind willreturn memory(none)
declare float @__gw_cosf(float) #1

; Function Attrs: nounwind willreturn memory(none)
declare float @__gw_sinf(float) #1

; Function Attrs: nounwind
define void @a_dft_shift(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = alloca [4 x i8], align 8
  %5 = alloca [4 x i8], align 8
  %6 = alloca [4 x i8], align 8
  %7 = alloca [4 x i8], align 8
  %8 = load i32, ptr %3, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.x()
  %10 = call i32 @gw.ntid.x()
  %11 = call i32 @gw.tid.x()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = icmp sge i32 %13, %8
  br i1 %14, label %L, label %ft

ft:                                               ; preds = %entry
  %15 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %15 to ptr
  %16 = icmp slt i32 %8, 1
  br i1 %16, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %17 = load i64, ptr %1, align 8, !invariant.load !0
  %18 = add i32 %13, 1
  %19 = sext i32 %18 to i64
  %20 = zext i32 %8 to i64
  %21 = sitofp i32 %8 to float
  %22 = add i64 %17, 4
  %23 = trunc i64 %20 to i32
  br label %L2

L3:                                               ; preds = %L2
  %24 = icmp eq i64 %20, 0
  %25 = icmp eq i64 %.09, -9223372036854775808
  %26 = icmp eq i64 %20, -1
  %27 = and i1 %25, %26
  %28 = or i1 %24, %27
  %29 = select i1 %28, i64 1, i64 %20
  %30 = srem i64 %.09, %29
  %31 = select i1 %24, i64 %.09, i64 %30
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.0 = phi i64 [ %31, %L3 ], [ %65, %ft7 ]
  %32 = sitofp i64 %.0 to float
  %33 = fmul float %32, 0xC01921FB60000000
  %34 = fdiv float %33, %21
  store float %34, ptr %4, align 4
  %35 = load float, ptr %4, align 4
  %36 = call float @__gw_cosf(float %35)
  store float %36, ptr %5, align 4
  %37 = load float, ptr %5, align 4
  store float %34, ptr %6, align 4
  %38 = load float, ptr %6, align 4
  %39 = call float @__gw_sinf(float %38)
  store float %39, ptr %7, align 4
  %40 = load float, ptr %7, align 4
  %41 = inttoptr i64 %.08 to ptr
  %42 = getelementptr i8, ptr %41, i64 -4
  %43 = load float, ptr %42, align 4
  %44 = getelementptr inbounds i8, ptr %42, i64 4
  %45 = load float, ptr %44, align 4
  %46 = fmul float %40, %45
  %47 = fneg float %46
  %48 = call float @llvm.fma.f32(float %37, float %43, float %47)
  %49 = fadd float %.011, %48
  %50 = fmul float %37, %45
  %51 = call float @llvm.fma.f32(float %40, float %43, float %50)
  %52 = fadd float %.010, %51
  %53 = add i32 %.013, -1
  %54 = add i64 %.08, 8
  %55 = add i64 %.09, %19
  %56 = icmp eq i32 %53, 0
  br i1 %56, label %L1, label %ft6

ft6:                                              ; preds = %L4
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.013 = phi i32 [ %8, %ft5 ], [ %53, %ft6 ]
  %.011 = phi float [ 0.000000e+00, %ft5 ], [ %49, %ft6 ]
  %.010 = phi float [ 0.000000e+00, %ft5 ], [ %52, %ft6 ]
  %.09 = phi i64 [ 0, %ft5 ], [ %55, %ft6 ]
  %.08 = phi i64 [ %22, %ft5 ], [ %54, %ft6 ]
  %57 = and i64 %.09, -4294967296
  %58 = icmp ne i64 %57, 0
  br i1 %58, label %L3, label %ft7

ft7:                                              ; preds = %L2
  %59 = trunc i64 %.09 to i32
  %60 = icmp eq i32 %23, 0
  %61 = or i1 %60, false
  %62 = select i1 %61, i32 1, i32 %23
  %63 = urem i32 %59, %62
  %64 = select i1 %60, i32 %59, i32 %63
  %65 = zext i32 %64 to i64
  br label %L4

L1:                                               ; preds = %L4, %ft
  %.112 = phi float [ 0.000000e+00, %ft ], [ %49, %L4 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %52, %L4 ]
  %66 = sext i32 %13 to i64
  %67 = mul i64 %66, 8
  %68 = add i64 %15, %67
  %69 = getelementptr i8, ptr %root, i64 %67
  store float %.112, ptr %69, align 4
  %70 = getelementptr inbounds i8, ptr %69, i64 4
  store float %.1, ptr %70, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_dft_half(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = alloca [4 x i8], align 8
  %5 = alloca [4 x i8], align 8
  %6 = alloca [4 x i8], align 8
  %7 = alloca [4 x i8], align 8
  %8 = load i32, ptr %3, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.x()
  %10 = call i32 @gw.ntid.x()
  %11 = call i32 @gw.tid.x()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = icmp sge i32 %13, %8
  br i1 %14, label %L, label %ft

ft:                                               ; preds = %entry
  %15 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %15 to ptr
  %16 = icmp slt i32 %8, 1
  br i1 %16, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %17 = load i64, ptr %1, align 8, !invariant.load !0
  %18 = sext i32 %13 to i64
  %19 = zext i32 %8 to i64
  %20 = sitofp i32 %8 to float
  %21 = add i64 %17, 4
  %22 = trunc i64 %19 to i32
  br label %L2

L3:                                               ; preds = %L2
  %23 = icmp eq i64 %19, 0
  %24 = icmp eq i64 %.09, -9223372036854775808
  %25 = icmp eq i64 %19, -1
  %26 = and i1 %24, %25
  %27 = or i1 %23, %26
  %28 = select i1 %27, i64 1, i64 %19
  %29 = srem i64 %.09, %28
  %30 = select i1 %23, i64 %.09, i64 %29
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.0 = phi i64 [ %30, %L3 ], [ %64, %ft7 ]
  %31 = sitofp i64 %.0 to float
  %32 = fmul float %31, 0xC00921FB60000000
  %33 = fdiv float %32, %20
  store float %33, ptr %4, align 4
  %34 = load float, ptr %4, align 4
  %35 = call float @__gw_cosf(float %34)
  store float %35, ptr %5, align 4
  %36 = load float, ptr %5, align 4
  store float %33, ptr %6, align 4
  %37 = load float, ptr %6, align 4
  %38 = call float @__gw_sinf(float %37)
  store float %38, ptr %7, align 4
  %39 = load float, ptr %7, align 4
  %40 = inttoptr i64 %.08 to ptr
  %41 = getelementptr i8, ptr %40, i64 -4
  %42 = load float, ptr %41, align 4
  %43 = getelementptr inbounds i8, ptr %41, i64 4
  %44 = load float, ptr %43, align 4
  %45 = fmul float %39, %44
  %46 = fneg float %45
  %47 = call float @llvm.fma.f32(float %36, float %42, float %46)
  %48 = fadd float %.011, %47
  %49 = fmul float %36, %44
  %50 = call float @llvm.fma.f32(float %39, float %42, float %49)
  %51 = fadd float %.010, %50
  %52 = add i32 %.013, -1
  %53 = add i64 %.08, 8
  %54 = add i64 %.09, %18
  %55 = icmp eq i32 %52, 0
  br i1 %55, label %L1, label %ft6

ft6:                                              ; preds = %L4
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.013 = phi i32 [ %8, %ft5 ], [ %52, %ft6 ]
  %.011 = phi float [ 0.000000e+00, %ft5 ], [ %48, %ft6 ]
  %.010 = phi float [ 0.000000e+00, %ft5 ], [ %51, %ft6 ]
  %.09 = phi i64 [ 0, %ft5 ], [ %54, %ft6 ]
  %.08 = phi i64 [ %21, %ft5 ], [ %53, %ft6 ]
  %56 = and i64 %.09, -4294967296
  %57 = icmp ne i64 %56, 0
  br i1 %57, label %L3, label %ft7

ft7:                                              ; preds = %L2
  %58 = trunc i64 %.09 to i32
  %59 = icmp eq i32 %22, 0
  %60 = or i1 %59, false
  %61 = select i1 %60, i32 1, i32 %22
  %62 = urem i32 %58, %61
  %63 = select i1 %59, i32 %58, i32 %62
  %64 = zext i32 %63 to i64
  br label %L4

L1:                                               ; preds = %L4, %ft
  %.112 = phi float [ 0.000000e+00, %ft ], [ %48, %L4 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %51, %L4 ]
  %65 = sext i32 %13 to i64
  %66 = mul i64 %65, 8
  %67 = add i64 %15, %66
  %68 = getelementptr i8, ptr %root, i64 %66
  store float %.112, ptr %68, align 4
  %69 = getelementptr inbounds i8, ptr %68, i64 4
  store float %.1, ptr %69, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_dft_conj(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = alloca [4 x i8], align 8
  %5 = alloca [4 x i8], align 8
  %6 = alloca [4 x i8], align 8
  %7 = alloca [4 x i8], align 8
  %8 = load i32, ptr %3, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.x()
  %10 = call i32 @gw.ntid.x()
  %11 = call i32 @gw.tid.x()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = icmp sge i32 %13, %8
  br i1 %14, label %L, label %ft

ft:                                               ; preds = %entry
  %15 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %15 to ptr
  %16 = icmp slt i32 %8, 1
  br i1 %16, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %17 = load i64, ptr %1, align 8, !invariant.load !0
  %18 = sext i32 %13 to i64
  %19 = zext i32 %8 to i64
  %20 = sitofp i32 %8 to float
  %21 = add i64 %17, 4
  %22 = trunc i64 %19 to i32
  br label %L2

L3:                                               ; preds = %L2
  %23 = icmp eq i64 %19, 0
  %24 = icmp eq i64 %.09, -9223372036854775808
  %25 = icmp eq i64 %19, -1
  %26 = and i1 %24, %25
  %27 = or i1 %23, %26
  %28 = select i1 %27, i64 1, i64 %19
  %29 = srem i64 %.09, %28
  %30 = select i1 %23, i64 %.09, i64 %29
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.0 = phi i64 [ %30, %L3 ], [ %64, %ft7 ]
  %31 = sitofp i64 %.0 to float
  %32 = fmul float %31, 0xC01921FB60000000
  %33 = fdiv float %32, %20
  store float %33, ptr %4, align 4
  %34 = load float, ptr %4, align 4
  %35 = call float @__gw_cosf(float %34)
  store float %35, ptr %5, align 4
  %36 = load float, ptr %5, align 4
  store float %33, ptr %6, align 4
  %37 = load float, ptr %6, align 4
  %38 = call float @__gw_sinf(float %37)
  store float %38, ptr %7, align 4
  %39 = load float, ptr %7, align 4
  %40 = inttoptr i64 %.08 to ptr
  %41 = getelementptr i8, ptr %40, i64 -4
  %42 = load float, ptr %41, align 4
  %43 = getelementptr inbounds i8, ptr %41, i64 4
  %44 = load float, ptr %43, align 4
  %45 = fmul float %39, %44
  %46 = call float @llvm.fma.f32(float %36, float %42, float %45)
  %47 = fadd float %.011, %46
  %48 = fmul float %36, %44
  %49 = fneg float %48
  %50 = call float @llvm.fma.f32(float %39, float %42, float %49)
  %51 = fadd float %.010, %50
  %52 = add i32 %.013, -1
  %53 = add i64 %.08, 8
  %54 = add i64 %.09, %18
  %55 = icmp eq i32 %52, 0
  br i1 %55, label %L1, label %ft6

ft6:                                              ; preds = %L4
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.013 = phi i32 [ %8, %ft5 ], [ %52, %ft6 ]
  %.011 = phi float [ 0.000000e+00, %ft5 ], [ %47, %ft6 ]
  %.010 = phi float [ 0.000000e+00, %ft5 ], [ %51, %ft6 ]
  %.09 = phi i64 [ 0, %ft5 ], [ %54, %ft6 ]
  %.08 = phi i64 [ %21, %ft5 ], [ %53, %ft6 ]
  %56 = and i64 %.09, -4294967296
  %57 = icmp ne i64 %56, 0
  br i1 %57, label %L3, label %ft7

ft7:                                              ; preds = %L2
  %58 = trunc i64 %.09 to i32
  %59 = icmp eq i32 %22, 0
  %60 = or i1 %59, false
  %61 = select i1 %60, i32 1, i32 %22
  %62 = urem i32 %58, %61
  %63 = select i1 %59, i32 %58, i32 %62
  %64 = zext i32 %63 to i64
  br label %L4

L1:                                               ; preds = %L4, %ft
  %.112 = phi float [ 0.000000e+00, %ft ], [ %47, %L4 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %51, %L4 ]
  %65 = sext i32 %13 to i64
  %66 = mul i64 %65, 8
  %67 = add i64 %15, %66
  %68 = getelementptr i8, ptr %root, i64 %66
  store float %.112, ptr %68, align 4
  %69 = getelementptr inbounds i8, ptr %68, i64 4
  store float %.1, ptr %69, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_dct2(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = alloca [4 x i8], align 8
  %5 = alloca [4 x i8], align 8
  %6 = load i32, ptr %3, align 4, !invariant.load !0
  %7 = call i32 @gw.ctaid.x()
  %8 = call i32 @gw.ntid.x()
  %9 = call i32 @gw.tid.x()
  %10 = mul i32 %7, %8
  %11 = add i32 %10, %9
  %12 = icmp sge i32 %11, %6
  br i1 %12, label %L, label %ft

ft:                                               ; preds = %entry
  %13 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %13 to ptr
  %14 = icmp slt i32 %6, 1
  br i1 %14, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %15 = load i64, ptr %1, align 8, !invariant.load !0
  %16 = sitofp i32 %6 to float
  %17 = fdiv float 0x400921FB60000000, %16
  %18 = sitofp i32 %11 to float
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ 0, %ft3 ], [ %29, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %28, %ft4 ]
  %.0 = phi i64 [ %15, %ft3 ], [ %30, %ft4 ]
  %19 = inttoptr i64 %.0 to ptr
  %20 = load float, ptr %19, align 4
  %21 = sitofp i32 %.06 to float
  %22 = fadd float %21, 5.000000e-01
  %23 = fmul float %17, %22
  %24 = fmul float %23, %18
  store float %24, ptr %4, align 4
  %25 = load float, ptr %4, align 4
  %26 = call float @__gw_cosf(float %25)
  store float %26, ptr %5, align 4
  %27 = load float, ptr %5, align 4
  %28 = call float @llvm.fma.f32(float %20, float %27, float %.05)
  %29 = add i32 %.06, 1
  %30 = add i64 %.0, 4
  %31 = icmp eq i32 %6, %29
  br i1 %31, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %28, %L2 ]
  %32 = sext i32 %11 to i64
  %33 = mul i64 %32, 4
  %34 = add i64 %13, %33
  %35 = getelementptr i8, ptr %root, i64 %33
  store float %.1, ptr %35, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_dft_long(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = alloca [4 x i8], align 8
  %5 = alloca [4 x i8], align 8
  %6 = alloca [4 x i8], align 8
  %7 = alloca [4 x i8], align 8
  %8 = load i32, ptr %3, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.x()
  %10 = call i32 @gw.ntid.x()
  %11 = call i32 @gw.tid.x()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = icmp sge i32 %13, %8
  br i1 %14, label %L, label %ft

ft:                                               ; preds = %entry
  %15 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %15 to ptr
  %16 = icmp slt i32 %8, 1
  br i1 %16, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %17 = load i64, ptr %1, align 8, !invariant.load !0
  %18 = sext i32 %13 to i64
  %19 = zext i32 %8 to i64
  %20 = sitofp i32 %8 to float
  %21 = add i64 %17, 4
  %22 = trunc i64 %19 to i32
  br label %L2

L3:                                               ; preds = %L2
  %23 = icmp eq i64 %19, 0
  %24 = icmp eq i64 %.09, -9223372036854775808
  %25 = icmp eq i64 %19, -1
  %26 = and i1 %24, %25
  %27 = or i1 %23, %26
  %28 = select i1 %27, i64 1, i64 %19
  %29 = srem i64 %.09, %28
  %30 = select i1 %23, i64 %.09, i64 %29
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.0 = phi i64 [ %30, %L3 ], [ %64, %ft7 ]
  %31 = sitofp i64 %.0 to float
  %32 = fmul float %31, 0xC01921FB60000000
  %33 = fdiv float %32, %20
  store float %33, ptr %4, align 4
  %34 = load float, ptr %4, align 4
  %35 = call float @__gw_cosf(float %34)
  store float %35, ptr %5, align 4
  %36 = load float, ptr %5, align 4
  store float %33, ptr %6, align 4
  %37 = load float, ptr %6, align 4
  %38 = call float @__gw_sinf(float %37)
  store float %38, ptr %7, align 4
  %39 = load float, ptr %7, align 4
  %40 = inttoptr i64 %.08 to ptr
  %41 = getelementptr i8, ptr %40, i64 -4
  %42 = load float, ptr %41, align 4
  %43 = getelementptr inbounds i8, ptr %41, i64 4
  %44 = load float, ptr %43, align 4
  %45 = fmul float %39, %44
  %46 = fneg float %45
  %47 = call float @llvm.fma.f32(float %36, float %42, float %46)
  %48 = fadd float %.011, %47
  %49 = fmul float %36, %44
  %50 = call float @llvm.fma.f32(float %39, float %42, float %49)
  %51 = fadd float %.010, %50
  %52 = add i32 %.013, -1
  %53 = add i64 %.08, 8
  %54 = add i64 %.09, %18
  %55 = icmp eq i32 %52, 0
  br i1 %55, label %L1, label %ft6

ft6:                                              ; preds = %L4
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.013 = phi i32 [ %8, %ft5 ], [ %52, %ft6 ]
  %.011 = phi float [ 0.000000e+00, %ft5 ], [ %48, %ft6 ]
  %.010 = phi float [ 0.000000e+00, %ft5 ], [ %51, %ft6 ]
  %.09 = phi i64 [ 0, %ft5 ], [ %54, %ft6 ]
  %.08 = phi i64 [ %21, %ft5 ], [ %53, %ft6 ]
  %56 = and i64 %.09, -4294967296
  %57 = icmp ne i64 %56, 0
  br i1 %57, label %L3, label %ft7

ft7:                                              ; preds = %L2
  %58 = trunc i64 %.09 to i32
  %59 = icmp eq i32 %22, 0
  %60 = or i1 %59, false
  %61 = select i1 %60, i32 1, i32 %22
  %62 = urem i32 %58, %61
  %63 = select i1 %59, i32 %58, i32 %62
  %64 = zext i32 %63 to i64
  br label %L4

L1:                                               ; preds = %L4, %ft
  %.112 = phi float [ 0.000000e+00, %ft ], [ %48, %L4 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %51, %L4 ]
  %65 = sext i32 %13 to i64
  %66 = mul i64 %65, 8
  %67 = add i64 %15, %66
  %68 = getelementptr i8, ptr %root, i64 %66
  store float %.112, ptr %68, align 4
  %69 = getelementptr inbounds i8, ptr %68, i64 4
  store float %.1, ptr %69, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_nbody(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = load i32, ptr %3, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.x()
  %7 = call i32 @gw.ntid.x()
  %8 = call i32 @gw.tid.x()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = icmp sge i32 %10, %5
  br i1 %11, label %L, label %ft

ft:                                               ; preds = %entry
  %12 = load i64, ptr %2, align 8, !invariant.load !0
  %root11 = inttoptr i64 %12 to ptr
  %13 = sext i32 %10 to i64
  %14 = icmp slt i32 %5, 1
  br i1 %14, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %15 = load float, ptr %4, align 4, !invariant.load !0
  %16 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %16 to ptr
  %17 = sext i32 %10 to i64
  %18 = mul i64 %17, 16
  %19 = add i64 %16, %18
  %20 = getelementptr i8, ptr %root, i64 %18
  %21 = load float, ptr %20, align 4
  %22 = getelementptr inbounds i8, ptr %20, i64 4
  %23 = load float, ptr %22, align 4
  %24 = getelementptr i8, ptr %root, i64 %18
  %25 = getelementptr i8, ptr %24, i64 8
  %26 = load float, ptr %25, align 4
  %27 = add i64 %16, 8
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.010 = phi i32 [ %5, %ft3 ], [ %52, %ft4 ]
  %.08 = phi float [ 0.000000e+00, %ft3 ], [ %49, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %50, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %51, %ft4 ]
  %.0 = phi i64 [ %27, %ft3 ], [ %53, %ft4 ]
  %28 = inttoptr i64 %.0 to ptr
  %29 = getelementptr i8, ptr %28, i64 -8
  %30 = load float, ptr %29, align 4
  %31 = getelementptr inbounds i8, ptr %29, i64 4
  %32 = load float, ptr %31, align 4
  %33 = getelementptr inbounds i8, ptr %29, i64 8
  %34 = load float, ptr %33, align 4
  %35 = getelementptr inbounds i8, ptr %29, i64 12
  %36 = load float, ptr %35, align 4
  %37 = fsub float %30, %21
  %38 = fsub float %32, %23
  %39 = fsub float %34, %26
  %40 = fmul float %38, %38
  %41 = call float @llvm.fma.f32(float %37, float %37, float %40)
  %42 = call float @llvm.fma.f32(float %39, float %39, float %41)
  %43 = fadd float %42, %15
  %44 = call float @llvm.sqrt.f32(float %43)
  %45 = fdiv float 1.000000e+00, %44
  %46 = fmul float %36, %45
  %47 = fmul float %45, %46
  %48 = fmul float %45, %47
  %49 = call float @llvm.fma.f32(float %37, float %48, float %.08)
  %50 = call float @llvm.fma.f32(float %38, float %48, float %.06)
  %51 = call float @llvm.fma.f32(float %39, float %48, float %.05)
  %52 = add i32 %.010, -1
  %53 = add i64 %.0, 16
  %54 = icmp eq i32 %52, 0
  br i1 %54, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.19 = phi float [ 0.000000e+00, %ft ], [ %49, %L2 ]
  %.17 = phi float [ 0.000000e+00, %ft ], [ %50, %L2 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %51, %L2 ]
  %55 = shl i64 %13, 4
  %56 = select i1 true, i64 %55, i64 0
  %57 = add i64 %12, %56
  %58 = getelementptr i8, ptr %root11, i64 %56
  store float %.19, ptr %58, align 4
  %59 = getelementptr inbounds i8, ptr %58, i64 4
  store float %.17, ptr %59, align 4
  %60 = getelementptr inbounds i8, ptr %58, i64 8
  store float %.1, ptr %60, align 4
  %61 = getelementptr inbounds i8, ptr %58, i64 12
  store float 0.000000e+00, ptr %61, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.sqrt.f32(float) #2

; Function Attrs: nounwind
define void @a_conv2d(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = getelementptr inbounds i8, ptr %0, i64 32
  %7 = load i32, ptr %6, align 4, !invariant.load !0
  %8 = load i32, ptr %5, align 4, !invariant.load !0
  %9 = load i32, ptr %4, align 4, !invariant.load !0
  %10 = call i32 @gw.ctaid.y()
  %11 = call i32 @gw.ntid.y()
  %12 = call i32 @gw.tid.y()
  %13 = mul i32 %10, %11
  %14 = add i32 %13, %12
  %15 = call i32 @gw.ctaid.x()
  %16 = call i32 @gw.ntid.x()
  %17 = call i32 @gw.tid.x()
  %18 = mul i32 %15, %16
  %19 = add i32 %18, %17
  %20 = call i32 @llvm.smin.i32(i32 %14, i32 %19)
  %21 = icmp sge i32 %20, %7
  %22 = sub i32 %9, %7
  %23 = icmp slt i32 %14, %22
  %24 = sub i32 %8, %7
  %25 = icmp slt i32 %19, %24
  %26 = and i1 %23, %25
  %27 = and i1 %26, %21
  %28 = xor i1 %27, true
  br i1 %28, label %L, label %ft

ft:                                               ; preds = %entry
  br label %L1

L1:                                               ; preds = %ft
  %29 = load i64, ptr %3, align 8, !invariant.load !0
  %root15 = inttoptr i64 %29 to ptr
  %30 = icmp slt i32 %7, 0
  br i1 %30, label %L2, label %ft6

ft6:                                              ; preds = %L1
  %31 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %31 to ptr
  %32 = load i64, ptr %2, align 8, !invariant.load !0
  %33 = shl i32 %7, 1
  %34 = select i1 true, i32 %33, i32 0
  %35 = call i32 @llvm.smax.i32(i32 %34, i32 0)
  %36 = add i32 %35, 1
  %37 = add i32 %34, 1
  %38 = sub i32 %14, %7
  %39 = mul i32 %8, %38
  %40 = add i32 %39, %19
  %41 = sub i32 %40, %7
  br label %L3

L3:                                               ; preds = %ft8, %ft6
  %.014 = phi i32 [ %41, %ft6 ], [ %59, %ft8 ]
  %.013 = phi i32 [ 0, %ft6 ], [ %58, %ft8 ]
  %.012 = phi i32 [ 0, %ft6 ], [ %57, %ft8 ]
  %.09 = phi float [ 0.000000e+00, %ft6 ], [ %52, %ft8 ]
  %42 = zext i32 %.013 to i64
  %43 = mul i64 %42, 4
  %44 = add i64 %32, %43
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.011 = phi i32 [ %.014, %L3 ], [ %55, %ft7 ]
  %.010 = phi i32 [ %36, %L3 ], [ %53, %ft7 ]
  %.1 = phi float [ %.09, %L3 ], [ %52, %ft7 ]
  %.0 = phi i64 [ %44, %L3 ], [ %54, %ft7 ]
  %45 = inttoptr i64 %.0 to ptr
  %46 = load float, ptr %45, align 4
  %47 = sext i32 %.011 to i64
  %48 = mul i64 %47, 4
  %49 = add i64 %31, %48
  %50 = getelementptr i8, ptr %root, i64 %48
  %51 = load float, ptr %50, align 4
  %52 = call float @llvm.fma.f32(float %46, float %51, float %.1)
  %53 = add i32 %.010, -1
  %54 = add i64 %.0, 4
  %55 = add i32 %.011, 1
  %56 = icmp eq i32 %53, 0
  br i1 %56, label %L5, label %ft7

ft7:                                              ; preds = %L4
  br label %L4

L5:                                               ; preds = %L4
  %57 = add i32 %.012, 1
  %58 = add i32 %.013, %37
  %59 = add i32 %.014, %8
  %60 = icmp eq i32 %.012, %35
  br i1 %60, label %L2, label %ft8

ft8:                                              ; preds = %L5
  br label %L3

L2:                                               ; preds = %L5, %L1
  %.2 = phi float [ 0.000000e+00, %L1 ], [ %52, %L5 ]
  %61 = mul i32 %14, %8
  %62 = add i32 %61, %19
  %63 = sext i32 %62 to i64
  %64 = mul i64 %63, 4
  %65 = add i64 %29, %64
  %66 = getelementptr i8, ptr %root15, i64 %64
  store float %.2, ptr %66, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_mm(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = mul i32 %10, %5
  %23 = sext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %20, %24
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %15, %ft3 ], [ %35, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %34, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %33, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %36, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load float, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load float, ptr %31, align 4
  %33 = call float @llvm.fma.f32(float %27, float %32, float %.05)
  %34 = add i32 %.06, -1
  %35 = add i32 %.07, %5
  %36 = add i64 %.0, 4
  %37 = icmp eq i32 %34, 0
  br i1 %37, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %33, %L2 ]
  %38 = mul i32 %10, %5
  %39 = add i32 %38, %15
  %40 = sext i32 %39 to i64
  %41 = mul i64 %40, 4
  %42 = add i64 %18, %41
  %43 = getelementptr i8, ptr %root8, i64 %41
  store float %.1, ptr %43, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @a_imm(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @llvm.smax.i32(i32 %10, i32 %15)
  %17 = icmp sge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = mul i32 %10, %5
  %23 = sext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %20, %24
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %15, %ft3 ], [ %36, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %35, %ft4 ]
  %.05 = phi i32 [ 0, %ft3 ], [ %34, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %37, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load i32, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load i32, ptr %31, align 4
  %33 = mul i32 %32, %27
  %34 = add i32 %33, %.05
  %35 = add i32 %.06, -1
  %36 = add i32 %.07, %5
  %37 = add i64 %.0, 4
  %38 = icmp eq i32 %35, 0
  br i1 %38, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ 0, %ft ], [ %34, %L2 ]
  %39 = mul i32 %10, %5
  %40 = add i32 %39, %15
  %41 = sext i32 %40 to i64
  %42 = mul i64 %41, 4
  %43 = add i64 %18, %42
  %44 = getelementptr i8, ptr %root8, i64 %42
  store i32 %.1, ptr %44, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

attributes #0 = { nounwind }
attributes #1 = { nounwind willreturn memory(none) }
attributes #2 = { nocallback nofree nosync nounwind speculatable willreturn memory(none) }

!0 = !{}
