; ModuleID = 'ptx'
source_filename = "ptx"

; Function Attrs: nounwind
define void @n_minplus(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.05 = phi float [ 0x46293E5940000000, %ft3 ], [ %34, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %37, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load float, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load float, ptr %31, align 4
  %33 = fadd float %27, %32
  %34 = call float @gw.fmin.f32(float %.05, float %33)
  %35 = add i32 %.06, -1
  %36 = add i32 %.07, %5
  %37 = add i64 %.0, 4
  %38 = icmp eq i32 %35, 0
  br i1 %38, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0x46293E5940000000, %ft ], [ %34, %L2 ]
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

; Function Attrs: nounwind willreturn memory(none)
declare float @gw.fmin.f32(float, float) #1

; Function Attrs: nounwind
define void @n_mm_sum(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %34, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %37, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load float, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load float, ptr %31, align 4
  %33 = fadd float %27, %32
  %34 = fadd float %.05, %33
  %35 = add i32 %.06, -1
  %36 = add i32 %.07, %5
  %37 = add i64 %.0, 4
  %38 = icmp eq i32 %35, 0
  br i1 %38, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %34, %L2 ]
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
define void @n_mm_abs(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %35, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %38, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load float, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load float, ptr %31, align 4
  %33 = fmul float %27, %32
  %34 = call float @llvm.fabs.f32(float %33)
  %35 = fadd float %.05, %34
  %36 = add i32 %.06, -1
  %37 = add i32 %.07, %5
  %38 = add i64 %.0, 4
  %39 = icmp eq i32 %36, 0
  br i1 %39, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %35, %L2 ]
  %40 = mul i32 %10, %5
  %41 = add i32 %40, %15
  %42 = sext i32 %41 to i64
  %43 = mul i64 %42, 4
  %44 = add i64 %18, %43
  %45 = getelementptr i8, ptr %root8, i64 %43
  store float %.1, ptr %45, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.fabs.f32(float) #2

; Function Attrs: nounwind
define void @n_mm_diag(ptr noalias readonly %0, ptr %shared) #0 {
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
  %root = inttoptr i64 %20 to ptr
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root9 = inttoptr i64 %21 to ptr
  %22 = mul i32 %10, %5
  br label %L2

L3:                                               ; preds = %ft6, %L2
  %.0 = phi float [ %.1, %L2 ], [ %38, %ft6 ]
  %23 = add i32 %.07, 1
  %24 = add i32 %.08, %5
  %25 = icmp eq i32 %5, %23
  br i1 %25, label %L1, label %ft5

ft5:                                              ; preds = %L3
  br label %L2

L2:                                               ; preds = %ft5, %ft4
  %.08 = phi i32 [ %15, %ft4 ], [ %24, %ft5 ]
  %.07 = phi i32 [ 0, %ft4 ], [ %23, %ft5 ]
  %.1 = phi float [ 0.000000e+00, %ft4 ], [ %.0, %ft5 ]
  %26 = icmp eq i32 %10, %.07
  br i1 %26, label %L3, label %ft6

ft6:                                              ; preds = %L2
  %27 = add i32 %22, %.07
  %28 = sext i32 %27 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %20, %29
  %31 = sext i32 %.08 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %21, %32
  %34 = getelementptr i8, ptr %root, i64 %29
  %35 = load float, ptr %34, align 4
  %36 = getelementptr i8, ptr %root9, i64 %32
  %37 = load float, ptr %36, align 4
  %38 = call float @llvm.fma.f32(float %35, float %37, float %.1)
  br label %L3

L1:                                               ; preds = %L3, %ft
  %.2 = phi float [ 0.000000e+00, %ft ], [ %.0, %L3 ]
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

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.fma.f32(float, float, float) #2

; Function Attrs: nounwind
define void @n_mm_tri(ptr noalias readonly %0, ptr %shared) #0 {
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
  %root9 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %10, 0
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %20 to ptr
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root8 = inttoptr i64 %21 to ptr
  %22 = mul i32 %10, %5
  %23 = add i32 %10, 1
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %22, %ft3 ], [ %37, %ft4 ]
  %.06 = phi i32 [ %15, %ft3 ], [ %36, %ft4 ]
  %.05 = phi i32 [ %23, %ft3 ], [ %35, %ft4 ]
  %.0 = phi float [ 0.000000e+00, %ft3 ], [ %34, %ft4 ]
  %24 = sext i32 %.07 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %20, %25
  %27 = getelementptr i8, ptr %root, i64 %25
  %28 = load float, ptr %27, align 4
  %29 = sext i32 %.06 to i64
  %30 = mul i64 %29, 4
  %31 = add i64 %21, %30
  %32 = getelementptr i8, ptr %root8, i64 %30
  %33 = load float, ptr %32, align 4
  %34 = call float @llvm.fma.f32(float %28, float %33, float %.0)
  %35 = add i32 %.05, -1
  %36 = add i32 %.06, %5
  %37 = add i32 %.07, 1
  %38 = icmp eq i32 %35, 0
  br i1 %38, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %34, %L2 ]
  %39 = mul i32 %10, %5
  %40 = add i32 %39, %15
  %41 = sext i32 %40 to i64
  %42 = mul i64 %41, 4
  %43 = add i64 %18, %42
  %44 = getelementptr i8, ptr %root9, i64 %42
  store float %.1, ptr %44, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_mm_horner(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %34, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %37, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load float, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load float, ptr %31, align 4
  %33 = fmul float %27, %32
  %34 = call float @llvm.fma.f32(float %.05, float 5.000000e-01, float %33)
  %35 = add i32 %.06, -1
  %36 = add i32 %.07, %5
  %37 = add i64 %.0, 4
  %38 = icmp eq i32 %35, 0
  br i1 %38, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %34, %L2 ]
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
define void @n_mm_altsign(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %34, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %37, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load float, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load float, ptr %31, align 4
  %33 = fneg float %.05
  %34 = call float @llvm.fma.f32(float %27, float %32, float %33)
  %35 = add i32 %.06, -1
  %36 = add i32 %.07, %5
  %37 = add i64 %.0, 4
  %38 = icmp eq i32 %35, 0
  br i1 %38, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %34, %L2 ]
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
define void @n_mm_break(ptr noalias readonly %0, ptr %shared) #0 {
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
  %23 = add i32 %5, -1
  %24 = sext i32 %22 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %20, %25
  br label %L2

L3:                                               ; preds = %ft6, %L2
  %.07 = phi float [ %.1, %L2 ], [ %41, %ft6 ]
  %27 = icmp eq i32 %.08, 0
  %28 = or i1 %35, %27
  %29 = add i32 %.08, -1
  %30 = add i32 %.09, %5
  %31 = add i64 %.0, 4
  %32 = xor i1 %28, true
  br i1 %32, label %L2, label %ft5

ft5:                                              ; preds = %L3
  br label %L1

L2:                                               ; preds = %L3, %ft4
  %.09 = phi i32 [ %15, %ft4 ], [ %30, %L3 ]
  %.08 = phi i32 [ %23, %ft4 ], [ %29, %L3 ]
  %.1 = phi float [ 0.000000e+00, %ft4 ], [ %.07, %L3 ]
  %.0 = phi i64 [ %26, %ft4 ], [ %31, %L3 ]
  %33 = inttoptr i64 %.0 to ptr
  %34 = load float, ptr %33, align 4
  %35 = fcmp oeq float %34, 0.000000e+00
  br i1 %35, label %L3, label %ft6

ft6:                                              ; preds = %L2
  %36 = sext i32 %.09 to i64
  %37 = mul i64 %36, 4
  %38 = add i64 %21, %37
  %39 = getelementptr i8, ptr %root, i64 %37
  %40 = load float, ptr %39, align 4
  %41 = call float @llvm.fma.f32(float %34, float %40, float %.1)
  br label %L3

L1:                                               ; preds = %ft5, %ft
  %.2 = phi float [ 0.000000e+00, %ft ], [ %.07, %ft5 ]
  %42 = mul i32 %10, %5
  %43 = add i32 %42, %15
  %44 = sext i32 %43 to i64
  %45 = mul i64 %44, 4
  %46 = add i64 %18, %45
  %47 = getelementptr i8, ptr %root10, i64 %45
  store float %.2, ptr %47, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_mm_skipzero(ptr noalias readonly %0, ptr %shared) #0 {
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
  %32 = fcmp ule float %31, 0x3FB99999A0000000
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
define void @n_mm_racy(ptr noalias readonly %0, ptr %shared) #0 {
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
  %38 = lshr i32 %15, 31
  %39 = select i1 true, i32 %38, i32 0
  %40 = add i32 %15, %39
  %41 = call i32 @llvm.umin.i32(i32 1, i32 31)
  %42 = ashr i32 %40, %41
  %43 = mul i32 %10, %5
  %44 = add i32 %43, %42
  %45 = sext i32 %44 to i64
  %46 = mul i64 %45, 4
  %47 = add i64 %18, %46
  %48 = getelementptr i8, ptr %root8, i64 %46
  store float %.1, ptr %48, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.umin.i32(i32, i32) #2

