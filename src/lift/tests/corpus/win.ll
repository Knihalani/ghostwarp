; ModuleID = 'ptx'
source_filename = "ptx"

@"__const_$_w_lit3_$_g" = external global [12 x i8], align 4

; Function Attrs: nounwind
define void @w_box3(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = call i32 @gw.ctaid.y()
  %13 = call i32 @gw.ntid.y()
  %14 = call i32 @gw.tid.y()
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
  %root9 = inttoptr i64 %21 to ptr
  %22 = add i32 %5, -1
  %23 = add i32 %6, -1
  br label %L1

L1:                                               ; preds = %ft6, %ft
  %.08 = phi i32 [ -1, %ft ], [ %40, %ft6 ]
  %.0 = phi float [ 0.000000e+00, %ft ], [ %37, %ft6 ]
  %24 = add i32 %.08, %16
  %25 = call i32 @llvm.smax.i32(i32 %24, i32 0)
  %26 = call i32 @llvm.smin.i32(i32 %25, i32 %22)
  %27 = mul i32 %26, %6
  br label %L2

L2:                                               ; preds = %ft5, %L1
  %.07 = phi i32 [ -1, %L1 ], [ %38, %ft5 ]
  %.1 = phi float [ %.0, %L1 ], [ %37, %ft5 ]
  %28 = add i32 %11, %.07
  %29 = call i32 @llvm.smax.i32(i32 %28, i32 0)
  %30 = call i32 @llvm.smin.i32(i32 %29, i32 %23)
  %31 = add i32 %30, %27
  %32 = sext i32 %31 to i64
  %33 = mul i64 %32, 4
  %34 = add i64 %20, %33
  %35 = getelementptr i8, ptr %root, i64 %33
  %36 = load float, ptr %35, align 4
  %37 = fadd float %.1, %36
  %38 = add i32 %.07, 1
  %39 = icmp eq i32 %38, 2
  br i1 %39, label %L3, label %ft5

ft5:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %40 = add i32 %.08, 1
  %41 = icmp eq i32 %40, 2
  br i1 %41, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L1

L4:                                               ; preds = %L3
  %42 = fdiv float %37, 9.000000e+00
  %43 = mul i32 %16, %6
  %44 = add i32 %43, %11
  %45 = sext i32 %44 to i64
  %46 = mul i64 %45, 4
  %47 = add i64 %21, %46
  %48 = getelementptr i8, ptr %root9, i64 %46
  store float %42, ptr %48, align 4
  br label %L

L:                                                ; preds = %L4, %entry
  ret void
}

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ctaid.x() #1

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ntid.x() #1

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.tid.x() #1

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ctaid.y() #1

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ntid.y() #1

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.tid.y() #1

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smax.i32(i32, i32) #2

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smin.i32(i32, i32) #2

; Function Attrs: nounwind
define void @w_box5(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = call i32 @gw.ctaid.y()
  %13 = call i32 @gw.ntid.y()
  %14 = call i32 @gw.tid.y()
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
  %root9 = inttoptr i64 %21 to ptr
  %22 = add i32 %5, -1
  %23 = add i32 %6, -1
  br label %L1

L1:                                               ; preds = %ft6, %ft
  %.08 = phi i32 [ -2, %ft ], [ %40, %ft6 ]
  %.0 = phi float [ 0.000000e+00, %ft ], [ %37, %ft6 ]
  %24 = add i32 %.08, %16
  %25 = call i32 @llvm.smax.i32(i32 %24, i32 0)
  %26 = call i32 @llvm.smin.i32(i32 %25, i32 %22)
  %27 = mul i32 %26, %6
  br label %L2

L2:                                               ; preds = %ft5, %L1
  %.07 = phi i32 [ -2, %L1 ], [ %38, %ft5 ]
  %.1 = phi float [ %.0, %L1 ], [ %37, %ft5 ]
  %28 = add i32 %11, %.07
  %29 = call i32 @llvm.smax.i32(i32 %28, i32 0)
  %30 = call i32 @llvm.smin.i32(i32 %29, i32 %23)
  %31 = add i32 %30, %27
  %32 = sext i32 %31 to i64
  %33 = mul i64 %32, 4
  %34 = add i64 %20, %33
  %35 = getelementptr i8, ptr %root, i64 %33
  %36 = load float, ptr %35, align 4
  %37 = fadd float %.1, %36
  %38 = add i32 %.07, 1
  %39 = icmp eq i32 %38, 3
  br i1 %39, label %L3, label %ft5

ft5:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %40 = add i32 %.08, 1
  %41 = icmp eq i32 %40, 3
  br i1 %41, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L1

L4:                                               ; preds = %L3
  %42 = fdiv float %37, 2.500000e+01
  %43 = mul i32 %16, %6
  %44 = add i32 %43, %11
  %45 = sext i32 %44 to i64
  %46 = mul i64 %45, 4
  %47 = add i64 %21, %46
  %48 = getelementptr i8, ptr %root9, i64 %46
  store float %42, ptr %48, align 4
  br label %L

L:                                                ; preds = %L4, %entry
  ret void
}

; Function Attrs: nounwind
define void @w_box7(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = call i32 @gw.ctaid.y()
  %13 = call i32 @gw.ntid.y()
  %14 = call i32 @gw.tid.y()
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
  %root9 = inttoptr i64 %21 to ptr
  %22 = add i32 %5, -1
  %23 = add i32 %6, -1
  br label %L1

L1:                                               ; preds = %ft6, %ft
  %.08 = phi i32 [ -3, %ft ], [ %40, %ft6 ]
  %.0 = phi float [ 0.000000e+00, %ft ], [ %37, %ft6 ]
  %24 = add i32 %.08, %16
  %25 = call i32 @llvm.smax.i32(i32 %24, i32 0)
  %26 = call i32 @llvm.smin.i32(i32 %25, i32 %22)
  %27 = mul i32 %26, %6
  br label %L2

L2:                                               ; preds = %ft5, %L1
  %.07 = phi i32 [ -3, %L1 ], [ %38, %ft5 ]
  %.1 = phi float [ %.0, %L1 ], [ %37, %ft5 ]
  %28 = add i32 %11, %.07
  %29 = call i32 @llvm.smax.i32(i32 %28, i32 0)
  %30 = call i32 @llvm.smin.i32(i32 %29, i32 %23)
  %31 = add i32 %30, %27
  %32 = sext i32 %31 to i64
  %33 = mul i64 %32, 4
  %34 = add i64 %20, %33
  %35 = getelementptr i8, ptr %root, i64 %33
  %36 = load float, ptr %35, align 4
  %37 = fadd float %.1, %36
  %38 = add i32 %.07, 1
  %39 = icmp eq i32 %38, 4
  br i1 %39, label %L3, label %ft5

ft5:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %40 = add i32 %.08, 1
  %41 = icmp eq i32 %40, 4
  br i1 %41, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L1

L4:                                               ; preds = %L3
  %42 = fdiv float %37, 4.900000e+01
  %43 = mul i32 %16, %6
  %44 = add i32 %43, %11
  %45 = sext i32 %44 to i64
  %46 = mul i64 %45, 4
  %47 = add i64 %21, %46
  %48 = getelementptr i8, ptr %root9, i64 %46
  store float %42, ptr %48, align 4
  br label %L

L:                                                ; preds = %L4, %entry
  ret void
}