; Function Attrs: nounwind
define void @n_mm_modk(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.07 = phi i32 [ 0, %ft3 ], [ %42, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %41, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %40, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %43, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load float, ptr %26, align 4
  %28 = icmp eq i32 %5, 0
  %29 = or i1 %28, false
  %30 = select i1 %29, i32 1, i32 %5
  %31 = urem i32 %.07, %30
  %32 = select i1 %28, i32 %.07, i32 %31
  %33 = mul i32 %32, %5
  %34 = add i32 %33, %15
  %35 = sext i32 %34 to i64
  %36 = mul i64 %35, 4
  %37 = add i64 %21, %36
  %38 = getelementptr i8, ptr %root, i64 %36
  %39 = load float, ptr %38, align 4
  %40 = call float @llvm.fma.f32(float %27, float %39, float %.05)
  %41 = add i32 %.06, -1
  %42 = add i32 %.07, 3
  %43 = add i64 %.0, 4
  %44 = icmp eq i32 %41, 0
  br i1 %44, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %40, %L2 ]
  %45 = mul i32 %10, %5
  %46 = add i32 %45, %15
  %47 = sext i32 %46 to i64
  %48 = mul i64 %47, 4
  %49 = add i64 %18, %48
  %50 = getelementptr i8, ptr %root8, i64 %48
  store float %.1, ptr %50, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_mm_gather(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 32
  %6 = load i32, ptr %5, align 4, !invariant.load !0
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
  %21 = load i64, ptr %1, align 8, !invariant.load !0
  %22 = load i64, ptr %4, align 8, !invariant.load !0
  %23 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %23 to ptr
  %24 = mul i32 %11, %6
  %25 = sext i32 %24 to i64
  %26 = mul i64 %25, 4
  %27 = add i64 %21, %26
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %6, %ft3 ], [ %40, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %39, %ft4 ]
  %.05 = phi i64 [ %22, %ft3 ], [ %42, %ft4 ]
  %.0 = phi i64 [ %27, %ft3 ], [ %41, %ft4 ]
  %28 = inttoptr i64 %.0 to ptr
  %29 = load float, ptr %28, align 4
  %30 = inttoptr i64 %.05 to ptr
  %31 = load i32, ptr %30, align 4
  %32 = mul i32 %31, %6
  %33 = add i32 %32, %16
  %34 = sext i32 %33 to i64
  %35 = mul i64 %34, 4
  %36 = add i64 %23, %35
  %37 = getelementptr i8, ptr %root, i64 %35
  %38 = load float, ptr %37, align 4
  %39 = call float @llvm.fma.f32(float %29, float %38, float %.06)
  %40 = add i32 %.07, -1
  %41 = add i64 %.0, 4
  %42 = add i64 %.05, 4
  %43 = icmp eq i32 %40, 0
  br i1 %43, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %39, %L2 ]
  %44 = mul i32 %11, %6
  %45 = add i32 %44, %16
  %46 = sext i32 %45 to i64
  %47 = mul i64 %46, 4
  %48 = add i64 %19, %47
  %49 = getelementptr i8, ptr %root8, i64 %47
  store float %.1, ptr %49, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_mm_three(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 32
  %6 = load i32, ptr %5, align 4, !invariant.load !0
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
  %root9 = inttoptr i64 %19 to ptr
  %20 = icmp slt i32 %6, 1
  br i1 %20, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %21 = load i64, ptr %1, align 8, !invariant.load !0
  %22 = load i64, ptr %4, align 8, !invariant.load !0
  %23 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %23 to ptr
  %24 = mul i32 %11, %6
  %25 = sext i32 %24 to i64
  %26 = mul i64 %25, 4
  %27 = add i64 %21, %26
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.08 = phi i32 [ %16, %ft3 ], [ %40, %ft4 ]
  %.07 = phi i32 [ %6, %ft3 ], [ %39, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %38, %ft4 ]
  %.05 = phi i64 [ %22, %ft3 ], [ %42, %ft4 ]
  %.0 = phi i64 [ %27, %ft3 ], [ %41, %ft4 ]
  %28 = inttoptr i64 %.0 to ptr
  %29 = load float, ptr %28, align 4
  %30 = sext i32 %.08 to i64
  %31 = mul i64 %30, 4
  %32 = add i64 %23, %31
  %33 = getelementptr i8, ptr %root, i64 %31
  %34 = load float, ptr %33, align 4
  %35 = fmul float %29, %34
  %36 = inttoptr i64 %.05 to ptr
  %37 = load float, ptr %36, align 4
  %38 = call float @llvm.fma.f32(float %35, float %37, float %.06)
  %39 = add i32 %.07, -1
  %40 = add i32 %.08, %6
  %41 = add i64 %.0, 4
  %42 = add i64 %.05, 4
  %43 = icmp eq i32 %39, 0
  br i1 %43, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %38, %L2 ]
  %44 = mul i32 %11, %6
  %45 = add i32 %44, %16
  %46 = sext i32 %45 to i64
  %47 = mul i64 %46, 4
  %48 = add i64 %19, %47
  %49 = getelementptr i8, ptr %root9, i64 %47
  store float %.1, ptr %49, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_mm_volatile(ptr noalias readonly %0, ptr %shared) #0 {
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
  %32 = load volatile float, ptr %31, align 4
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
define void @n_mm_selfread(ptr noalias readonly %0, ptr %shared) #0 {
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
  %root = inttoptr i64 %17 to ptr
  %18 = icmp slt i32 %4, 1
  br i1 %18, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %19 = load i64, ptr %1, align 8, !invariant.load !0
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
  %28 = add i64 %17, %27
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
  %41 = getelementptr i8, ptr %root, i64 %39
  store float %.1, ptr %41, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_mm_noguard(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = load i64, ptr %3, align 8, !invariant.load !0
  %root6 = inttoptr i64 %6 to ptr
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
  %17 = icmp slt i32 %5, 1
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %1, align 8, !invariant.load !0
  %19 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %19 to ptr
  %20 = mul i32 %11, %5
  %21 = sext i32 %20 to i64
  %22 = mul i64 %21, 4
  %23 = add i64 %18, %22
  br label %L1

L1:                                               ; preds = %ft2, %ft
  %.05 = phi i32 [ %16, %ft ], [ %33, %ft2 ]
  %.04 = phi i32 [ %5, %ft ], [ %32, %ft2 ]
  %.03 = phi float [ 0.000000e+00, %ft ], [ %31, %ft2 ]
  %.0 = phi i64 [ %23, %ft ], [ %34, %ft2 ]
  %24 = inttoptr i64 %.0 to ptr
  %25 = load float, ptr %24, align 4
  %26 = sext i32 %.05 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %19, %27
  %29 = getelementptr i8, ptr %root, i64 %27
  %30 = load float, ptr %29, align 4
  %31 = call float @llvm.fma.f32(float %25, float %30, float %.03)
  %32 = add i32 %.04, -1
  %33 = add i32 %.05, %5
  %34 = add i64 %.0, 4
  %35 = icmp eq i32 %32, 0
  br i1 %35, label %L, label %ft2

ft2:                                              ; preds = %L1
  br label %L1

L:                                                ; preds = %L1, %entry
  %.1 = phi float [ 0.000000e+00, %entry ], [ %31, %L1 ]
  %36 = mul i32 %11, %5
  %37 = add i32 %36, %16
  %38 = sext i32 %37 to i64
  %39 = mul i64 %38, 4
  %40 = add i64 %6, %39
  %41 = getelementptr i8, ptr %root6, i64 %39
  store float %.1, ptr %41, align 4
  ret void
}