; Function Attrs: nounwind
define void @w_box15(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = call i32 @gw.ctaid.y()
  %13 = call i32 @gw.ntid.y()
  %14 = call i32 @gw.tid.y()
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
  %root9 = inttoptr i64 %21 to ptr
  %22 = add i32 %5, -1
  %23 = add i32 %6, -1
  br label %L1

L1:                                               ; preds = %ft6, %ft
  %.08 = phi i32 [ -7, %ft ], [ %40, %ft6 ]
  %.0 = phi float [ 0.000000e+00, %ft ], [ %37, %ft6 ]
  %24 = add i32 %.08, %16
  %25 = call i32 @llvm.smax.i32(i32 %24, i32 0)
  %26 = call i32 @llvm.smin.i32(i32 %25, i32 %22)
  %27 = mul i32 %26, %6
  br label %L2

L2:                                               ; preds = %ft5, %L1
  %.07 = phi i32 [ -7, %L1 ], [ %38, %ft5 ]
  %.1 = phi float [ %.0, %L1 ], [ %37, %ft5 ]
  %28 = add i32 %11, %.07
  %29 = call i32 @llvm.smax.i32(i32 %28, i32 0)
  %30 = call i32 @llvm.smin.i32(i32 %29, i32 %23)
  %31 = add i32 %30, %27
  %32 = sext i32 %31 to i64
  %33 = mul i64 %32, 4
  %34 = add i64 %20, %33
  %35 = getelementptr i8, ptr %root, i64 %33
  %36 = load float, ptr %35, align 4
  %37 = fadd float %.1, %36
  %38 = add i32 %.07, 1
  %39 = icmp eq i32 %38, 8
  br i1 %39, label %L3, label %ft5

ft5:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %40 = add i32 %.08, 1
  %41 = icmp eq i32 %40, 8
  br i1 %41, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L1

L4:                                               ; preds = %L3
  %42 = fdiv float %37, 2.250000e+02
  %43 = mul i32 %16, %6
  %44 = add i32 %43, %11
  %45 = sext i32 %44 to i64
  %46 = mul i64 %45, 4
  %47 = add i64 %21, %46
  %48 = getelementptr i8, ptr %root9, i64 %46
  store float %42, ptr %48, align 4
  br label %L

L:                                                ; preds = %L4, %entry
  ret void
}

; Function Attrs: nounwind
define void @w_dilate3(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = call i32 @gw.ctaid.y()
  %13 = call i32 @gw.ntid.y()
  %14 = call i32 @gw.tid.y()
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
  %root9 = inttoptr i64 %21 to ptr
  %22 = add i32 %5, -1
  %23 = add i32 %6, -1
  br label %L1

L1:                                               ; preds = %ft6, %ft
  %.08 = phi i32 [ -1, %ft ], [ %40, %ft6 ]
  %.0 = phi float [ 0xFFF0000000000000, %ft ], [ %37, %ft6 ]
  %24 = add i32 %.08, %16
  %25 = call i32 @llvm.smax.i32(i32 %24, i32 0)
  %26 = call i32 @llvm.smin.i32(i32 %25, i32 %22)
  %27 = mul i32 %26, %6
  br label %L2

L2:                                               ; preds = %ft5, %L1
  %.07 = phi i32 [ -1, %L1 ], [ %38, %ft5 ]
  %.1 = phi float [ %.0, %L1 ], [ %37, %ft5 ]
  %28 = add i32 %11, %.07
  %29 = call i32 @llvm.smax.i32(i32 %28, i32 0)
  %30 = call i32 @llvm.smin.i32(i32 %29, i32 %23)
  %31 = add i32 %30, %27
  %32 = sext i32 %31 to i64
  %33 = mul i64 %32, 4
  %34 = add i64 %20, %33
  %35 = getelementptr i8, ptr %root, i64 %33
  %36 = load float, ptr %35, align 4
  %37 = call float @gw.fmax.f32(float %.1, float %36)
  %38 = add i32 %.07, 1
  %39 = icmp eq i32 %38, 2
  br i1 %39, label %L3, label %ft5

ft5:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %40 = add i32 %.08, 1
  %41 = icmp eq i32 %40, 2
  br i1 %41, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L1

L4:                                               ; preds = %L3
  %42 = mul i32 %16, %6
  %43 = add i32 %42, %11
  %44 = sext i32 %43 to i64
  %45 = mul i64 %44, 4
  %46 = add i64 %21, %45
  %47 = getelementptr i8, ptr %root9, i64 %45
  store float %37, ptr %47, align 4
  br label %L

L:                                                ; preds = %L4, %entry
  ret void
}

; Function Attrs: nounwind willreturn memory(none)
declare float @gw.fmax.f32(float, float) #1