; Function Attrs: nounwind
define void @n_mm_extrawrite(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.09 = phi i32 [ %15, %ft4 ], [ %35, %ft5 ]
  %.08 = phi i32 [ %5, %ft4 ], [ %34, %ft5 ]
  %.07 = phi float [ 0.000000e+00, %ft4 ], [ %33, %ft5 ]
  %.0 = phi i64 [ %25, %ft4 ], [ %36, %ft5 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load float, ptr %26, align 4
  %28 = sext i32 %.09 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load float, ptr %31, align 4
  %33 = call float @llvm.fma.f32(float %27, float %32, float %.07)
  %34 = add i32 %.08, -1
  %35 = add i32 %.09, %5
  %36 = add i64 %.0, 4
  %37 = icmp eq i32 %34, 0
  br i1 %37, label %L1, label %ft5

ft5:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %33, %L2 ]
  %38 = mul i32 %10, %5
  %39 = add i32 %38, %15
  %40 = sext i32 %39 to i64
  %41 = mul i64 %40, 4
  %42 = add i64 %18, %41
  %43 = getelementptr i8, ptr %root10, i64 %41
  store float %.1, ptr %43, align 4
  %44 = icmp eq i32 %10, %15
  br i1 %44, label %L3, label %ft6

ft6:                                              ; preds = %L1
  br label %L

L3:                                               ; preds = %L1
  %45 = inttoptr i64 %18 to ptr
  store i32 1065353216, ptr %45, align 4
  br label %L

L:                                                ; preds = %L3, %ft6, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_mm_trailing(ptr noalias readonly %0, ptr %shared) #0 {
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
  %38 = fcmp ogt float %.1, 5.000000e-01
  %39 = select i1 %38, float 0.000000e+00, float %.1
  %40 = mul i32 %10, %5
  %41 = add i32 %40, %15
  %42 = sext i32 %41 to i64
  %43 = mul i64 %42, 4
  %44 = add i64 %18, %43
  %45 = getelementptr i8, ptr %root8, i64 %43
  store float %39, ptr %45, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_mm_doubleacc(ptr noalias readonly %0, ptr %shared) #0 {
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
define void @n_mm_tiled_nobar(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = load i64, ptr %3, align 8, !invariant.load !0
  %root10 = inttoptr i64 %6 to ptr
  %7 = call i32 @gw.tid.x()
  %8 = call i32 @gw.tid.y()
  %9 = call i32 @gw.ctaid.y()
  %10 = shl i32 %9, 4
  %11 = select i1 true, i32 %10, i32 0
  %12 = add i32 %11, %8
  %13 = call i32 @gw.ctaid.x()
  %14 = shl i32 %13, 4
  %15 = select i1 true, i32 %14, i32 0
  %16 = add i32 %15, %7
  %17 = icmp slt i32 %5, 16
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %18 to ptr
  %19 = load i64, ptr %2, align 8, !invariant.load !0
  %root9 = inttoptr i64 %19 to ptr
  %20 = call i32 @llvm.umin.i32(i32 31, i32 31)
  %21 = ashr i32 %5, %20
  %22 = lshr i32 %21, 28
  %23 = select i1 true, i32 %22, i32 0
  %24 = add i32 %5, %23
  %25 = call i32 @llvm.umin.i32(i32 4, i32 31)
  %26 = ashr i32 %24, %25
  %27 = mul i32 %12, %5
  %28 = add i32 %27, %7
  %29 = sext i32 %8 to i64
  %30 = mul i64 %29, 64
  %31 = add i64 0, %30
  %32 = sext i32 %7 to i64
  %33 = mul i64 %32, 4
  %34 = add i64 %31, %33
  %35 = add i64 1024, %33
  %36 = add i64 %35, %30
  br label %L1

L1:                                               ; preds = %ft5, %ft
  %.08 = phi i32 [ 0, %ft ], [ %77, %ft5 ]
  %.07 = phi float [ 0.000000e+00, %ft ], [ %72, %ft5 ]
  %37 = shl i32 %.08, 4
  %38 = select i1 true, i32 %37, i32 0
  %39 = add i32 %28, %38
  %40 = sext i32 %39 to i64
  %41 = mul i64 %40, 4
  %42 = add i64 %18, %41
  %43 = getelementptr i8, ptr %root, i64 %41
  %44 = load float, ptr %43, align 4
  %45 = add i64 %34, 0
  %46 = trunc i64 %45 to i32
  %47 = zext i32 %46 to i64
  %48 = getelementptr i8, ptr %shared, i64 %47
  store float %44, ptr %48, align 4
  %49 = add i32 %38, %8
  %50 = mul i32 %49, %5
  %51 = add i32 %50, %16
  %52 = sext i32 %51 to i64
  %53 = mul i64 %52, 4
  %54 = add i64 %19, %53
  %55 = getelementptr i8, ptr %root9, i64 %53
  %56 = load float, ptr %55, align 4
  %57 = add i64 %36, 0
  %58 = trunc i64 %57 to i32
  %59 = zext i32 %58 to i64
  %60 = getelementptr i8, ptr %shared, i64 %59
  store float %56, ptr %60, align 4
  br label %L2

L2:                                               ; preds = %ft4, %L1
  %.1 = phi float [ %.07, %L1 ], [ %72, %ft4 ]
  %.06 = phi i64 [ %35, %L1 ], [ %75, %ft4 ]
  %.0 = phi i64 [ 0, %L1 ], [ %73, %ft4 ]
  %61 = add i64 %31, %.0
  %62 = add i64 %61, 0
  %63 = trunc i64 %62 to i32
  %64 = zext i32 %63 to i64
  %65 = getelementptr i8, ptr %shared, i64 %64
  %66 = load float, ptr %65, align 4
  %67 = add i64 %.06, 0
  %68 = trunc i64 %67 to i32
  %69 = zext i32 %68 to i64
  %70 = getelementptr i8, ptr %shared, i64 %69
  %71 = load float, ptr %70, align 4
  %72 = call float @llvm.fma.f32(float %66, float %71, float %.1)
  %73 = add i64 %.0, 4
  %74 = trunc i64 %73 to i32
  %75 = add i64 %.06, 64
  %76 = icmp eq i32 %74, 64
  br i1 %76, label %L3, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  call void @gw.barrier()
  %77 = add i32 %.08, 1
  %78 = icmp eq i32 %77, %26
  br i1 %78, label %L, label %ft5

ft5:                                              ; preds = %L3
  br label %L1

L:                                                ; preds = %L3, %entry
  %.2 = phi float [ 0.000000e+00, %entry ], [ %72, %L3 ]
  %79 = mul i32 %12, %5
  %80 = add i32 %79, %16
  %81 = sext i32 %80 to i64
  %82 = mul i64 %81, 4
  %83 = add i64 %6, %82
  %84 = getelementptr i8, ptr %root10, i64 %82
  store float %.2, ptr %84, align 4
  ret void
}

; Function Attrs: convergent nounwind
declare void @gw.barrier() #3

; Function Attrs: nounwind
define void @n_mm_tiled_overlap(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = load i64, ptr %3, align 8, !invariant.load !0
  %root11 = inttoptr i64 %6 to ptr
  %7 = call i32 @gw.tid.x()
  %8 = call i32 @gw.tid.y()
  %9 = call i32 @gw.ctaid.y()
  %10 = shl i32 %9, 4
  %11 = select i1 true, i32 %10, i32 0
  %12 = add i32 %11, %8
  %13 = call i32 @gw.ctaid.x()
  %14 = shl i32 %13, 4
  %15 = select i1 true, i32 %14, i32 0
  %16 = add i32 %15, %7
  %17 = icmp slt i32 %5, 16
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %18 to ptr
  %19 = load i64, ptr %2, align 8, !invariant.load !0
  %root10 = inttoptr i64 %19 to ptr
  %20 = call i32 @llvm.umin.i32(i32 31, i32 31)
  %21 = ashr i32 %5, %20
  %22 = lshr i32 %21, 28
  %23 = select i1 true, i32 %22, i32 0
  %24 = add i32 %5, %23
  %25 = call i32 @llvm.umin.i32(i32 4, i32 31)
  %26 = ashr i32 %24, %25
  %27 = mul i32 %12, %5
  %28 = add i32 %27, %7
  %29 = shl i32 %8, 3
  %30 = select i1 true, i32 %29, i32 0
  %31 = add i32 %30, %7
  %32 = sext i32 %31 to i64
  %33 = mul i64 %32, 4
  %34 = add i64 2048, %33
  %35 = sext i32 %30 to i64
  %36 = mul i64 %35, 4
  %37 = add i64 2048, %36
  %38 = shl i32 %5, 4
  %39 = select i1 true, i32 %38, i32 0
  br label %L1

L1:                                               ; preds = %ft5, %ft
  %.09 = phi i32 [ %16, %ft ], [ %69, %ft5 ]
  %.08 = phi i32 [ 0, %ft ], [ %68, %ft5 ]
  %.06 = phi float [ 0.000000e+00, %ft ], [ %63, %ft5 ]
  %40 = shl i32 %.08, 4
  %41 = select i1 true, i32 %40, i32 0
  %42 = add i32 %28, %41
  %43 = sext i32 %42 to i64
  %44 = mul i64 %43, 4
  %45 = add i64 %18, %44
  %46 = getelementptr i8, ptr %root, i64 %44
  %47 = load float, ptr %46, align 4
  %48 = add i64 %34, 0
  %49 = trunc i64 %48 to i32
  %50 = zext i32 %49 to i64
  %51 = getelementptr i8, ptr %shared, i64 %50
  store float %47, ptr %51, align 4
  call void @gw.barrier()
  br label %L2

L2:                                               ; preds = %ft4, %L1
  %.07 = phi i32 [ %.09, %L1 ], [ %66, %ft4 ]
  %.1 = phi float [ %.06, %L1 ], [ %63, %ft4 ]
  %.0 = phi i64 [ 0, %L1 ], [ %64, %ft4 ]
  %52 = add i64 %37, %.0
  %53 = add i64 %52, 0
  %54 = trunc i64 %53 to i32
  %55 = zext i32 %54 to i64
  %56 = getelementptr i8, ptr %shared, i64 %55
  %57 = load float, ptr %56, align 4
  %58 = sext i32 %.07 to i64
  %59 = mul i64 %58, 4
  %60 = add i64 %19, %59
  %61 = getelementptr i8, ptr %root10, i64 %59
  %62 = load float, ptr %61, align 4
  %63 = call float @llvm.fma.f32(float %57, float %62, float %.1)
  %64 = add i64 %.0, 4
  %65 = trunc i64 %64 to i32
  %66 = add i32 %.07, %5
  %67 = icmp eq i32 %65, 64
  br i1 %67, label %L3, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  call void @gw.barrier()
  %68 = add i32 %.08, 1
  %69 = add i32 %.09, %39
  %70 = icmp eq i32 %68, %26
  br i1 %70, label %L, label %ft5

ft5:                                              ; preds = %L3
  br label %L1

L:                                                ; preds = %L3, %entry
  %.2 = phi float [ 0.000000e+00, %entry ], [ %63, %L3 ]
  %71 = mul i32 %12, %5
  %72 = add i32 %71, %16
  %73 = sext i32 %72 to i64
  %74 = mul i64 %73, 4
  %75 = add i64 %6, %74
  %76 = getelementptr i8, ptr %root11, i64 %74
  store float %.2, ptr %76, align 4
  ret void
}

; Function Attrs: nounwind
define void @n_imm_shift(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.07 = phi i32 [ %15, %ft3 ], [ %38, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %37, %ft4 ]
  %.05 = phi i32 [ 0, %ft3 ], [ %36, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %39, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load i32, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load i32, ptr %31, align 4
  %33 = mul i32 %32, %27
  %34 = call i32 @llvm.umin.i32(i32 4, i32 31)
  %35 = ashr i32 %33, %34
  %36 = add i32 %35, %.05
  %37 = add i32 %.06, -1
  %38 = add i32 %.07, %5
  %39 = add i64 %.0, 4
  %40 = icmp eq i32 %37, 0
  br i1 %40, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ 0, %ft ], [ %36, %L2 ]
  %41 = mul i32 %10, %5
  %42 = add i32 %41, %15
  %43 = sext i32 %42 to i64
  %44 = mul i64 %43, 4
  %45 = add i64 %18, %44
  %46 = getelementptr i8, ptr %root8, i64 %44
  store i32 %.1, ptr %46, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_imm_sat(ptr noalias readonly %0, ptr %shared) #0 {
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
  %35 = call i32 @llvm.smin.i32(i32 %34, i32 1000000)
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

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smin.i32(i32, i32) #2

; Function Attrs: nounwind
define void @n_scan_reset(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.06 = phi i32 [ %14, %ft3 ], [ %20, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %19, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %21, %ft4 ]
  %15 = inttoptr i64 %.0 to ptr
  %16 = load float, ptr %15, align 4
  %17 = fcmp ogt float %16, 0x3FECCCCCC0000000
  %18 = select i1 %17, float 0.000000e+00, float %.05
  %19 = fadd float %16, %18
  %20 = add i32 %.06, -1
  %21 = add i64 %.0, 4
  %22 = icmp eq i32 %20, 0
  br i1 %22, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %19, %L2 ]
  %23 = sext i32 %9 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %11, %24
  %26 = getelementptr i8, ptr %root, i64 %24
  store float %.1, ptr %26, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_scan_usesi(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.06 = phi i32 [ %19, %ft3 ], [ %23, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %22, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %24, %ft4 ]
  %20 = inttoptr i64 %.0 to ptr
  %21 = load float, ptr %20, align 4
  %22 = call float @llvm.fma.f32(float %21, float %18, float %.05)
  %23 = add i32 %.06, -1
  %24 = add i64 %.0, 4
  %25 = icmp eq i32 %23, 0
  br i1 %25, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %22, %L2 ]
  %26 = sext i32 %9 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %11, %27
  %29 = getelementptr i8, ptr %root7, i64 %27
  store float %.1, ptr %29, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_scan_inplace(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = load i32, ptr %2, align 4, !invariant.load !0
  %4 = call i32 @gw.ctaid.x()
  %5 = call i32 @gw.ntid.x()
  %6 = call i32 @gw.tid.x()
  %7 = mul i32 %4, %5
  %8 = add i32 %7, %6
  %9 = icmp sge i32 %8, %3
  br i1 %9, label %L, label %ft

ft:                                               ; preds = %entry
  %10 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %10 to ptr
  %11 = icmp slt i32 %8, 0
  br i1 %11, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %12 = add i32 %8, 1
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %12, %ft3 ], [ %16, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %15, %ft4 ]
  %.0 = phi i64 [ %10, %ft3 ], [ %17, %ft4 ]
  %13 = inttoptr i64 %.0 to ptr
  %14 = load float, ptr %13, align 4
  %15 = fadd float %.05, %14
  %16 = add i32 %.06, -1
  %17 = add i64 %.0, 4
  %18 = icmp eq i32 %16, 0
  br i1 %18, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %15, %L2 ]
  %19 = sext i32 %8 to i64
  %20 = mul i64 %19, 4
  %21 = add i64 %10, %20
  %22 = getelementptr i8, ptr %root, i64 %20
  store float %.1, ptr %22, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_scan_step2(ptr noalias readonly %0, ptr %shared) #0 {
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
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ 0, %ft3 ], [ %17, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %16, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %18, %ft4 ]
  %14 = inttoptr i64 %.0 to ptr
  %15 = load float, ptr %14, align 4
  %16 = fadd float %.05, %15
  %17 = add i32 %.06, 2
  %18 = add i64 %.0, 8
  %19 = icmp sgt i32 %17, %9
  br i1 %19, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %16, %L2 ]
  %20 = sext i32 %9 to i64
  %21 = mul i64 %20, 4
  %22 = add i64 %11, %21
  %23 = getelementptr i8, ptr %root, i64 %21
  store float %.1, ptr %23, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_suffix(ptr noalias readonly %0, ptr %shared) #0 {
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
define void @n_hist_nonatomic(ptr noalias readonly %0, ptr %shared) #0 {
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
  %22 = load i32, ptr %21, align 4
  %23 = add i32 %22, 1
  %24 = getelementptr i8, ptr %root1, i64 %19
  store i32 %23, ptr %24, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_hist_pos(ptr noalias readonly %0, ptr %shared) #0 {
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
  %18 = shl i32 %9, 8
  %19 = select i1 true, i32 %18, i32 0
  %20 = and i32 %19, 768
  %21 = or i32 %20, %17
  %22 = zext i32 %21 to i64
  %23 = mul i64 %22, 4
  %24 = add i64 %12, %23
  %25 = getelementptr i8, ptr %root1, i64 %23
  %26 = atomicrmw add ptr %25, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_hist_two(ptr noalias readonly %0, ptr %shared) #0 {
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
  %10 = add i32 %9, 1
  %11 = icmp sge i32 %10, %4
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
define void @n_hist_unbounded(ptr noalias readonly %0, ptr %shared) #0 {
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
  %18 = sext i32 %17 to i64
  %19 = mul i64 %18, 4
  %20 = add i64 %12, %19
  %21 = getelementptr i8, ptr %root1, i64 %19
  %22 = atomicrmw add ptr %21, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_hist_ret(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %12 to ptr
  %13 = load i64, ptr %3, align 8, !invariant.load !0
  %root2 = inttoptr i64 %13 to ptr
  %14 = load i64, ptr %2, align 8, !invariant.load !0
  %root1 = inttoptr i64 %14 to ptr
  %15 = sext i32 %10 to i64
  %16 = add i64 %12, %15
  %17 = getelementptr i8, ptr %root, i64 %15
  %18 = load i8, ptr %17, align 1
  %19 = zext i8 %18 to i32
  %20 = zext i32 %19 to i64
  %21 = mul i64 %20, 4
  %22 = add i64 %14, %21
  %23 = getelementptr i8, ptr %root1, i64 %21
  %24 = atomicrmw add ptr %23, i32 1 syncscope("gw.device") monotonic, align 4
  %25 = sext i32 %10 to i64
  %26 = mul i64 %25, 4
  %27 = add i64 %13, %26
  %28 = getelementptr i8, ptr %root2, i64 %26
  store i32 %24, ptr %28, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_dft_nohalf(ptr noalias readonly %0, ptr %shared) #0 {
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
  %34 = inttoptr i64 %.08 to ptr
  %35 = getelementptr i8, ptr %34, i64 -4
  %36 = load float, ptr %35, align 4
  %37 = getelementptr inbounds i8, ptr %35, i64 4
  %38 = load float, ptr %37, align 4
  store float %33, ptr %4, align 4
  %39 = load float, ptr %4, align 4
  %40 = call float @__gw_cosf(float %39)
  store float %40, ptr %5, align 4
  %41 = load float, ptr %5, align 4
  store float %33, ptr %6, align 4
  %42 = load float, ptr %6, align 4
  %43 = call float @__gw_sinf(float %42)
  store float %43, ptr %7, align 4
  %44 = load float, ptr %7, align 4
  %45 = fmul float %38, %44
  %46 = fneg float %45
  %47 = call float @llvm.fma.f32(float %36, float %41, float %46)
  %48 = fadd float %.010, %47
  %49 = fmul float %36, %44
  %50 = call float @llvm.fma.f32(float %41, float %38, float %49)
  %51 = fadd float %.011, %50
  %52 = add i32 %.013, -1
  %53 = add i64 %.08, 8
  %54 = add i64 %.09, %18
  %55 = icmp eq i32 %52, 0
  br i1 %55, label %L1, label %ft6

ft6:                                              ; preds = %L4
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.013 = phi i32 [ %8, %ft5 ], [ %52, %ft6 ]
  %.011 = phi float [ 0.000000e+00, %ft5 ], [ %51, %ft6 ]
  %.010 = phi float [ 0.000000e+00, %ft5 ], [ %48, %ft6 ]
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
  %.112 = phi float [ 0.000000e+00, %ft ], [ %51, %L4 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %48, %L4 ]
  %65 = sext i32 %13 to i64
  %66 = mul i64 %65, 8
  %67 = add i64 %15, %66
  %68 = getelementptr i8, ptr %root, i64 %66
  store float %.1, ptr %68, align 4
  %69 = getelementptr inbounds i8, ptr %68, i64 4
  store float %.112, ptr %69, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind willreturn memory(none)
declare float @__gw_cosf(float) #1

; Function Attrs: nounwind willreturn memory(none)
declare float @__gw_sinf(float) #1

; Function Attrs: nounwind
define void @n_dft_sign(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.0 = phi i64 [ %30, %L3 ], [ %63, %ft7 ]
  %31 = sitofp i64 %.0 to float
  %32 = fmul float %31, 0xC01921FB60000000
  %33 = fdiv float %32, %20
  %34 = inttoptr i64 %.08 to ptr
  %35 = getelementptr i8, ptr %34, i64 -4
  %36 = load float, ptr %35, align 4
  %37 = getelementptr inbounds i8, ptr %35, i64 4
  %38 = load float, ptr %37, align 4
  store float %33, ptr %4, align 4
  %39 = load float, ptr %4, align 4
  %40 = call float @__gw_cosf(float %39)
  store float %40, ptr %5, align 4
  %41 = load float, ptr %5, align 4
  store float %33, ptr %6, align 4
  %42 = load float, ptr %6, align 4
  %43 = call float @__gw_sinf(float %42)
  store float %43, ptr %7, align 4
  %44 = load float, ptr %7, align 4
  %45 = fmul float %38, %44
  %46 = call float @llvm.fma.f32(float %36, float %41, float %45)
  %47 = fadd float %.010, %46
  %48 = fmul float %36, %44
  %49 = call float @llvm.fma.f32(float %41, float %38, float %48)
  %50 = fadd float %.011, %49
  %51 = add i32 %.013, -1
  %52 = add i64 %.08, 8
  %53 = add i64 %.09, %18
  %54 = icmp eq i32 %51, 0
  br i1 %54, label %L1, label %ft6

ft6:                                              ; preds = %L4
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.013 = phi i32 [ %8, %ft5 ], [ %51, %ft6 ]
  %.011 = phi float [ 0.000000e+00, %ft5 ], [ %50, %ft6 ]
  %.010 = phi float [ 0.000000e+00, %ft5 ], [ %47, %ft6 ]
  %.09 = phi i64 [ 0, %ft5 ], [ %53, %ft6 ]
  %.08 = phi i64 [ %21, %ft5 ], [ %52, %ft6 ]
  %55 = and i64 %.09, -4294967296
  %56 = icmp ne i64 %55, 0
  br i1 %56, label %L3, label %ft7

ft7:                                              ; preds = %L2
  %57 = trunc i64 %.09 to i32
  %58 = icmp eq i32 %22, 0
  %59 = or i1 %58, false
  %60 = select i1 %59, i32 1, i32 %22
  %61 = urem i32 %57, %60
  %62 = select i1 %58, i32 %57, i32 %61
  %63 = zext i32 %62 to i64
  br label %L4

L1:                                               ; preds = %L4, %ft
  %.112 = phi float [ 0.000000e+00, %ft ], [ %50, %L4 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %47, %L4 ]
  %64 = sext i32 %13 to i64
  %65 = mul i64 %64, 8
  %66 = add i64 %15, %65
  %67 = getelementptr i8, ptr %root, i64 %65
  store float %.1, ptr %67, align 4
  %68 = getelementptr inbounds i8, ptr %67, i64 4
  store float %.112, ptr %68, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_dct(ptr noalias readonly %0, ptr %shared) #0 {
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
define void @n_dft_window(ptr noalias readonly %0, ptr %shared) #0 {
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
  %16 = icmp slt i32 %8, 2
  br i1 %16, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %17 = load i64, ptr %1, align 8, !invariant.load !0
  %18 = sext i32 %13 to i64
  %19 = zext i32 %8 to i64
  %20 = sitofp i32 %8 to float
  %21 = add i32 %8, -1
  %22 = add i64 %17, 12
  %23 = trunc i64 %19 to i32
  br label %L2

L3:                                               ; preds = %L2
  %24 = icmp eq i64 %19, 0
  %25 = icmp eq i64 %.09, -9223372036854775808
  %26 = icmp eq i64 %19, -1
  %27 = and i1 %25, %26
  %28 = or i1 %24, %27
  %29 = select i1 %28, i64 1, i64 %19
  %30 = srem i64 %.09, %29
  %31 = select i1 %24, i64 %.09, i64 %30
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.0 = phi i64 [ %31, %L3 ], [ %65, %ft7 ]
  %32 = sitofp i64 %.0 to float
  %33 = fmul float %32, 0xC01921FB60000000
  %34 = fdiv float %33, %20
  %35 = inttoptr i64 %.08 to ptr
  %36 = getelementptr i8, ptr %35, i64 -4
  %37 = load float, ptr %36, align 4
  %38 = getelementptr inbounds i8, ptr %36, i64 4
  %39 = load float, ptr %38, align 4
  store float %34, ptr %4, align 4
  %40 = load float, ptr %4, align 4
  %41 = call float @__gw_cosf(float %40)
  store float %41, ptr %5, align 4
  %42 = load float, ptr %5, align 4
  store float %34, ptr %6, align 4
  %43 = load float, ptr %6, align 4
  %44 = call float @__gw_sinf(float %43)
  store float %44, ptr %7, align 4
  %45 = load float, ptr %7, align 4
  %46 = fmul float %39, %45
  %47 = fneg float %46
  %48 = call float @llvm.fma.f32(float %37, float %42, float %47)
  %49 = fadd float %.010, %48
  %50 = fmul float %37, %45
  %51 = call float @llvm.fma.f32(float %42, float %39, float %50)
  %52 = fadd float %.011, %51
  %53 = add i32 %.013, -1
  %54 = add i64 %.08, 8
  %55 = add i64 %.09, %18
  %56 = icmp eq i32 %53, 0
  br i1 %56, label %L1, label %ft6

ft6:                                              ; preds = %L4
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.013 = phi i32 [ %21, %ft5 ], [ %53, %ft6 ]
  %.011 = phi float [ 0.000000e+00, %ft5 ], [ %52, %ft6 ]
  %.010 = phi float [ 0.000000e+00, %ft5 ], [ %49, %ft6 ]
  %.09 = phi i64 [ %18, %ft5 ], [ %55, %ft6 ]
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
  %.112 = phi float [ 0.000000e+00, %ft ], [ %52, %L4 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %49, %L4 ]
  %66 = sext i32 %13 to i64
  %67 = mul i64 %66, 8
  %68 = add i64 %15, %67
  %69 = getelementptr i8, ptr %root, i64 %67
  store float %.1, ptr %69, align 4
  %70 = getelementptr inbounds i8, ptr %69, i64 4
  store float %.112, ptr %70, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_dft_modm(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = add i32 %8, 1
  %20 = zext i32 %19 to i64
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
  %35 = inttoptr i64 %.08 to ptr
  %36 = getelementptr i8, ptr %35, i64 -4
  %37 = load float, ptr %36, align 4
  %38 = getelementptr inbounds i8, ptr %36, i64 4
  %39 = load float, ptr %38, align 4
  store float %34, ptr %4, align 4
  %40 = load float, ptr %4, align 4
  %41 = call float @__gw_cosf(float %40)
  store float %41, ptr %5, align 4
  %42 = load float, ptr %5, align 4
  store float %34, ptr %6, align 4
  %43 = load float, ptr %6, align 4
  %44 = call float @__gw_sinf(float %43)
  store float %44, ptr %7, align 4
  %45 = load float, ptr %7, align 4
  %46 = fmul float %39, %45
  %47 = fneg float %46
  %48 = call float @llvm.fma.f32(float %37, float %42, float %47)
  %49 = fadd float %.010, %48
  %50 = fmul float %37, %45
  %51 = call float @llvm.fma.f32(float %42, float %39, float %50)
  %52 = fadd float %.011, %51
  %53 = add i32 %.013, -1
  %54 = add i64 %.08, 8
  %55 = add i64 %.09, %18
  %56 = icmp eq i32 %53, 0
  br i1 %56, label %L1, label %ft6

ft6:                                              ; preds = %L4
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.013 = phi i32 [ %8, %ft5 ], [ %53, %ft6 ]
  %.011 = phi float [ 0.000000e+00, %ft5 ], [ %52, %ft6 ]
  %.010 = phi float [ 0.000000e+00, %ft5 ], [ %49, %ft6 ]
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
  %.112 = phi float [ 0.000000e+00, %ft ], [ %52, %L4 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %49, %L4 ]
  %66 = sext i32 %13 to i64
  %67 = mul i64 %66, 8
  %68 = add i64 %15, %67
  %69 = getelementptr i8, ptr %root, i64 %67
  store float %.1, ptr %69, align 4
  %70 = getelementptr inbounds i8, ptr %69, i64 4
  store float %.112, ptr %70, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_box_clamp(ptr noalias readonly %0, ptr %shared) #0 {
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
  br i1 %23, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %24 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %24 to ptr
  %25 = sub i32 0, %21
  %26 = add i32 %7, -1
  %27 = add i32 %6, -1
  %28 = shl i32 %21, 1
  %29 = select i1 true, i32 %28, i32 0
  %30 = or i32 %29, 1
  %31 = sub i32 %17, %21
  br label %L2

L2:                                               ; preds = %ft7, %ft5
  %.010 = phi i32 [ %25, %ft5 ], [ %48, %ft7 ]
  %.0 = phi float [ 0.000000e+00, %ft5 ], [ %44, %ft7 ]
  %32 = add i32 %.010, %12
  %33 = call i32 @llvm.smax.i32(i32 %32, i32 0)
  %34 = call i32 @llvm.smin.i32(i32 %33, i32 %26)
  %35 = mul i32 %34, %6
  br label %L3

L3:                                               ; preds = %ft6, %L2
  %.09 = phi i32 [ %31, %L2 ], [ %46, %ft6 ]
  %.08 = phi i32 [ %30, %L2 ], [ %45, %ft6 ]
  %.1 = phi float [ %.0, %L2 ], [ %44, %ft6 ]
  %36 = call i32 @llvm.smax.i32(i32 %.09, i32 0)
  %37 = call i32 @llvm.smin.i32(i32 %36, i32 %27)
  %38 = add i32 %37, %35
  %39 = sext i32 %38 to i64
  %40 = mul i64 %39, 4
  %41 = add i64 %24, %40
  %42 = getelementptr i8, ptr %root, i64 %40
  %43 = load float, ptr %42, align 4
  %44 = fadd float %.1, %43
  %45 = add i32 %.08, -1
  %46 = add i32 %.09, 1
  %47 = icmp eq i32 %45, 0
  br i1 %47, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L3

L4:                                               ; preds = %L3
  %48 = add i32 %.010, 1
  %49 = icmp eq i32 %.010, %21
  br i1 %49, label %L1, label %ft7

ft7:                                              ; preds = %L4
  br label %L2

L1:                                               ; preds = %L4, %ft
  %.2 = phi float [ 0.000000e+00, %ft ], [ %44, %L4 ]
  %50 = mul i32 %12, %6
  %51 = add i32 %50, %17
  %52 = sext i32 %51 to i64
  %53 = mul i64 %52, 4
  %54 = add i64 %22, %53
  %55 = getelementptr i8, ptr %root11, i64 %53
  store float %.2, ptr %55, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_box_median(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = load i32, ptr %5, align 4, !invariant.load !0
  %7 = load i32, ptr %4, align 4, !invariant.load !0
  %8 = load i32, ptr %3, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.y()
  %10 = call i32 @gw.ntid.y()
  %11 = call i32 @gw.tid.y()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = call i32 @gw.ctaid.x()
  %15 = call i32 @gw.ntid.x()
  %16 = call i32 @gw.tid.x()
  %17 = mul i32 %14, %15
  %18 = add i32 %17, %16
  %19 = call i32 @llvm.smin.i32(i32 %13, i32 %18)
  %20 = icmp sge i32 %19, %6
  %21 = sub i32 %8, %6
  %22 = icmp slt i32 %13, %21
  %23 = sub i32 %7, %6
  %24 = icmp slt i32 %18, %23
  %25 = and i1 %22, %24
  %26 = and i1 %25, %20
  %27 = xor i1 %26, true
  br i1 %27, label %L, label %ft

ft:                                               ; preds = %entry
  br label %L1

L1:                                               ; preds = %ft
  %28 = load i64, ptr %2, align 8, !invariant.load !0
  %root13 = inttoptr i64 %28 to ptr
  %29 = icmp slt i32 %6, 0
  br i1 %29, label %L2, label %ft6

ft6:                                              ; preds = %L1
  %30 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %30 to ptr
  %31 = sub i32 0, %6
  %32 = shl i32 %6, 1
  %33 = select i1 true, i32 %32, i32 0
  %34 = or i32 %33, 1
  %35 = sub i32 %13, %6
  %36 = mul i32 %7, %35
  %37 = add i32 %36, %18
  %38 = sub i32 %37, %6
  br label %L3

L3:                                               ; preds = %ft8, %ft6
  %.012 = phi i32 [ %38, %ft6 ], [ %49, %ft8 ]
  %.011 = phi i32 [ %31, %ft6 ], [ %48, %ft8 ]
  %.0 = phi float [ 0.000000e+00, %ft6 ], [ %44, %ft8 ]
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.010 = phi i32 [ %.012, %L3 ], [ %46, %ft7 ]
  %.09 = phi i32 [ %34, %L3 ], [ %45, %ft7 ]
  %.1 = phi float [ %.0, %L3 ], [ %44, %ft7 ]
  %39 = sext i32 %.010 to i64
  %40 = mul i64 %39, 4
  %41 = add i64 %30, %40
  %42 = getelementptr i8, ptr %root, i64 %40
  %43 = load float, ptr %42, align 4
  %44 = call float @gw.fmax.f32(float %.1, float %43)
  %45 = add i32 %.09, -1
  %46 = add i32 %.010, 1
  %47 = icmp eq i32 %45, 0
  br i1 %47, label %L5, label %ft7

ft7:                                              ; preds = %L4
  br label %L4

L5:                                               ; preds = %L4
  %48 = add i32 %.011, 1
  %49 = add i32 %.012, %7
  %50 = icmp eq i32 %.011, %6
  br i1 %50, label %L2, label %ft8

ft8:                                              ; preds = %L5
  br label %L3

L2:                                               ; preds = %L5, %L1
  %.2 = phi float [ 0.000000e+00, %L1 ], [ %44, %L5 ]
  %51 = mul i32 %13, %7
  %52 = add i32 %51, %18
  %53 = sext i32 %52 to i64
  %54 = mul i64 %53, 4
  %55 = add i64 %28, %54
  %56 = getelementptr i8, ptr %root13, i64 %54
  store float %.2, ptr %56, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind willreturn memory(none)
declare float @gw.fmax.f32(float, float) #1

; Function Attrs: nounwind
define void @n_box_disc(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = load i32, ptr %5, align 4, !invariant.load !0
  %7 = load i32, ptr %4, align 4, !invariant.load !0
  %8 = load i32, ptr %3, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.y()
  %10 = call i32 @gw.ntid.y()
  %11 = call i32 @gw.tid.y()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = call i32 @gw.ctaid.x()
  %15 = call i32 @gw.ntid.x()
  %16 = call i32 @gw.tid.x()
  %17 = mul i32 %14, %15
  %18 = add i32 %17, %16
  %19 = call i32 @llvm.smin.i32(i32 %13, i32 %18)
  %20 = icmp sge i32 %19, %6
  %21 = sub i32 %8, %6
  %22 = icmp slt i32 %13, %21
  %23 = sub i32 %7, %6
  %24 = icmp slt i32 %18, %23
  %25 = and i1 %22, %24
  %26 = and i1 %25, %20
  %27 = xor i1 %26, true
  br i1 %27, label %L, label %ft

ft:                                               ; preds = %entry
  br label %L1

L1:                                               ; preds = %ft
  %28 = load i64, ptr %2, align 8, !invariant.load !0
  %root16 = inttoptr i64 %28 to ptr
  %29 = icmp slt i32 %6, 0
  br i1 %29, label %L2, label %ft7

ft7:                                              ; preds = %L1
  %30 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %30 to ptr
  %31 = sub i32 0, %6
  %32 = mul i32 %6, %6
  %33 = shl i32 %6, 1
  %34 = select i1 true, i32 %33, i32 0
  %35 = or i32 %34, 1
  %36 = sub i32 %13, %6
  %37 = mul i32 %7, %36
  %38 = add i32 %37, %18
  %39 = sub i32 %38, %6
  br label %L3

L4:                                               ; preds = %L6
  %40 = add i32 %.014, 1
  %41 = add i32 %.015, %7
  %42 = icmp eq i32 %.014, %6
  br i1 %42, label %L2, label %ft8

ft8:                                              ; preds = %L4
  br label %L3

L3:                                               ; preds = %ft8, %ft7
  %.015 = phi i32 [ %39, %ft7 ], [ %41, %ft8 ]
  %.014 = phi i32 [ %31, %ft7 ], [ %40, %ft8 ]
  %.0 = phi float [ 0.000000e+00, %ft7 ], [ %.1, %ft8 ]
  %43 = mul i32 %.014, %.014
  br label %L5

L6:                                               ; preds = %ft10, %L5
  %.1 = phi float [ %.2, %L5 ], [ %56, %ft10 ]
  %44 = add i32 %.011, 1
  %45 = add i32 %.012, -1
  %46 = add i32 %.013, 1
  %47 = icmp eq i32 %45, 0
  br i1 %47, label %L4, label %ft9

ft9:                                              ; preds = %L6
  br label %L5

L5:                                               ; preds = %ft9, %L3
  %.013 = phi i32 [ %.015, %L3 ], [ %46, %ft9 ]
  %.012 = phi i32 [ %35, %L3 ], [ %45, %ft9 ]
  %.011 = phi i32 [ %31, %L3 ], [ %44, %ft9 ]
  %.2 = phi float [ %.0, %L3 ], [ %.1, %ft9 ]
  %48 = mul i32 %.011, %.011
  %49 = add i32 %48, %43
  %50 = icmp ugt i32 %49, %32
  br i1 %50, label %L6, label %ft10

ft10:                                             ; preds = %L5
  %51 = sext i32 %.013 to i64
  %52 = mul i64 %51, 4
  %53 = add i64 %30, %52
  %54 = getelementptr i8, ptr %root, i64 %52
  %55 = load float, ptr %54, align 4
  %56 = fadd float %.2, %55
  br label %L6

L2:                                               ; preds = %L4, %L1
  %.3 = phi float [ 0.000000e+00, %L1 ], [ %.1, %L4 ]
  %57 = mul i32 %13, %7
  %58 = add i32 %57, %18
  %59 = sext i32 %58 to i64
  %60 = mul i64 %59, 4
  %61 = add i64 %28, %60
  %62 = getelementptr i8, ptr %root16, i64 %60
  store float %.3, ptr %62, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_box_dilated(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = load i32, ptr %5, align 4, !invariant.load !0
  %7 = load i32, ptr %4, align 4, !invariant.load !0
  %8 = load i32, ptr %3, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.y()
  %10 = call i32 @gw.ntid.y()
  %11 = call i32 @gw.tid.y()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = call i32 @gw.ctaid.x()
  %15 = call i32 @gw.ntid.x()
  %16 = call i32 @gw.tid.x()
  %17 = mul i32 %14, %15
  %18 = add i32 %17, %16
  %19 = shl i32 %6, 1
  %20 = select i1 true, i32 %19, i32 0
  %21 = call i32 @llvm.smin.i32(i32 %13, i32 %18)
  %22 = icmp sge i32 %21, %20
  %23 = sub i32 %8, %20
  %24 = icmp slt i32 %13, %23
  %25 = sub i32 %7, %20
  %26 = icmp slt i32 %18, %25
  %27 = and i1 %24, %26
  %28 = and i1 %27, %22
  %29 = xor i1 %28, true
  br i1 %29, label %L, label %ft

ft:                                               ; preds = %entry
  br label %L1

L1:                                               ; preds = %ft
  %30 = load i64, ptr %2, align 8, !invariant.load !0
  %root13 = inttoptr i64 %30 to ptr
  %31 = icmp slt i32 %6, 0
  br i1 %31, label %L2, label %ft6

ft6:                                              ; preds = %L1
  %32 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %32 to ptr
  %33 = sub i32 0, %6
  %34 = add i32 %20, 1
  %35 = sub i32 %13, %20
  %36 = mul i32 %7, %35
  %37 = add i32 %36, %18
  %38 = sub i32 %37, %20
  %39 = shl i32 %7, 1
  %40 = select i1 true, i32 %39, i32 0
  br label %L3

L3:                                               ; preds = %ft8, %ft6
  %.012 = phi i32 [ %38, %ft6 ], [ %51, %ft8 ]
  %.011 = phi i32 [ %33, %ft6 ], [ %50, %ft8 ]
  %.0 = phi float [ 0.000000e+00, %ft6 ], [ %46, %ft8 ]
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.010 = phi i32 [ %.012, %L3 ], [ %48, %ft7 ]
  %.09 = phi i32 [ %34, %L3 ], [ %47, %ft7 ]
  %.1 = phi float [ %.0, %L3 ], [ %46, %ft7 ]
  %41 = sext i32 %.010 to i64
  %42 = mul i64 %41, 4
  %43 = add i64 %32, %42
  %44 = getelementptr i8, ptr %root, i64 %42
  %45 = load float, ptr %44, align 4
  %46 = fadd float %.1, %45
  %47 = add i32 %.09, -1
  %48 = add i32 %.010, 2
  %49 = icmp eq i32 %47, 0
  br i1 %49, label %L5, label %ft7

ft7:                                              ; preds = %L4
  br label %L4

L5:                                               ; preds = %L4
  %50 = add i32 %.011, 1
  %51 = add i32 %.012, %40
  %52 = icmp eq i32 %.011, %6
  br i1 %52, label %L2, label %ft8

ft8:                                              ; preds = %L5
  br label %L3

L2:                                               ; preds = %L5, %L1
  %.2 = phi float [ 0.000000e+00, %L1 ], [ %46, %L5 ]
  %53 = mul i32 %13, %7
  %54 = add i32 %53, %18
  %55 = sext i32 %54 to i64
  %56 = mul i64 %55, 4
  %57 = add i64 %30, %56
  %58 = getelementptr i8, ptr %root13, i64 %56
  store float %.2, ptr %58, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_bilateral(ptr noalias readonly %0, ptr %shared) #0 {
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
  %30 = mul i32 %14, %8
  %31 = add i32 %30, %19
  %32 = sext i32 %31 to i64
  %33 = icmp slt i32 %7, 0
  br i1 %33, label %L2, label %ft6

ft6:                                              ; preds = %L1
  %34 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %34 to ptr
  %35 = load i64, ptr %2, align 8, !invariant.load !0
  %36 = sext i32 %31 to i64
  %37 = mul i64 %36, 4
  %38 = add i64 %34, %37
  %39 = getelementptr i8, ptr %root, i64 %37
  %40 = load float, ptr %39, align 4
  %41 = shl i32 %7, 1
  %42 = select i1 true, i32 %41, i32 0
  %43 = or i32 %42, 1
  %44 = call i32 @llvm.smax.i32(i32 %42, i32 0)
  %45 = or i32 %44, 1
  %46 = sub i32 %14, %7
  %47 = mul i32 %8, %46
  %48 = add i32 %47, %19
  %49 = sub i32 %48, %7
  br label %L3

L3:                                               ; preds = %ft8, %ft6
  %.014 = phi i32 [ %49, %ft6 ], [ %68, %ft8 ]
  %.013 = phi i32 [ 0, %ft6 ], [ %67, %ft8 ]
  %.012 = phi i32 [ 0, %ft6 ], [ %66, %ft8 ]
  %.09 = phi float [ 0.000000e+00, %ft6 ], [ %61, %ft8 ]
  %50 = zext i32 %.013 to i64
  %51 = mul i64 %50, 4
  %52 = add i64 %35, %51
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.011 = phi i32 [ %.014, %L3 ], [ %64, %ft7 ]
  %.010 = phi i32 [ %45, %L3 ], [ %62, %ft7 ]
  %.1 = phi float [ %.09, %L3 ], [ %61, %ft7 ]
  %.0 = phi i64 [ %52, %L3 ], [ %63, %ft7 ]
  %53 = sext i32 %.011 to i64
  %54 = mul i64 %53, 4
  %55 = add i64 %34, %54
  %56 = getelementptr i8, ptr %root, i64 %54
  %57 = load float, ptr %56, align 4
  %58 = inttoptr i64 %.0 to ptr
  %59 = load float, ptr %58, align 4
  %60 = fmul float %57, %59
  %61 = call float @llvm.fma.f32(float %40, float %60, float %.1)
  %62 = add i32 %.010, -1
  %63 = add i64 %.0, 4
  %64 = add i32 %.011, 1
  %65 = icmp eq i32 %62, 0
  br i1 %65, label %L5, label %ft7

ft7:                                              ; preds = %L4
  br label %L4

L5:                                               ; preds = %L4
  %66 = add i32 %.012, 1
  %67 = add i32 %.013, %43
  %68 = add i32 %.014, %8
  %69 = icmp eq i32 %.012, %44
  br i1 %69, label %L2, label %ft8

ft8:                                              ; preds = %L5
  br label %L3

L2:                                               ; preds = %L5, %L1
  %.2 = phi float [ 0.000000e+00, %L1 ], [ %61, %L5 ]
  %70 = shl i64 %32, 2
  %71 = select i1 true, i64 %70, i64 0
  %72 = add i64 %29, %71
  %73 = getelementptr i8, ptr %root15, i64 %71
  store float %.2, ptr %73, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_nbody_r2(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.010 = phi i32 [ %5, %ft3 ], [ %51, %ft4 ]
  %.08 = phi float [ 0.000000e+00, %ft3 ], [ %48, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %49, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %50, %ft4 ]
  %.0 = phi i64 [ %27, %ft3 ], [ %52, %ft4 ]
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
  %48 = call float @llvm.fma.f32(float %37, float %47, float %.08)
  %49 = call float @llvm.fma.f32(float %38, float %47, float %.06)
  %50 = call float @llvm.fma.f32(float %39, float %47, float %.05)
  %51 = add i32 %.010, -1
  %52 = add i64 %.0, 16
  %53 = icmp eq i32 %51, 0
  br i1 %53, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.19 = phi float [ 0.000000e+00, %ft ], [ %48, %L2 ]
  %.17 = phi float [ 0.000000e+00, %ft ], [ %49, %L2 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %50, %L2 ]
  %54 = shl i64 %13, 4
  %55 = select i1 true, i64 %54, i64 0
  %56 = add i64 %12, %55
  %57 = getelementptr i8, ptr %root11, i64 %55
  store float %.19, ptr %57, align 4
  %58 = getelementptr inbounds i8, ptr %57, i64 4
  store float %.17, ptr %58, align 4
  %59 = getelementptr inbounds i8, ptr %57, i64 8
  store float %.1, ptr %59, align 4
  %60 = getelementptr inbounds i8, ptr %57, i64 12
  store float 0.000000e+00, ptr %60, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.sqrt.f32(float) #2

; Function Attrs: nounwind
define void @n_nbody_aniso(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.010 = phi i32 [ %5, %ft3 ], [ %53, %ft4 ]
  %.08 = phi float [ 0.000000e+00, %ft3 ], [ %50, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %51, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %52, %ft4 ]
  %.0 = phi i64 [ %27, %ft3 ], [ %54, %ft4 ]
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
  %42 = fadd float %39, %39
  %43 = call float @llvm.fma.f32(float %39, float %42, float %41)
  %44 = fadd float %43, %15
  %45 = call float @llvm.sqrt.f32(float %44)
  %46 = fdiv float 1.000000e+00, %45
  %47 = fmul float %36, %46
  %48 = fmul float %46, %47
  %49 = fmul float %46, %48
  %50 = call float @llvm.fma.f32(float %37, float %49, float %.08)
  %51 = call float @llvm.fma.f32(float %38, float %49, float %.06)
  %52 = call float @llvm.fma.f32(float %39, float %49, float %.05)
  %53 = add i32 %.010, -1
  %54 = add i64 %.0, 16
  %55 = icmp eq i32 %53, 0
  br i1 %55, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.19 = phi float [ 0.000000e+00, %ft ], [ %50, %L2 ]
  %.17 = phi float [ 0.000000e+00, %ft ], [ %51, %L2 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %52, %L2 ]
  %56 = shl i64 %13, 4
  %57 = select i1 true, i64 %56, i64 0
  %58 = add i64 %12, %57
  %59 = getelementptr i8, ptr %root11, i64 %57
  store float %.19, ptr %59, align 4
  %60 = getelementptr inbounds i8, ptr %59, i64 4
  store float %.17, ptr %60, align 4
  %61 = getelementptr inbounds i8, ptr %59, i64 8
  store float %.1, ptr %61, align 4
  %62 = getelementptr inbounds i8, ptr %59, i64 12
  store float 0.000000e+00, ptr %62, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_transpose_cond(ptr noalias readonly %0, ptr %shared) #0 {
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
  %17 = icmp sge i32 %11, %6
  %18 = icmp sge i32 %16, %5
  %19 = or i1 %17, %18
  %20 = icmp eq i32 %16, %11
  %21 = or i1 %20, %19
  br i1 %21, label %L, label %ft

ft:                                               ; preds = %entry
  %22 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %22 to ptr
  %23 = load i64, ptr %2, align 8, !invariant.load !0
  %root1 = inttoptr i64 %23 to ptr
  %24 = mul i32 %11, %5
  %25 = add i32 %24, %16
  %26 = sext i32 %25 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %22, %27
  %29 = getelementptr i8, ptr %root, i64 %27
  %30 = load float, ptr %29, align 4
  %31 = mul i32 %16, %6
  %32 = add i32 %31, %11
  %33 = sext i32 %32 to i64
  %34 = mul i64 %33, 4
  %35 = add i64 %23, %34
  %36 = getelementptr i8, ptr %root1, i64 %34
  store float %30, ptr %36, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_transpose_scale(ptr noalias readonly %0, ptr %shared) #0 {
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
  %17 = icmp sge i32 %11, %6
  %18 = icmp sge i32 %16, %5
  %19 = or i1 %17, %18
  br i1 %19, label %L, label %ft

ft:                                               ; preds = %entry
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %20 to ptr
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root1 = inttoptr i64 %21 to ptr
  %22 = mul i32 %11, %5
  %23 = add i32 %22, %16
  %24 = sext i32 %23 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %20, %25
  %27 = getelementptr i8, ptr %root, i64 %25
  %28 = load float, ptr %27, align 4
  %29 = fadd float %28, %28
  %30 = mul i32 %16, %6
  %31 = add i32 %30, %11
  %32 = sext i32 %31 to i64
  %33 = mul i64 %32, 4
  %34 = add i64 %21, %33
  %35 = getelementptr i8, ptr %root1, i64 %33
  store float %29, ptr %35, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_transpose_inplace(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = load i32, ptr %2, align 4, !invariant.load !0
  %4 = call i32 @gw.ctaid.y()
  %5 = call i32 @gw.ntid.y()
  %6 = call i32 @gw.tid.y()
  %7 = mul i32 %4, %5
  %8 = add i32 %7, %6
  %9 = call i32 @gw.ctaid.x()
  %10 = call i32 @gw.ntid.x()
  %11 = call i32 @gw.tid.x()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = icmp sge i32 %8, %3
  %15 = icmp sge i32 %13, %8
  %16 = or i1 %15, %14
  br i1 %16, label %L, label %ft

ft:                                               ; preds = %entry
  %17 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %17 to ptr
  %18 = mul i32 %8, %3
  %19 = add i32 %18, %13
  %20 = sext i32 %19 to i64
  %21 = mul i64 %20, 4
  %22 = add i64 %17, %21
  %23 = getelementptr i8, ptr %root, i64 %21
  %24 = load float, ptr %23, align 4
  %25 = mul i32 %13, %3
  %26 = add i32 %25, %8
  %27 = sext i32 %26 to i64
  %28 = mul i64 %27, 4
  %29 = add i64 %17, %28
  %30 = getelementptr i8, ptr %root, i64 %28
  %31 = load float, ptr %30, align 4
  %32 = getelementptr i8, ptr %root, i64 %21
  store float %31, ptr %32, align 4
  %33 = getelementptr i8, ptr %root, i64 %28
  store float %24, ptr %33, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_sum_nonatomic(ptr noalias readonly %0, ptr %shared) #0 {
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
  %17 = load float, ptr %16, align 4
  %18 = inttoptr i64 %12 to ptr
  %19 = load float, ptr %18, align 4
  %20 = fadd float %17, %19
  %21 = inttoptr i64 %12 to ptr
  store float %20, ptr %21, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_sum_i32_cond(ptr noalias readonly %0, ptr %shared) #0 {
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
  %13 = mul i64 %12, 4
  %14 = add i64 %11, %13
  %15 = getelementptr i8, ptr %root, i64 %13
  %16 = load i32, ptr %15, align 4
  %17 = icmp slt i32 %16, 1
  br i1 %17, label %L, label %ft1

ft1:                                              ; preds = %ft
  %18 = load i64, ptr %2, align 8, !invariant.load !0
  %19 = inttoptr i64 %18 to ptr
  %20 = atomicrmw add ptr %19, i32 %16 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft1, %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_mm_overflow(ptr noalias readonly %0, ptr %shared) #0 {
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
  %21 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = load i64, ptr %2, align 8, !invariant.load !0
  %root7 = inttoptr i64 %22 to ptr
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %16, %ft3 ], [ %36, %ft4 ]
  %.05 = phi i32 [ 0, %ft3 ], [ %35, %ft4 ]
  %.0 = phi float [ 0.000000e+00, %ft3 ], [ %34, %ft4 ]
  %23 = and i32 %.05, 1023
  %24 = zext i32 %23 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %21, %25
  %27 = getelementptr i8, ptr %root, i64 %25
  %28 = load float, ptr %27, align 4
  %29 = sext i32 %.06 to i64
  %30 = mul i64 %29, 4
  %31 = add i64 %22, %30
  %32 = getelementptr i8, ptr %root7, i64 %30
  %33 = load float, ptr %32, align 4
  %34 = call float @llvm.fma.f32(float %28, float %33, float %.0)
  %35 = add i32 %.05, 1
  %36 = add i32 %.06, %6
  %37 = icmp eq i32 %6, %35
  br i1 %37, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %34, %L2 ]
  %38 = mul i32 %11, %6
  %39 = add i32 %38, %16
  %40 = sext i32 %39 to i64
  %41 = mul i64 %40, 4
  %42 = add i64 %19, %41
  %43 = getelementptr i8, ptr %root8, i64 %41
  store float %.1, ptr %43, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_dft_outperm(ptr noalias readonly %0, ptr %shared) #0 {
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
  %34 = inttoptr i64 %.08 to ptr
  %35 = getelementptr i8, ptr %34, i64 -4
  %36 = load float, ptr %35, align 4
  %37 = getelementptr inbounds i8, ptr %35, i64 4
  %38 = load float, ptr %37, align 4
  store float %33, ptr %4, align 4
  %39 = load float, ptr %4, align 4
  %40 = call float @__gw_cosf(float %39)
  store float %40, ptr %5, align 4
  %41 = load float, ptr %5, align 4
  store float %33, ptr %6, align 4
  %42 = load float, ptr %6, align 4
  %43 = call float @__gw_sinf(float %42)
  store float %43, ptr %7, align 4
  %44 = load float, ptr %7, align 4
  %45 = fmul float %38, %44
  %46 = fneg float %45
  %47 = call float @llvm.fma.f32(float %36, float %41, float %46)
  %48 = fadd float %.011, %47
  %49 = fmul float %36, %44
  %50 = call float @llvm.fma.f32(float %41, float %38, float %49)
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
  %65 = mul i32 %13, 31
  %66 = icmp eq i32 %8, 0
  %67 = icmp eq i32 %65, -2147483648
  %68 = icmp eq i32 %8, -1
  %69 = and i1 %67, %68
  %70 = or i1 %66, %69
  %71 = select i1 %70, i32 1, i32 %8
  %72 = srem i32 %65, %71
  %73 = select i1 %66, i32 %65, i32 %72
  %74 = sext i32 %73 to i64
  %75 = mul i64 %74, 8
  %76 = add i64 %15, %75
  %77 = getelementptr i8, ptr %root, i64 %75
  store float %.112, ptr %77, align 4
  %78 = getelementptr inbounds i8, ptr %77, i64 4
  store float %.1, ptr %78, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_mm_outperm(ptr noalias readonly %0, ptr %shared) #0 {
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
  %38 = mul i32 %15, 31
  %39 = icmp eq i32 %5, 0
  %40 = icmp eq i32 %38, -2147483648
  %41 = icmp eq i32 %5, -1
  %42 = and i1 %40, %41
  %43 = or i1 %39, %42
  %44 = select i1 %43, i32 1, i32 %5
  %45 = srem i32 %38, %44
  %46 = select i1 %39, i32 %38, i32 %45
  %47 = mul i32 %10, %5
  %48 = add i32 %47, %46
  %49 = sext i32 %48 to i64
  %50 = mul i64 %49, 4
  %51 = add i64 %18, %50
  %52 = getelementptr i8, ptr %root8, i64 %50
  store float %.1, ptr %52, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_mm_tiled_bytes(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = load i64, ptr %3, align 8, !invariant.load !0
  %root11 = inttoptr i64 %6 to ptr
  %7 = call i32 @gw.tid.x()
  %8 = call i32 @gw.tid.y()
  %9 = call i32 @gw.ctaid.y()
  %10 = shl i32 %9, 4
  %11 = select i1 true, i32 %10, i32 0
  %12 = add i32 %11, %8
  %13 = call i32 @gw.ctaid.x()
  %14 = shl i32 %13, 4
  %15 = select i1 true, i32 %14, i32 0
  %16 = add i32 %15, %7
  %17 = icmp slt i32 %5, 16
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %18 to ptr
  %19 = load i64, ptr %2, align 8, !invariant.load !0
  %root10 = inttoptr i64 %19 to ptr
  %20 = call i32 @llvm.umin.i32(i32 31, i32 31)
  %21 = ashr i32 %5, %20
  %22 = lshr i32 %21, 28
  %23 = select i1 true, i32 %22, i32 0
  %24 = add i32 %5, %23
  %25 = call i32 @llvm.umin.i32(i32 4, i32 31)
  %26 = ashr i32 %24, %25
  %27 = mul i32 %12, %5
  %28 = add i32 %27, %7
  %29 = shl i32 %8, 6
  %30 = select i1 true, i32 %29, i32 0
  %31 = sext i32 %30 to i64
  %32 = add i64 3072, %31
  %33 = sext i32 %7 to i64
  %34 = add i64 %32, %33
  %35 = shl i32 %5, 4
  %36 = select i1 true, i32 %35, i32 0
  br label %L1

L1:                                               ; preds = %ft5, %ft
  %.09 = phi i32 [ %16, %ft ], [ %66, %ft5 ]
  %.08 = phi i32 [ 0, %ft ], [ %65, %ft5 ]
  %.06 = phi float [ 0.000000e+00, %ft ], [ %60, %ft5 ]
  %37 = shl i32 %.08, 4
  %38 = select i1 true, i32 %37, i32 0
  %39 = add i32 %28, %38
  %40 = sext i32 %39 to i64
  %41 = mul i64 %40, 4
  %42 = add i64 %18, %41
  %43 = getelementptr i8, ptr %root, i64 %41
  %44 = load float, ptr %43, align 4
  %45 = add i64 %34, 0
  %46 = trunc i64 %45 to i32
  %47 = zext i32 %46 to i64
  %48 = getelementptr i8, ptr %shared, i64 %47
  store float %44, ptr %48, align 4
  call void @gw.barrier()
  br label %L2

L2:                                               ; preds = %ft4, %L1
  %.07 = phi i32 [ %.09, %L1 ], [ %63, %ft4 ]
  %.1 = phi float [ %.06, %L1 ], [ %60, %ft4 ]
  %.0 = phi i64 [ 0, %L1 ], [ %61, %ft4 ]
  %49 = add i64 %32, %.0
  %50 = add i64 %49, 0
  %51 = trunc i64 %50 to i32
  %52 = zext i32 %51 to i64
  %53 = getelementptr i8, ptr %shared, i64 %52
  %54 = load float, ptr %53, align 4
  %55 = sext i32 %.07 to i64
  %56 = mul i64 %55, 4
  %57 = add i64 %19, %56
  %58 = getelementptr i8, ptr %root10, i64 %56
  %59 = load float, ptr %58, align 4
  %60 = call float @llvm.fma.f32(float %54, float %59, float %.1)
  %61 = add i64 %.0, 1
  %62 = trunc i64 %61 to i32
  %63 = add i32 %.07, %5
  %64 = icmp eq i32 %62, 16
  br i1 %64, label %L3, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  call void @gw.barrier()
  %65 = add i32 %.08, 1
  %66 = add i32 %.09, %36
  %67 = icmp eq i32 %65, %26
  br i1 %67, label %L, label %ft5

ft5:                                              ; preds = %L3
  br label %L1

L:                                                ; preds = %L3, %entry
  %.2 = phi float [ 0.000000e+00, %entry ], [ %60, %L3 ]
  %68 = mul i32 %12, %5
  %69 = add i32 %68, %16
  %70 = sext i32 %69 to i64
  %71 = mul i64 %70, 4
  %72 = add i64 %6, %71
  %73 = getelementptr i8, ptr %root11, i64 %71
  store float %.2, ptr %73, align 4
  ret void
}

; Function Attrs: nounwind
define void @n_scan_outperm(ptr noalias readonly %0, ptr %shared) #0 {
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
  %17 = fadd float %.05, %16
  %18 = add i32 %.06, -1
  %19 = add i64 %.0, 4
  %20 = icmp eq i32 %18, 0
  br i1 %20, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %17, %L2 ]
  %21 = mul i32 %9, 31
  %22 = icmp eq i32 %4, 0
  %23 = icmp eq i32 %21, -2147483648
  %24 = icmp eq i32 %4, -1
  %25 = and i1 %23, %24
  %26 = or i1 %22, %25
  %27 = select i1 %26, i32 1, i32 %4
  %28 = srem i32 %21, %27
  %29 = select i1 %22, i32 %21, i32 %28
  %30 = sext i32 %29 to i64
  %31 = mul i64 %30, 4
  %32 = add i64 %11, %31
  %33 = getelementptr i8, ptr %root, i64 %31
  store float %.1, ptr %33, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_mm_repeat(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = load i32, ptr %5, align 4, !invariant.load !0
  %20 = load i64, ptr %3, align 8, !invariant.load !0
  %root13 = inttoptr i64 %20 to ptr
  %21 = icmp slt i32 %19, 1
  br i1 %21, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %22 = load i64, ptr %1, align 8, !invariant.load !0
  %23 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %23 to ptr
  %24 = mul i32 %11, %6
  %25 = sext i32 %24 to i64
  %26 = mul i64 %25, 4
  %27 = add i64 %22, %26
  %28 = icmp slt i32 %6, 1
  br label %L2

L3:                                               ; preds = %L4, %L2
  %.09 = phi float [ %.1, %L2 ], [ %38, %L4 ]
  %29 = add i32 %.012, 1
  %30 = icmp eq i32 %29, %19
  br i1 %30, label %L1, label %ft6

ft6:                                              ; preds = %L3
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.012 = phi i32 [ 0, %ft5 ], [ %29, %ft6 ]
  %.1 = phi float [ 0.000000e+00, %ft5 ], [ %.09, %ft6 ]
  br i1 %28, label %L3, label %ft7

ft7:                                              ; preds = %L2
  br label %L4

L4:                                               ; preds = %ft8, %ft7
  %.011 = phi i32 [ %16, %ft7 ], [ %40, %ft8 ]
  %.010 = phi i32 [ %6, %ft7 ], [ %39, %ft8 ]
  %.2 = phi float [ %.1, %ft7 ], [ %38, %ft8 ]
  %.0 = phi i64 [ %27, %ft7 ], [ %41, %ft8 ]
  %31 = inttoptr i64 %.0 to ptr
  %32 = load float, ptr %31, align 4
  %33 = sext i32 %.011 to i64
  %34 = mul i64 %33, 4
  %35 = add i64 %23, %34
  %36 = getelementptr i8, ptr %root, i64 %34
  %37 = load float, ptr %36, align 4
  %38 = call float @llvm.fma.f32(float %32, float %37, float %.2)
  %39 = add i32 %.010, -1
  %40 = add i32 %.011, %6
  %41 = add i64 %.0, 4
  %42 = icmp eq i32 %39, 0
  br i1 %42, label %L3, label %ft8

ft8:                                              ; preds = %L4
  br label %L4

L1:                                               ; preds = %L3, %ft
  %.3 = phi float [ 0.000000e+00, %ft ], [ %.09, %L3 ]
  %43 = mul i32 %11, %6
  %44 = add i32 %43, %16
  %45 = sext i32 %44 to i64
  %46 = mul i64 %45, 4
  %47 = add i64 %20, %46
  %48 = getelementptr i8, ptr %root13, i64 %46
  store float %.3, ptr %48, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_gemv_repeat(ptr noalias readonly %0, ptr %shared) #0 {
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
  br i1 %15, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %16 = load i64, ptr %1, align 8, !invariant.load !0
  %17 = load i64, ptr %2, align 8, !invariant.load !0
  %18 = mul i32 %11, %6
  %19 = sext i32 %18 to i64
  %20 = mul i64 %19, 4
  %21 = add i64 %16, %20
  %22 = icmp slt i32 %6, 1
  br label %L2

L3:                                               ; preds = %L4, %L2
  %.010 = phi float [ %.1, %L2 ], [ %29, %L4 ]
  %23 = add i32 %.012, 1
  %24 = icmp eq i32 %23, %13
  br i1 %24, label %L1, label %ft6

ft6:                                              ; preds = %L3
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.012 = phi i32 [ 0, %ft5 ], [ %23, %ft6 ]
  %.1 = phi float [ 0.000000e+00, %ft5 ], [ %.010, %ft6 ]
  br i1 %22, label %L3, label %ft7

ft7:                                              ; preds = %L2
  br label %L4

L4:                                               ; preds = %ft8, %ft7
  %.011 = phi i32 [ %6, %ft7 ], [ %30, %ft8 ]
  %.2 = phi float [ %.1, %ft7 ], [ %29, %ft8 ]
  %.09 = phi i64 [ %17, %ft7 ], [ %32, %ft8 ]
  %.0 = phi i64 [ %21, %ft7 ], [ %31, %ft8 ]
  %25 = inttoptr i64 %.0 to ptr
  %26 = load float, ptr %25, align 4
  %27 = inttoptr i64 %.09 to ptr
  %28 = load float, ptr %27, align 4
  %29 = call float @llvm.fma.f32(float %26, float %28, float %.2)
  %30 = add i32 %.011, -1
  %31 = add i64 %.0, 4
  %32 = add i64 %.09, 4
  %33 = icmp eq i32 %30, 0
  br i1 %33, label %L3, label %ft8

ft8:                                              ; preds = %L4
  br label %L4

L1:                                               ; preds = %L3, %ft
  %.3 = phi float [ 0.000000e+00, %ft ], [ %.010, %L3 ]
  %34 = sext i32 %11 to i64
  %35 = mul i64 %34, 4
  %36 = add i64 %14, %35
  %37 = getelementptr i8, ptr %root, i64 %35
  store float %.3, ptr %37, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_imm_repeat(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = load i32, ptr %5, align 4, !invariant.load !0
  %20 = load i64, ptr %3, align 8, !invariant.load !0
  %root13 = inttoptr i64 %20 to ptr
  %21 = icmp slt i32 %19, 1
  br i1 %21, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %22 = load i64, ptr %1, align 8, !invariant.load !0
  %23 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %23 to ptr
  %24 = mul i32 %11, %6
  %25 = sext i32 %24 to i64
  %26 = mul i64 %25, 4
  %27 = add i64 %22, %26
  %28 = icmp slt i32 %6, 1
  br label %L2

L3:                                               ; preds = %L4, %L2
  %.011 = phi i32 [ %.1, %L2 ], [ %39, %L4 ]
  %29 = add i32 %.012, 1
  %30 = icmp eq i32 %29, %19
  br i1 %30, label %L1, label %ft6

ft6:                                              ; preds = %L3
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.012 = phi i32 [ 0, %ft5 ], [ %29, %ft6 ]
  %.1 = phi i32 [ 0, %ft5 ], [ %.011, %ft6 ]
  br i1 %28, label %L3, label %ft7

ft7:                                              ; preds = %L2
  br label %L4

L4:                                               ; preds = %ft8, %ft7
  %.2 = phi i32 [ %.1, %ft7 ], [ %39, %ft8 ]
  %.010 = phi i32 [ %16, %ft7 ], [ %41, %ft8 ]
  %.09 = phi i32 [ %6, %ft7 ], [ %40, %ft8 ]
  %.0 = phi i64 [ %27, %ft7 ], [ %42, %ft8 ]
  %31 = inttoptr i64 %.0 to ptr
  %32 = load i32, ptr %31, align 4
  %33 = sext i32 %.010 to i64
  %34 = mul i64 %33, 4
  %35 = add i64 %23, %34
  %36 = getelementptr i8, ptr %root, i64 %34
  %37 = load i32, ptr %36, align 4
  %38 = mul i32 %37, %32
  %39 = add i32 %38, %.2
  %40 = add i32 %.09, -1
  %41 = add i32 %.010, %6
  %42 = add i64 %.0, 4
  %43 = icmp eq i32 %40, 0
  br i1 %43, label %L3, label %ft8

ft8:                                              ; preds = %L4
  br label %L4

L1:                                               ; preds = %L3, %ft
  %.3 = phi i32 [ 0, %ft ], [ %.011, %L3 ]
  %44 = mul i32 %11, %6
  %45 = add i32 %44, %16
  %46 = sext i32 %45 to i64
  %47 = mul i64 %46, 4
  %48 = add i64 %20, %47
  %49 = getelementptr i8, ptr %root13, i64 %47
  store i32 %.3, ptr %49, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_dft_repeat(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = alloca [4 x i8], align 8
  %6 = alloca [4 x i8], align 8
  %7 = alloca [4 x i8], align 8
  %8 = alloca [4 x i8], align 8
  %9 = load i32, ptr %3, align 4, !invariant.load !0
  %10 = call i32 @gw.ctaid.x()
  %11 = call i32 @gw.ntid.x()
  %12 = call i32 @gw.tid.x()
  %13 = mul i32 %10, %11
  %14 = add i32 %13, %12
  %15 = icmp sge i32 %14, %9
  br i1 %15, label %L, label %ft

ft:                                               ; preds = %entry
  %16 = load i32, ptr %4, align 4, !invariant.load !0
  %17 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %17 to ptr
  %18 = icmp slt i32 %16, 1
  br i1 %18, label %L1, label %ft7

ft7:                                              ; preds = %ft
  %19 = load i64, ptr %1, align 8, !invariant.load !0
  %20 = sext i32 %14 to i64
  %21 = sext i32 %9 to i64
  %22 = sitofp i32 %9 to float
  %23 = add i64 %19, 4
  %24 = icmp sgt i32 %9, 0
  br label %L2

L3:                                               ; preds = %L6, %ft9
  %.015 = phi float [ %52, %L6 ], [ %.116, %ft9 ]
  %.014 = phi float [ %55, %L6 ], [ %.1, %ft9 ]
  %25 = add i32 %.020, 1
  %26 = icmp eq i32 %25, %16
  br i1 %26, label %L1, label %ft8

ft8:                                              ; preds = %L3
  br label %L2

L2:                                               ; preds = %ft8, %ft7
  %.020 = phi i32 [ 0, %ft7 ], [ %25, %ft8 ]
  %.116 = phi float [ 0.000000e+00, %ft7 ], [ %.015, %ft8 ]
  %.1 = phi float [ 0.000000e+00, %ft7 ], [ %.014, %ft8 ]
  br i1 %24, label %L4, label %ft9

ft9:                                              ; preds = %L2
  br label %L3

L5:                                               ; preds = %L4
  %27 = icmp eq i64 %21, 0
  %28 = icmp eq i64 %.013, -9223372036854775808
  %29 = icmp eq i64 %21, -1
  %30 = and i1 %28, %29
  %31 = or i1 %27, %30
  %32 = select i1 %31, i64 1, i64 %21
  %33 = srem i64 %.013, %32
  %34 = select i1 %27, i64 %.013, i64 %33
  br label %L6

L6:                                               ; preds = %ft11, %L5
  %.0 = phi i64 [ %34, %L5 ], [ %70, %ft11 ]
  %35 = sitofp i64 %.0 to float
  %36 = fmul float %35, 0xC01921FB60000000
  %37 = fdiv float %36, %22
  %38 = inttoptr i64 %.012 to ptr
  %39 = getelementptr i8, ptr %38, i64 -4
  %40 = load float, ptr %39, align 4
  %41 = getelementptr inbounds i8, ptr %39, i64 4
  %42 = load float, ptr %41, align 4
  store float %37, ptr %5, align 4
  %43 = load float, ptr %5, align 4
  %44 = call float @__gw_cosf(float %43)
  store float %44, ptr %6, align 4
  %45 = load float, ptr %6, align 4
  store float %37, ptr %7, align 4
  %46 = load float, ptr %7, align 4
  %47 = call float @__gw_sinf(float %46)
  store float %47, ptr %8, align 4
  %48 = load float, ptr %8, align 4
  %49 = fmul float %42, %48
  %50 = fneg float %49
  %51 = call float @llvm.fma.f32(float %40, float %45, float %50)
  %52 = fadd float %.217, %51
  %53 = fmul float %40, %48
  %54 = call float @llvm.fma.f32(float %45, float %42, float %53)
  %55 = fadd float %.2, %54
  %56 = add i32 %.019, -1
  %57 = add i64 %.012, 8
  %58 = add i64 %.013, %20
  %59 = icmp eq i32 %56, 0
  br i1 %59, label %L3, label %ft10

ft10:                                             ; preds = %L6
  br label %L4

L4:                                               ; preds = %ft10, %L2
  %.019 = phi i32 [ %9, %L2 ], [ %56, %ft10 ]
  %.217 = phi float [ %.116, %L2 ], [ %52, %ft10 ]
  %.2 = phi float [ %.1, %L2 ], [ %55, %ft10 ]
  %.013 = phi i64 [ 0, %L2 ], [ %58, %ft10 ]
  %.012 = phi i64 [ %23, %L2 ], [ %57, %ft10 ]
  %60 = or i64 %.013, %21
  %61 = and i64 %60, -4294967296
  %62 = icmp ne i64 %61, 0
  br i1 %62, label %L5, label %ft11

ft11:                                             ; preds = %L4
  %63 = trunc i64 %21 to i32
  %64 = trunc i64 %.013 to i32
  %65 = icmp eq i32 %63, 0
  %66 = or i1 %65, false
  %67 = select i1 %66, i32 1, i32 %63
  %68 = urem i32 %64, %67
  %69 = select i1 %65, i32 %64, i32 %68
  %70 = zext i32 %69 to i64
  br label %L6

L1:                                               ; preds = %L3, %ft
  %.318 = phi float [ 0.000000e+00, %ft ], [ %.015, %L3 ]
  %.3 = phi float [ 0.000000e+00, %ft ], [ %.014, %L3 ]
  %71 = sext i32 %14 to i64
  %72 = mul i64 %71, 8
  %73 = add i64 %17, %72
  %74 = getelementptr i8, ptr %root, i64 %72
  store float %.318, ptr %74, align 4
  %75 = getelementptr inbounds i8, ptr %74, i64 4
  store float %.3, ptr %75, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @n_box_repeat(ptr noalias readonly %0, ptr %shared) #0 {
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
  %11 = icmp sgt i32 %10, 3
  %12 = add i32 %5, -4
  %13 = icmp slt i32 %10, %12
  %14 = and i1 %11, %13
  %15 = xor i1 %14, true
  br i1 %15, label %L, label %ft

ft:                                               ; preds = %entry
  br label %L1

L1:                                               ; preds = %ft
  %16 = load i32, ptr %4, align 4, !invariant.load !0
  %17 = load i64, ptr %2, align 8, !invariant.load !0
  %root11 = inttoptr i64 %17 to ptr
  %18 = icmp slt i32 %16, 1
  br i1 %18, label %L2, label %ft6

ft6:                                              ; preds = %L1
  %19 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %19 to ptr
  br label %L3

L3:                                               ; preds = %ft8, %ft6
  %.010 = phi i32 [ 0, %ft6 ], [ %29, %ft8 ]
  %.0 = phi i32 [ 0, %ft6 ], [ %26, %ft8 ]
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.09 = phi i32 [ -4, %L3 ], [ %27, %ft7 ]
  %.1 = phi i32 [ %.0, %L3 ], [ %26, %ft7 ]
  %20 = add i32 %10, %.09
  %21 = sext i32 %20 to i64
  %22 = mul i64 %21, 4
  %23 = add i64 %19, %22
  %24 = getelementptr i8, ptr %root, i64 %22
  %25 = load i32, ptr %24, align 4
  %26 = add i32 %25, %.1
  %27 = add i32 %.09, 1
  %28 = icmp eq i32 %27, 5
  br i1 %28, label %L5, label %ft7

ft7:                                              ; preds = %L4
  br label %L4

L5:                                               ; preds = %L4
  %29 = add i32 %.010, 1
  %30 = icmp eq i32 %29, %16
  br i1 %30, label %L2, label %ft8

ft8:                                              ; preds = %L5
  br label %L3

L2:                                               ; preds = %L5, %L1
  %.2 = phi i32 [ 0, %L1 ], [ %26, %L5 ]
  %31 = zext i32 %10 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %17, %32
  %34 = getelementptr i8, ptr %root11, i64 %32
  store i32 %.2, ptr %34, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

attributes #0 = { nounwind }
attributes #1 = { nounwind willreturn memory(none) }
attributes #2 = { nocallback nofree nosync nounwind speculatable willreturn memory(none) }
attributes #3 = { convergent nounwind }

!0 = !{}