; Function Attrs: nounwind
define void @w_erode11(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = call i32 @gw.ctaid.y()
  %13 = call i32 @gw.ntid.y()
  %14 = call i32 @gw.tid.y()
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
  %root9 = inttoptr i64 %21 to ptr
  %22 = add i32 %5, -1
  %23 = add i32 %6, -1
  br label %L1

L1:                                               ; preds = %ft6, %ft
  %.08 = phi i32 [ -5, %ft ], [ %40, %ft6 ]
  %.07 = phi i32 [ 255, %ft ], [ %37, %ft6 ]
  %24 = add i32 %.08, %16
  %25 = call i32 @llvm.smax.i32(i32 %24, i32 0)
  %26 = call i32 @llvm.smin.i32(i32 %25, i32 %22)
  %27 = mul i32 %26, %6
  br label %L2

L2:                                               ; preds = %ft5, %L1
  %.1 = phi i32 [ %.07, %L1 ], [ %37, %ft5 ]
  %.0 = phi i32 [ -5, %L1 ], [ %38, %ft5 ]
  %28 = add i32 %11, %.0
  %29 = call i32 @llvm.smax.i32(i32 %28, i32 0)
  %30 = call i32 @llvm.smin.i32(i32 %29, i32 %23)
  %31 = add i32 %30, %27
  %32 = sext i32 %31 to i64
  %33 = add i64 %20, %32
  %34 = getelementptr i8, ptr %root, i64 %32
  %35 = load i8, ptr %34, align 1
  %36 = zext i8 %35 to i32
  %37 = call i32 @llvm.smin.i32(i32 %.1, i32 %36)
  %38 = add i32 %.0, 1
  %39 = icmp eq i32 %38, 6
  br i1 %39, label %L3, label %ft5

ft5:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %40 = add i32 %.08, 1
  %41 = icmp eq i32 %40, 6
  br i1 %41, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L1

L4:                                               ; preds = %L3
  %42 = mul i32 %16, %6
  %43 = add i32 %42, %11
  %44 = sext i32 %43 to i64
  %45 = mul i64 %44, 4
  %46 = add i64 %21, %45
  %47 = getelementptr i8, ptr %root9, i64 %45
  store i32 %37, ptr %47, align 4
  br label %L

L:                                                ; preds = %L4, %entry
  ret void
}

; Function Attrs: nounwind
define void @w_skip3(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = call i32 @gw.ctaid.y()
  %13 = call i32 @gw.ntid.y()
  %14 = call i32 @gw.tid.y()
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
  %root15 = inttoptr i64 %21 to ptr
  %22 = add i32 %11, -1
  %23 = add i32 %16, -1
  %24 = mul i32 %6, %23
  br label %L1

L2:                                               ; preds = %L5
  %25 = add i32 %.013, 1
  %26 = add i32 %.014, %6
  %27 = icmp eq i32 %25, 2
  br i1 %27, label %L3, label %ft7

ft7:                                              ; preds = %L2
  br label %L1

L1:                                               ; preds = %ft7, %ft
  %.014 = phi i32 [ %24, %ft ], [ %26, %ft7 ]
  %.013 = phi i32 [ -1, %ft ], [ %25, %ft7 ]
  %.0 = phi i32 [ 0, %ft ], [ %.1, %ft7 ]
  %28 = add i32 %.013, %16
  %29 = icmp slt i32 %28, %5
  %30 = icmp sgt i32 %28, -1
  br label %L4

L5:                                               ; preds = %L6, %ft9, %L4
  %.1 = phi i32 [ %.2, %L4 ], [ %.2, %ft9 ], [ %45, %L6 ]
  %31 = add i32 %.011, -1
  %32 = add i32 %.012, 1
  %33 = icmp eq i32 %31, 0
  br i1 %33, label %L2, label %ft8

ft8:                                              ; preds = %L5
  br label %L4

L4:                                               ; preds = %ft8, %L1
  %.012 = phi i32 [ %22, %L1 ], [ %32, %ft8 ]
  %.011 = phi i32 [ 3, %L1 ], [ %31, %ft8 ]
  %.2 = phi i32 [ %.0, %L1 ], [ %.1, %ft8 ]
  %34 = icmp slt i32 %.012, 0
  br i1 %34, label %L5, label %ft9

ft9:                                              ; preds = %L4
  %35 = icmp slt i32 %.012, %6
  %36 = and i1 %35, %29
  %37 = and i1 %36, %30
  %38 = xor i1 %37, true
  br i1 %38, label %L5, label %ft10

ft10:                                             ; preds = %ft9
  br label %L6

L6:                                               ; preds = %ft10
  %39 = add i32 %.014, %.012
  %40 = sext i32 %39 to i64
  %41 = mul i64 %40, 4
  %42 = add i64 %20, %41
  %43 = getelementptr i8, ptr %root, i64 %41
  %44 = load i32, ptr %43, align 4
  %45 = add i32 %44, %.2
  br label %L5

L3:                                               ; preds = %L2
  %46 = mul i32 %16, %6
  %47 = add i32 %46, %11
  %48 = sext i32 %47 to i64
  %49 = mul i64 %48, 4
  %50 = add i64 %21, %49
  %51 = getelementptr i8, ptr %root15, i64 %49
  store i32 %.1, ptr %51, align 4
  br label %L

L:                                                ; preds = %L3, %entry
  ret void
}

; Function Attrs: nounwind
define void @w_skip5(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = call i32 @gw.ctaid.y()
  %13 = call i32 @gw.ntid.y()
  %14 = call i32 @gw.tid.y()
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
  %root15 = inttoptr i64 %21 to ptr
  %22 = add i32 %11, -2
  %23 = add i32 %16, -2
  %24 = mul i32 %6, %23
  br label %L1

L2:                                               ; preds = %L5
  %25 = add i32 %.013, 1
  %26 = add i32 %.014, %6
  %27 = icmp eq i32 %25, 3
  br i1 %27, label %L3, label %ft7

ft7:                                              ; preds = %L2
  br label %L1

L1:                                               ; preds = %ft7, %ft
  %.014 = phi i32 [ %24, %ft ], [ %26, %ft7 ]
  %.013 = phi i32 [ -2, %ft ], [ %25, %ft7 ]
  %.0 = phi i32 [ 0, %ft ], [ %.1, %ft7 ]
  %28 = add i32 %.013, %16
  %29 = icmp slt i32 %28, %5
  %30 = icmp sgt i32 %28, -1
  br label %L4

L5:                                               ; preds = %L6, %ft9, %L4
  %.1 = phi i32 [ %.2, %L4 ], [ %.2, %ft9 ], [ %45, %L6 ]
  %31 = add i32 %.011, -1
  %32 = add i32 %.012, 1
  %33 = icmp eq i32 %31, 0
  br i1 %33, label %L2, label %ft8

ft8:                                              ; preds = %L5
  br label %L4

L4:                                               ; preds = %ft8, %L1
  %.012 = phi i32 [ %22, %L1 ], [ %32, %ft8 ]
  %.011 = phi i32 [ 5, %L1 ], [ %31, %ft8 ]
  %.2 = phi i32 [ %.0, %L1 ], [ %.1, %ft8 ]
  %34 = icmp slt i32 %.012, 0
  br i1 %34, label %L5, label %ft9

ft9:                                              ; preds = %L4
  %35 = icmp slt i32 %.012, %6
  %36 = and i1 %35, %29
  %37 = and i1 %36, %30
  %38 = xor i1 %37, true
  br i1 %38, label %L5, label %ft10

ft10:                                             ; preds = %ft9
  br label %L6

L6:                                               ; preds = %ft10
  %39 = add i32 %.014, %.012
  %40 = sext i32 %39 to i64
  %41 = mul i64 %40, 4
  %42 = add i64 %20, %41
  %43 = getelementptr i8, ptr %root, i64 %41
  %44 = load i32, ptr %43, align 4
  %45 = add i32 %44, %.2
  br label %L5

L3:                                               ; preds = %L2
  %46 = mul i32 %16, %6
  %47 = add i32 %46, %11
  %48 = sext i32 %47 to i64
  %49 = mul i64 %48, 4
  %50 = add i64 %21, %49
  %51 = getelementptr i8, ptr %root15, i64 %49
  store i32 %.1, ptr %51, align 4
  br label %L

L:                                                ; preds = %L3, %entry
  ret void
}

; Function Attrs: nounwind
define void @w_skip9(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = call i32 @gw.ctaid.y()
  %13 = call i32 @gw.ntid.y()
  %14 = call i32 @gw.tid.y()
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
  %root15 = inttoptr i64 %21 to ptr
  %22 = add i32 %11, -4
  %23 = add i32 %16, -4
  %24 = mul i32 %6, %23
  br label %L1

L2:                                               ; preds = %L5
  %25 = add i32 %.013, 1
  %26 = add i32 %.014, %6
  %27 = icmp eq i32 %25, 5
  br i1 %27, label %L3, label %ft7

ft7:                                              ; preds = %L2
  br label %L1

L1:                                               ; preds = %ft7, %ft
  %.014 = phi i32 [ %24, %ft ], [ %26, %ft7 ]
  %.013 = phi i32 [ -4, %ft ], [ %25, %ft7 ]
  %.0 = phi float [ 0.000000e+00, %ft ], [ %.1, %ft7 ]
  %28 = add i32 %.013, %16
  %29 = icmp slt i32 %28, %5
  %30 = icmp sgt i32 %28, -1
  br label %L4

L5:                                               ; preds = %L6, %ft9, %L4
  %.1 = phi float [ %.2, %L4 ], [ %.2, %ft9 ], [ %45, %L6 ]
  %31 = add i32 %.011, -1
  %32 = add i32 %.012, 1
  %33 = icmp eq i32 %31, 0
  br i1 %33, label %L2, label %ft8

ft8:                                              ; preds = %L5
  br label %L4

L4:                                               ; preds = %ft8, %L1
  %.012 = phi i32 [ %22, %L1 ], [ %32, %ft8 ]
  %.011 = phi i32 [ 9, %L1 ], [ %31, %ft8 ]
  %.2 = phi float [ %.0, %L1 ], [ %.1, %ft8 ]
  %34 = icmp slt i32 %.012, 0
  br i1 %34, label %L5, label %ft9

ft9:                                              ; preds = %L4
  %35 = icmp slt i32 %.012, %6
  %36 = and i1 %35, %29
  %37 = and i1 %36, %30
  %38 = xor i1 %37, true
  br i1 %38, label %L5, label %ft10

ft10:                                             ; preds = %ft9
  br label %L6

L6:                                               ; preds = %ft10
  %39 = add i32 %.014, %.012
  %40 = sext i32 %39 to i64
  %41 = mul i64 %40, 4
  %42 = add i64 %20, %41
  %43 = getelementptr i8, ptr %root, i64 %41
  %44 = load float, ptr %43, align 4
  %45 = fadd float %.2, %44
  br label %L5

L3:                                               ; preds = %L2
  %46 = mul i32 %16, %6
  %47 = add i32 %46, %11
  %48 = sext i32 %47 to i64
  %49 = mul i64 %48, 4
  %50 = add i64 %21, %49
  %51 = getelementptr i8, ptr %root15, i64 %49
  store float %.1, ptr %51, align 4
  br label %L

L:                                                ; preds = %L3, %entry
  ret void
}

; Function Attrs: nounwind
define void @w_conv5(ptr noalias readonly %0, ptr %shared) #0 {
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
  %13 = call i32 @gw.ctaid.y()
  %14 = call i32 @gw.ntid.y()
  %15 = call i32 @gw.tid.y()
  %16 = mul i32 %13, %14
  %17 = add i32 %16, %15
  %18 = icmp sge i32 %12, %7
  %19 = icmp sge i32 %17, %6
  %20 = or i1 %18, %19
  br i1 %20, label %L, label %ft

ft:                                               ; preds = %entry
  %21 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = load i64, ptr %3, align 8, !invariant.load !0
  %root11 = inttoptr i64 %22 to ptr
  %23 = load i64, ptr %2, align 8, !invariant.load !0
  %24 = add i32 %6, -1
  %25 = add i32 %7, -1
  br label %L1

L1:                                               ; preds = %ft6, %ft
  %.010 = phi i32 [ -2, %ft ], [ %45, %ft6 ]
  %.08 = phi float [ 0.000000e+00, %ft ], [ %41, %ft6 ]
  %.07 = phi i64 [ %23, %ft ], [ %46, %ft6 ]
  %26 = add i32 %.010, %17
  %27 = call i32 @llvm.smax.i32(i32 %26, i32 0)
  %28 = call i32 @llvm.smin.i32(i32 %27, i32 %24)
  %29 = mul i32 %28, %7
  br label %L2

L2:                                               ; preds = %ft5, %L1
  %.09 = phi i32 [ -2, %L1 ], [ %42, %ft5 ]
  %.1 = phi float [ %.08, %L1 ], [ %41, %ft5 ]
  %.0 = phi i64 [ %.07, %L1 ], [ %43, %ft5 ]
  %30 = add i32 %12, %.09
  %31 = call i32 @llvm.smax.i32(i32 %30, i32 0)
  %32 = call i32 @llvm.smin.i32(i32 %31, i32 %25)
  %33 = inttoptr i64 %.0 to ptr
  %34 = load float, ptr %33, align 4
  %35 = add i32 %32, %29
  %36 = sext i32 %35 to i64
  %37 = mul i64 %36, 4
  %38 = add i64 %21, %37
  %39 = getelementptr i8, ptr %root, i64 %37
  %40 = load float, ptr %39, align 4
  %41 = call float @llvm.fma.f32(float %34, float %40, float %.1)
  %42 = add i32 %.09, 1
  %43 = add i64 %.0, 4
  %44 = icmp eq i32 %42, 3
  br i1 %44, label %L3, label %ft5

ft5:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %45 = add i32 %.010, 1
  %46 = add i64 %.07, 20
  %47 = icmp eq i32 %45, 3
  br i1 %47, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L1

L4:                                               ; preds = %L3
  %48 = mul i32 %17, %7
  %49 = add i32 %48, %12
  %50 = sext i32 %49 to i64
  %51 = mul i64 %50, 4
  %52 = add i64 %22, %51
  %53 = getelementptr i8, ptr %root11, i64 %51
  store float %41, ptr %53, align 4
  br label %L

L:                                                ; preds = %L4, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.fma.f32(float, float, float) #2

; Function Attrs: nounwind
define void @w_conv9(ptr noalias readonly %0, ptr %shared) #0 {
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
  %13 = call i32 @gw.ctaid.y()
  %14 = call i32 @gw.ntid.y()
  %15 = call i32 @gw.tid.y()
  %16 = mul i32 %13, %14
  %17 = add i32 %16, %15
  %18 = icmp sge i32 %12, %7
  %19 = icmp sge i32 %17, %6
  %20 = or i1 %18, %19
  br i1 %20, label %L, label %ft

ft:                                               ; preds = %entry
  %21 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %21 to ptr
  %22 = load i64, ptr %3, align 8, !invariant.load !0
  %root11 = inttoptr i64 %22 to ptr
  %23 = load i64, ptr %2, align 8, !invariant.load !0
  %24 = add i32 %6, -1
  %25 = add i32 %7, -1
  br label %L1

L1:                                               ; preds = %ft6, %ft
  %.010 = phi i32 [ -4, %ft ], [ %45, %ft6 ]
  %.08 = phi float [ 0.000000e+00, %ft ], [ %41, %ft6 ]
  %.07 = phi i64 [ %23, %ft ], [ %46, %ft6 ]
  %26 = add i32 %.010, %17
  %27 = call i32 @llvm.smax.i32(i32 %26, i32 0)
  %28 = call i32 @llvm.smin.i32(i32 %27, i32 %24)
  %29 = mul i32 %28, %7
  br label %L2

L2:                                               ; preds = %ft5, %L1
  %.09 = phi i32 [ -4, %L1 ], [ %42, %ft5 ]
  %.1 = phi float [ %.08, %L1 ], [ %41, %ft5 ]
  %.0 = phi i64 [ %.07, %L1 ], [ %43, %ft5 ]
  %30 = add i32 %12, %.09
  %31 = call i32 @llvm.smax.i32(i32 %30, i32 0)
  %32 = call i32 @llvm.smin.i32(i32 %31, i32 %25)
  %33 = inttoptr i64 %.0 to ptr
  %34 = load float, ptr %33, align 4
  %35 = add i32 %32, %29
  %36 = sext i32 %35 to i64
  %37 = mul i64 %36, 4
  %38 = add i64 %21, %37
  %39 = getelementptr i8, ptr %root, i64 %37
  %40 = load float, ptr %39, align 4
  %41 = call float @llvm.fma.f32(float %34, float %40, float %.1)
  %42 = add i32 %.09, 1
  %43 = add i64 %.0, 4
  %44 = icmp eq i32 %42, 5
  br i1 %44, label %L3, label %ft5

ft5:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %45 = add i32 %.010, 1
  %46 = add i64 %.07, 36
  %47 = icmp eq i32 %45, 5
  br i1 %47, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L1

L4:                                               ; preds = %L3
  %48 = mul i32 %17, %7
  %49 = add i32 %48, %12
  %50 = sext i32 %49 to i64
  %51 = mul i64 %50, 4
  %52 = add i64 %22, %51
  %53 = getelementptr i8, ptr %root11, i64 %51
  store float %41, ptr %53, align 4
  br label %L

L:                                                ; preds = %L4, %entry
  ret void
}

; Function Attrs: nounwind
define void @w_lit3(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = call i32 @gw.ctaid.y()
  %13 = call i32 @gw.ntid.y()
  %14 = call i32 @gw.tid.y()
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
  %root10 = inttoptr i64 %21 to ptr
  %22 = add i32 %5, -1
  %23 = add i32 %6, -1
  br label %L1

L1:                                               ; preds = %ft6, %ft
  %.09 = phi i32 [ -1, %ft ], [ %50, %ft6 ]
  %.07 = phi float [ 0.000000e+00, %ft ], [ %47, %ft6 ]
  %24 = add i32 %.09, %16
  %25 = call i32 @llvm.smax.i32(i32 %24, i32 0)
  %26 = call i32 @llvm.smin.i32(i32 %25, i32 %22)
  %27 = sext i32 %.09 to i64
  %28 = mul i64 %27, 4
  %29 = add i64 ptrtoint (ptr @"__const_$_w_lit3_$_g" to i64), %28
  %30 = inttoptr i64 %29 to ptr
  %31 = getelementptr i8, ptr %30, i64 4
  %32 = load float, ptr %31, align 4, !invariant.load !0
  %33 = mul i32 %26, %6
  br label %L2

L2:                                               ; preds = %ft5, %L1
  %.08 = phi i32 [ -1, %L1 ], [ %37, %ft5 ]
  %.1 = phi float [ %.07, %L1 ], [ %47, %ft5 ]
  %.0 = phi i64 [ ptrtoint (ptr @"__const_$_w_lit3_$_g" to i64), %L1 ], [ %48, %ft5 ]
  %34 = add i32 %11, %.08
  %35 = call i32 @llvm.smax.i32(i32 %34, i32 0)
  %36 = call i32 @llvm.smin.i32(i32 %35, i32 %23)
  %37 = add i32 %.08, 1
  %38 = inttoptr i64 %.0 to ptr
  %39 = load float, ptr %38, align 4, !invariant.load !0
  %40 = fmul float %32, %39
  %41 = add i32 %36, %33
  %42 = sext i32 %41 to i64
  %43 = mul i64 %42, 4
  %44 = add i64 %20, %43
  %45 = getelementptr i8, ptr %root, i64 %43
  %46 = load float, ptr %45, align 4
  %47 = call float @llvm.fma.f32(float %40, float %46, float %.1)
  %48 = add i64 %.0, 4
  %49 = icmp eq i32 %37, 2
  br i1 %49, label %L3, label %ft5

ft5:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %50 = add i32 %.09, 1
  %51 = icmp eq i32 %50, 2
  br i1 %51, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L1

L4:                                               ; preds = %L3
  %52 = mul i32 %16, %6
  %53 = add i32 %52, %11
  %54 = sext i32 %53 to i64
  %55 = mul i64 %54, 4
  %56 = add i64 %21, %55
  %57 = getelementptr i8, ptr %root10, i64 %55
  store float %47, ptr %57, align 4
  br label %L

L:                                                ; preds = %L4, %entry
  ret void
}

attributes #0 = { nounwind }
attributes #1 = { nounwind willreturn memory(none) }
attributes #2 = { nocallback nofree nosync nounwind speculatable willreturn memory(none) }

!0 = !{}
