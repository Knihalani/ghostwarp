; ModuleID = 'ptx'
source_filename = "ptx"

; Function Attrs: nounwind
define void @mm_ijk(ptr noalias readonly %0, ptr %shared) #0 {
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
define void @mm_rect(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = getelementptr inbounds i8, ptr %0, i64 32
  %7 = getelementptr inbounds i8, ptr %0, i64 36
  %8 = getelementptr inbounds i8, ptr %0, i64 40
  %9 = getelementptr inbounds i8, ptr %0, i64 44
  %10 = load i32, ptr %4, align 4, !invariant.load !0
  %11 = load i32, ptr %5, align 4, !invariant.load !0
  %12 = call i32 @gw.ctaid.y()
  %13 = call i32 @gw.ntid.y()
  %14 = call i32 @gw.tid.y()
  %15 = mul i32 %12, %13
  %16 = add i32 %15, %14
  %17 = call i32 @gw.ctaid.x()
  %18 = call i32 @gw.ntid.x()
  %19 = call i32 @gw.tid.x()
  %20 = mul i32 %17, %18
  %21 = add i32 %20, %19
  %22 = icmp sge i32 %16, %10
  %23 = icmp sge i32 %21, %11
  %24 = or i1 %22, %23
  br i1 %24, label %L, label %ft

ft:                                               ; preds = %entry
  %25 = load i32, ptr %9, align 4, !invariant.load !0
  %26 = load i32, ptr %6, align 4, !invariant.load !0
  %27 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %27 to ptr
  %28 = icmp slt i32 %26, 1
  br i1 %28, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %29 = load i32, ptr %8, align 4, !invariant.load !0
  %30 = load i32, ptr %7, align 4, !invariant.load !0
  %31 = load i64, ptr %1, align 8, !invariant.load !0
  %32 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %32 to ptr
  %33 = mul i32 %16, %30
  %34 = sext i32 %33 to i64
  %35 = mul i64 %34, 4
  %36 = add i64 %31, %35
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %21, %ft3 ], [ %46, %ft4 ]
  %.06 = phi i32 [ %26, %ft3 ], [ %45, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %44, %ft4 ]
  %.0 = phi i64 [ %36, %ft3 ], [ %47, %ft4 ]
  %37 = inttoptr i64 %.0 to ptr
  %38 = load float, ptr %37, align 4
  %39 = sext i32 %.07 to i64
  %40 = mul i64 %39, 4
  %41 = add i64 %32, %40
  %42 = getelementptr i8, ptr %root, i64 %40
  %43 = load float, ptr %42, align 4
  %44 = call float @llvm.fma.f32(float %38, float %43, float %.05)
  %45 = add i32 %.06, -1
  %46 = add i32 %.07, %29
  %47 = add i64 %.0, 4
  %48 = icmp eq i32 %45, 0
  br i1 %48, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %44, %L2 ]
  %49 = mul i32 %16, %25
  %50 = add i32 %49, %21
  %51 = sext i32 %50 to i64
  %52 = mul i64 %51, 4
  %53 = add i64 %27, %52
  %54 = getelementptr i8, ptr %root8, i64 %52
  store float %.1, ptr %54, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_linear_id(ptr noalias readonly %0, ptr %shared) #0 {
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
  %11 = mul i32 %5, %5
  %12 = icmp sge i32 %10, %11
  br i1 %12, label %L, label %ft

ft:                                               ; preds = %entry
  %13 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %13 to ptr
  %14 = icmp slt i32 %5, 1
  br i1 %14, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %15 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %15 to ptr
  %16 = load i64, ptr %2, align 8, !invariant.load !0
  %17 = icmp eq i32 %5, 0
  %18 = icmp eq i32 %10, -2147483648
  %19 = icmp eq i32 %5, -1
  %20 = and i1 %18, %19
  %21 = or i1 %17, %20
  %22 = select i1 %21, i32 1, i32 %5
  %23 = srem i32 %10, %22
  %24 = select i1 %17, i32 %10, i32 %23
  %25 = sub i32 %10, %24
  %26 = sext i32 %24 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %16, %27
  %29 = sext i32 %5 to i64
  %30 = mul i64 %29, 4
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %25, %ft3 ], [ %41, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %39, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %38, %ft4 ]
  %.0 = phi i64 [ %28, %ft3 ], [ %40, %ft4 ]
  %31 = sext i32 %.07 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %15, %32
  %34 = getelementptr i8, ptr %root, i64 %32
  %35 = load float, ptr %34, align 4
  %36 = inttoptr i64 %.0 to ptr
  %37 = load float, ptr %36, align 4
  %38 = call float @llvm.fma.f32(float %35, float %37, float %.05)
  %39 = add i32 %.06, -1
  %40 = add i64 %.0, %30
  %41 = add i32 %.07, 1
  %42 = icmp eq i32 %39, 0
  br i1 %42, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %38, %L2 ]
  %43 = sext i32 %10 to i64
  %44 = mul i64 %43, 4
  %45 = add i64 %13, %44
  %46 = getelementptr i8, ptr %root8, i64 %44
  store float %.1, ptr %46, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_row_ikj(ptr noalias readonly %0, ptr %shared) #0 {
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
  %13 = icmp slt i32 %5, 1
  %14 = mul i32 %10, %5
  br i1 %13, label %L1, label %ft6

ft6:                                              ; preds = %ft
  %15 = sext i32 %14 to i64
  %16 = mul i64 %15, 4
  %17 = add i64 %12, %16
  br label %L2

L2:                                               ; preds = %ft7, %ft6
  %.016 = phi i32 [ %5, %ft6 ], [ %19, %ft7 ]
  %.012 = phi i64 [ %17, %ft6 ], [ %20, %ft7 ]
  %18 = inttoptr i64 %.012 to ptr
  store i32 0, ptr %18, align 4
  %19 = add i32 %.016, -1
  %20 = add i64 %.012, 4
  %21 = icmp eq i32 %19, 0
  br i1 %21, label %L1, label %ft7

ft7:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  br i1 %13, label %L, label %ft8

ft8:                                              ; preds = %L1
  %22 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %22 to ptr
  %23 = load i64, ptr %2, align 8, !invariant.load !0
  %24 = sext i32 %14 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %12, %25
  br label %L3

L3:                                               ; preds = %ft10, %ft8
  %.015 = phi i32 [ 0, %ft8 ], [ %47, %ft10 ]
  %.014 = phi i32 [ 0, %ft8 ], [ %46, %ft10 ]
  %27 = zext i32 %.015 to i64
  %28 = mul i64 %27, 4
  %29 = add i64 %23, %28
  %30 = add i32 %.014, %14
  %31 = sext i32 %30 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %22, %32
  br label %L4

L4:                                               ; preds = %ft9, %L3
  %.013 = phi i32 [ %5, %L3 ], [ %42, %ft9 ]
  %.011 = phi i64 [ %29, %L3 ], [ %44, %ft9 ]
  %.0 = phi i64 [ %26, %L3 ], [ %43, %ft9 ]
  %34 = getelementptr i8, ptr %root, i64 %32
  %35 = load float, ptr %34, align 4
  %36 = inttoptr i64 %.011 to ptr
  %37 = load float, ptr %36, align 4
  %38 = inttoptr i64 %.0 to ptr
  %39 = load float, ptr %38, align 4
  %40 = call float @llvm.fma.f32(float %35, float %37, float %39)
  %41 = inttoptr i64 %.0 to ptr
  store float %40, ptr %41, align 4
  %42 = add i32 %.013, -1
  %43 = add i64 %.0, 4
  %44 = add i64 %.011, 4
  %45 = icmp eq i32 %42, 0
  br i1 %45, label %L5, label %ft9

ft9:                                              ; preds = %L4
  br label %L4

L5:                                               ; preds = %L4
  %46 = add i32 %.014, 1
  %47 = add i32 %.015, %5
  %48 = icmp eq i32 %46, %5
  br i1 %48, label %L, label %ft10

ft10:                                             ; preds = %L5
  br label %L3

L:                                                ; preds = %L5, %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_row_ijk(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = icmp slt i32 %5, 1
  %13 = or i1 %11, %12
  br i1 %13, label %L, label %ft

ft:                                               ; preds = %entry
  %14 = load i64, ptr %1, align 8, !invariant.load !0
  %15 = load i64, ptr %3, align 8, !invariant.load !0
  %root = inttoptr i64 %15 to ptr
  %16 = load i64, ptr %2, align 8, !invariant.load !0
  %17 = mul i32 %10, %5
  %18 = sext i32 %5 to i64
  %19 = mul i64 %18, 4
  %20 = sext i32 %17 to i64
  %21 = mul i64 %20, 4
  %22 = add i64 %14, %21
  br label %L1

L1:                                               ; preds = %ft5, %ft
  %.010 = phi i32 [ 0, %ft ], [ %38, %ft5 ]
  %.07 = phi i64 [ %16, %ft ], [ %39, %ft5 ]
  %23 = add i32 %.010, %17
  %24 = sext i32 %23 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %15, %25
  %27 = getelementptr i8, ptr %root, i64 %25
  store i32 0, ptr %27, align 4
  br label %L2

L2:                                               ; preds = %ft4, %L1
  %.09 = phi i32 [ %5, %L1 ], [ %34, %ft4 ]
  %.08 = phi float [ 0.000000e+00, %L1 ], [ %32, %ft4 ]
  %.06 = phi i64 [ %22, %L1 ], [ %36, %ft4 ]
  %.0 = phi i64 [ %.07, %L1 ], [ %35, %ft4 ]
  %28 = inttoptr i64 %.06 to ptr
  %29 = load float, ptr %28, align 4
  %30 = inttoptr i64 %.0 to ptr
  %31 = load float, ptr %30, align 4
  %32 = call float @llvm.fma.f32(float %29, float %31, float %.08)
  %33 = getelementptr i8, ptr %root, i64 %25
  store float %32, ptr %33, align 4
  %34 = add i32 %.09, -1
  %35 = add i64 %.0, %19
  %36 = add i64 %.06, 4
  %37 = icmp eq i32 %34, 0
  br i1 %37, label %L3, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %38 = add i32 %.010, 1
  %39 = add i64 %.07, 4
  %40 = icmp eq i32 %38, %5
  br i1 %40, label %L, label %ft5

ft5:                                              ; preds = %L3
  br label %L1

L:                                                ; preds = %L3, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_col_jki(ptr noalias readonly %0, ptr %shared) #0 {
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
  %13 = icmp slt i32 %5, 1
  %14 = mul i32 %10, %5
  br i1 %13, label %L1, label %ft6

ft6:                                              ; preds = %ft
  %15 = sext i32 %14 to i64
  %16 = mul i64 %15, 4
  %17 = add i64 %12, %16
  br label %L2

L2:                                               ; preds = %ft7, %ft6
  %.016 = phi i32 [ %5, %ft6 ], [ %19, %ft7 ]
  %.012 = phi i64 [ %17, %ft6 ], [ %20, %ft7 ]
  %18 = inttoptr i64 %.012 to ptr
  store i32 0, ptr %18, align 4
  %19 = add i32 %.016, -1
  %20 = add i64 %.012, 4
  %21 = icmp eq i32 %19, 0
  br i1 %21, label %L1, label %ft7

ft7:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  br i1 %13, label %L, label %ft8

ft8:                                              ; preds = %L1
  %22 = load i64, ptr %1, align 8, !invariant.load !0
  %23 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %23 to ptr
  %24 = sext i32 %14 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %12, %25
  br label %L3

L3:                                               ; preds = %ft10, %ft8
  %.015 = phi i32 [ 0, %ft8 ], [ %47, %ft10 ]
  %.014 = phi i32 [ 0, %ft8 ], [ %46, %ft10 ]
  %27 = zext i32 %.015 to i64
  %28 = mul i64 %27, 4
  %29 = add i64 %22, %28
  %30 = add i32 %.014, %14
  %31 = sext i32 %30 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %23, %32
  %34 = getelementptr i8, ptr %root, i64 %32
  %35 = load float, ptr %34, align 4
  br label %L4

L4:                                               ; preds = %ft9, %L3
  %.013 = phi i32 [ %5, %L3 ], [ %42, %ft9 ]
  %.011 = phi i64 [ %29, %L3 ], [ %44, %ft9 ]
  %.0 = phi i64 [ %26, %L3 ], [ %43, %ft9 ]
  %36 = inttoptr i64 %.011 to ptr
  %37 = load float, ptr %36, align 4
  %38 = inttoptr i64 %.0 to ptr
  %39 = load float, ptr %38, align 4
  %40 = call float @llvm.fma.f32(float %35, float %37, float %39)
  %41 = inttoptr i64 %.0 to ptr
  store float %40, ptr %41, align 4
  %42 = add i32 %.013, -1
  %43 = add i64 %.0, 4
  %44 = add i64 %.011, 4
  %45 = icmp eq i32 %42, 0
  br i1 %45, label %L5, label %ft9

ft9:                                              ; preds = %L4
  br label %L4

L5:                                               ; preds = %L4
  %46 = add i32 %.014, 1
  %47 = add i32 %.015, %5
  %48 = icmp eq i32 %46, %5
  br i1 %48, label %L, label %ft10

ft10:                                             ; preds = %L5
  br label %L3

L:                                                ; preds = %L5, %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_At_B(ptr noalias readonly %0, ptr %shared) #0 {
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
  %root7 = inttoptr i64 %21 to ptr
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ 0, %ft3 ], [ %36, %ft4 ]
  %.05 = phi i32 [ %5, %ft3 ], [ %35, %ft4 ]
  %.0 = phi float [ 0.000000e+00, %ft3 ], [ %34, %ft4 ]
  %22 = add i32 %10, %.06
  %23 = sext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %20, %24
  %26 = getelementptr i8, ptr %root, i64 %24
  %27 = load float, ptr %26, align 4
  %28 = add i32 %15, %.06
  %29 = sext i32 %28 to i64
  %30 = mul i64 %29, 4
  %31 = add i64 %21, %30
  %32 = getelementptr i8, ptr %root7, i64 %30
  %33 = load float, ptr %32, align 4
  %34 = call float @llvm.fma.f32(float %27, float %33, float %.0)
  %35 = add i32 %.05, -1
  %36 = add i32 %.06, %5
  %37 = icmp eq i32 %35, 0
  br i1 %37, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %34, %L2 ]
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
define void @mm_A_Bt(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.07 = phi i32 [ %5, %ft3 ], [ %35, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %34, %ft4 ]
  %.05 = phi i64 [ %29, %ft3 ], [ %37, %ft4 ]
  %.0 = phi i64 [ %26, %ft3 ], [ %36, %ft4 ]
  %30 = inttoptr i64 %.05 to ptr
  %31 = load float, ptr %30, align 4
  %32 = inttoptr i64 %.0 to ptr
  %33 = load float, ptr %32, align 4
  %34 = call float @llvm.fma.f32(float %31, float %33, float %.06)
  %35 = add i32 %.07, -1
  %36 = add i64 %.0, 4
  %37 = add i64 %.05, 4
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
  %44 = getelementptr i8, ptr %root, i64 %42
  store float %.1, ptr %44, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_AtBt(ptr noalias readonly %0, ptr %shared) #0 {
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
define void @mm_unroll4(ptr noalias readonly %0, ptr %shared) #0 {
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
  %root16 = inttoptr i64 %19 to ptr
  %20 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %20 to ptr
  %21 = icmp slt i32 %5, 4
  br i1 %21, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %22 = mul i32 %10, %5
  %23 = and i32 %5, 2147483644
  %24 = mul i32 %5, 3
  %25 = shl i32 %5, 2
  %26 = select i1 true, i32 %25, i32 0
  %27 = shl i32 %5, 1
  %28 = select i1 true, i32 %27, i32 0
  %29 = sext i32 %22 to i64
  %30 = mul i64 %29, 4
  %31 = add i64 %30, %18
  %32 = add i64 %31, 8
  br label %L2

L2:                                               ; preds = %L2, %ft5
  %.014 = phi i32 [ 3, %ft5 ], [ %72, %L2 ]
  %.013 = phi i32 [ %15, %ft5 ], [ %71, %L2 ]
  %.010 = phi float [ 0.000000e+00, %ft5 ], [ %70, %L2 ]
  %.09 = phi i64 [ %32, %ft5 ], [ %73, %L2 ]
  %33 = inttoptr i64 %.09 to ptr
  %34 = getelementptr i8, ptr %33, i64 -8
  %35 = load float, ptr %34, align 4
  %36 = sext i32 %.013 to i64
  %37 = mul i64 %36, 4
  %38 = add i64 %20, %37
  %39 = getelementptr i8, ptr %root, i64 %37
  %40 = load float, ptr %39, align 4
  %41 = call float @llvm.fma.f32(float %35, float %40, float %.010)
  %42 = inttoptr i64 %.09 to ptr
  %43 = getelementptr i8, ptr %42, i64 -4
  %44 = load float, ptr %43, align 4
  %45 = add i32 %5, %.013
  %46 = sext i32 %45 to i64
  %47 = mul i64 %46, 4
  %48 = add i64 %20, %47
  %49 = getelementptr i8, ptr %root, i64 %47
  %50 = load float, ptr %49, align 4
  %51 = call float @llvm.fma.f32(float %44, float %50, float %41)
  %52 = inttoptr i64 %.09 to ptr
  %53 = load float, ptr %52, align 4
  %54 = add i32 %28, %.013
  %55 = sext i32 %54 to i64
  %56 = mul i64 %55, 4
  %57 = add i64 %20, %56
  %58 = getelementptr i8, ptr %root, i64 %56
  %59 = load float, ptr %58, align 4
  %60 = call float @llvm.fma.f32(float %53, float %59, float %51)
  %61 = inttoptr i64 %.09 to ptr
  %62 = getelementptr i8, ptr %61, i64 4
  %63 = load float, ptr %62, align 4
  %64 = add i32 %24, %.013
  %65 = sext i32 %64 to i64
  %66 = mul i64 %65, 4
  %67 = add i64 %20, %66
  %68 = getelementptr i8, ptr %root, i64 %66
  %69 = load float, ptr %68, align 4
  %70 = call float @llvm.fma.f32(float %63, float %69, float %60)
  %71 = add i32 %.013, %26
  %72 = add i32 %.014, 4
  %73 = add i64 %.09, 16
  %74 = icmp slt i32 %72, %5
  br i1 %74, label %L2, label %ft6

ft6:                                              ; preds = %L2
  br label %L1

L1:                                               ; preds = %ft6, %ft
  %.015 = phi i32 [ 0, %ft ], [ %23, %ft6 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %70, %ft6 ]
  %75 = icmp sle i32 %5, %.015
  br i1 %75, label %L3, label %ft7

ft7:                                              ; preds = %L1
  %76 = sub i32 %5, %.015
  %77 = mul i32 %.015, %5
  %78 = add i32 %77, %15
  %79 = mul i32 %10, %5
  %80 = add i32 %79, %.015
  %81 = sext i32 %80 to i64
  %82 = mul i64 %81, 4
  %83 = add i64 %18, %82
  br label %L4

L4:                                               ; preds = %L4, %ft7
  %.012 = phi i32 [ %78, %ft7 ], [ %93, %L4 ]
  %.011 = phi i32 [ %76, %ft7 ], [ %92, %L4 ]
  %.2 = phi float [ %.1, %ft7 ], [ %91, %L4 ]
  %.0 = phi i64 [ %83, %ft7 ], [ %94, %L4 ]
  %84 = inttoptr i64 %.0 to ptr
  %85 = load float, ptr %84, align 4
  %86 = sext i32 %.012 to i64
  %87 = mul i64 %86, 4
  %88 = add i64 %20, %87
  %89 = getelementptr i8, ptr %root, i64 %87
  %90 = load float, ptr %89, align 4
  %91 = call float @llvm.fma.f32(float %85, float %90, float %.2)
  %92 = add i32 %.011, -1
  %93 = add i32 %.012, %5
  %94 = add i64 %.0, 4
  %95 = icmp ne i32 %92, 0
  br i1 %95, label %L4, label %ft8

ft8:                                              ; preds = %L4
  br label %L3

L3:                                               ; preds = %ft8, %L1
  %.3 = phi float [ %.1, %L1 ], [ %91, %ft8 ]
  %96 = mul i32 %10, %5
  %97 = add i32 %96, %15
  %98 = sext i32 %97 to i64
  %99 = mul i64 %98, 4
  %100 = add i64 %19, %99
  %101 = getelementptr i8, ptr %root16, i64 %99
  store float %.3, ptr %101, align 4
  br label %L

L:                                                ; preds = %L3, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_ptrwalk(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = mul i32 %10, %5
  %20 = icmp eq i32 %5, 0
  br i1 %20, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %21 = load i64, ptr %1, align 8, !invariant.load !0
  %22 = load i64, ptr %2, align 8, !invariant.load !0
  %23 = sext i32 %19 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %21, %24
  %26 = sext i32 %5 to i64
  %27 = sext i32 %15 to i64
  %28 = mul i64 %27, 4
  %29 = add i64 %22, %28
  %30 = shl i64 %26, 2
  %31 = select i1 true, i64 %30, i64 0
  br label %L2

L2:                                               ; preds = %L2, %ft3
  %.07 = phi float [ 0.000000e+00, %ft3 ], [ %37, %L2 ]
  %.06 = phi i64 [ %31, %ft3 ], [ %39, %L2 ]
  %.05 = phi i64 [ %29, %ft3 ], [ %38, %L2 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %32, %L2 ]
  %32 = add i64 %.0, 4
  %33 = inttoptr i64 %.0 to ptr
  %34 = load float, ptr %33, align 4
  %35 = inttoptr i64 %.05 to ptr
  %36 = load float, ptr %35, align 4
  %37 = call float @llvm.fma.f32(float %34, float %36, float %.07)
  %38 = add i64 %.05, %31
  %39 = add i64 %.06, -4
  %40 = icmp ne i64 %39, 0
  br i1 %40, label %L2, label %ft4

ft4:                                              ; preds = %L2
  br label %L1

L1:                                               ; preds = %ft4, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %37, %ft4 ]
  %41 = add i32 %19, %15
  %42 = sext i32 %41 to i64
  %43 = mul i64 %42, 4
  %44 = add i64 %18, %43
  %45 = getelementptr i8, ptr %root, i64 %43
  store float %.1, ptr %45, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_reverse(ptr noalias readonly %0, ptr %shared) #0 {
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
  %23 = sext i32 %5 to i64
  %24 = sext i32 %22 to i64
  %25 = add i64 %23, %24
  %26 = shl i64 %25, 2
  %27 = select i1 true, i64 %26, i64 0
  %28 = add i64 %27, %20
  %29 = add i64 %28, -4
  %30 = add i32 %5, 1
  %31 = add i32 %5, -1
  %32 = mul i32 %5, %31
  %33 = add i32 %32, %15
  br label %L2

L2:                                               ; preds = %L2, %ft3
  %.07 = phi i32 [ %33, %ft3 ], [ %44, %L2 ]
  %.06 = phi i32 [ %30, %ft3 ], [ %43, %L2 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %41, %L2 ]
  %.0 = phi i64 [ %29, %ft3 ], [ %42, %L2 ]
  %34 = inttoptr i64 %.0 to ptr
  %35 = load float, ptr %34, align 4
  %36 = sext i32 %.07 to i64
  %37 = mul i64 %36, 4
  %38 = add i64 %21, %37
  %39 = getelementptr i8, ptr %root, i64 %37
  %40 = load float, ptr %39, align 4
  %41 = call float @llvm.fma.f32(float %35, float %40, float %.05)
  %42 = add i64 %.0, -4
  %43 = add i32 %.06, -1
  %44 = sub i32 %.07, %5
  %45 = icmp sgt i32 %43, 1
  br i1 %45, label %L2, label %ft4

ft4:                                              ; preds = %L2
  br label %L1

L1:                                               ; preds = %ft4, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %41, %ft4 ]
  %46 = mul i32 %10, %5
  %47 = add i32 %46, %15
  %48 = sext i32 %47 to i64
  %49 = mul i64 %48, 4
  %50 = add i64 %18, %49
  %51 = getelementptr i8, ptr %root8, i64 %49
  store float %.1, ptr %51, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_accum(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = mul i32 %10, %5
  %20 = add i32 %19, %15
  %21 = sext i32 %20 to i64
  %22 = mul i64 %21, 4
  %23 = add i64 %18, %22
  %24 = getelementptr i8, ptr %root, i64 %22
  %25 = load float, ptr %24, align 4
  %26 = icmp slt i32 %5, 1
  br i1 %26, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %27 = load i64, ptr %1, align 8, !invariant.load !0
  %28 = load i64, ptr %2, align 8, !invariant.load !0
  %root8 = inttoptr i64 %28 to ptr
  %29 = sext i32 %19 to i64
  %30 = mul i64 %29, 4
  %31 = add i64 %27, %30
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %15, %ft3 ], [ %41, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %40, %ft4 ]
  %.05 = phi float [ %25, %ft3 ], [ %39, %ft4 ]
  %.0 = phi i64 [ %31, %ft3 ], [ %42, %ft4 ]
  %32 = inttoptr i64 %.0 to ptr
  %33 = load float, ptr %32, align 4
  %34 = sext i32 %.07 to i64
  %35 = mul i64 %34, 4
  %36 = add i64 %28, %35
  %37 = getelementptr i8, ptr %root8, i64 %35
  %38 = load float, ptr %37, align 4
  %39 = call float @llvm.fma.f32(float %33, float %38, float %.05)
  %40 = add i32 %.06, -1
  %41 = add i32 %.07, %5
  %42 = add i64 %.0, 4
  %43 = icmp eq i32 %40, 0
  br i1 %43, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ %25, %ft ], [ %39, %L2 ]
  %44 = getelementptr i8, ptr %root, i64 %22
  store float %.1, ptr %44, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_alpha(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = getelementptr inbounds i8, ptr %0, i64 32
  %7 = load i32, ptr %4, align 4, !invariant.load !0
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
  %18 = call i32 @llvm.smax.i32(i32 %12, i32 %17)
  %19 = icmp sge i32 %18, %7
  br i1 %19, label %L, label %ft

ft:                                               ; preds = %entry
  %20 = load float, ptr %6, align 4, !invariant.load !0
  %21 = load float, ptr %5, align 4, !invariant.load !0
  %22 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %22 to ptr
  %23 = icmp slt i32 %7, 1
  br i1 %23, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %24 = load i64, ptr %1, align 8, !invariant.load !0
  %25 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %25 to ptr
  %26 = mul i32 %12, %7
  %27 = sext i32 %26 to i64
  %28 = mul i64 %27, 4
  %29 = add i64 %24, %28
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %17, %ft3 ], [ %39, %ft4 ]
  %.06 = phi i32 [ %7, %ft3 ], [ %38, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %37, %ft4 ]
  %.0 = phi i64 [ %29, %ft3 ], [ %40, %ft4 ]
  %30 = inttoptr i64 %.0 to ptr
  %31 = load float, ptr %30, align 4
  %32 = sext i32 %.07 to i64
  %33 = mul i64 %32, 4
  %34 = add i64 %25, %33
  %35 = getelementptr i8, ptr %root, i64 %33
  %36 = load float, ptr %35, align 4
  %37 = call float @llvm.fma.f32(float %31, float %36, float %.05)
  %38 = add i32 %.06, -1
  %39 = add i32 %.07, %7
  %40 = add i64 %.0, 4
  %41 = icmp eq i32 %38, 0
  br i1 %41, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %37, %L2 ]
  %42 = mul i32 %12, %7
  %43 = add i32 %42, %17
  %44 = sext i32 %43 to i64
  %45 = mul i64 %44, 4
  %46 = add i64 %22, %45
  %47 = getelementptr i8, ptr %root8, i64 %45
  %48 = load float, ptr %47, align 4
  %49 = fmul float %48, %20
  %50 = call float @llvm.fma.f32(float %.1, float %21, float %49)
  %51 = getelementptr i8, ptr %root8, i64 %45
  store float %50, ptr %51, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_sub(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = mul i32 %10, %5
  %20 = add i32 %19, %15
  %21 = sext i32 %20 to i64
  %22 = mul i64 %21, 4
  %23 = add i64 %18, %22
  %24 = getelementptr i8, ptr %root, i64 %22
  %25 = load float, ptr %24, align 4
  %26 = icmp slt i32 %5, 1
  br i1 %26, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %27 = load i64, ptr %1, align 8, !invariant.load !0
  %28 = load i64, ptr %2, align 8, !invariant.load !0
  %root8 = inttoptr i64 %28 to ptr
  %29 = sext i32 %19 to i64
  %30 = mul i64 %29, 4
  %31 = add i64 %27, %30
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %15, %ft3 ], [ %42, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %41, %ft4 ]
  %.05 = phi float [ %25, %ft3 ], [ %40, %ft4 ]
  %.0 = phi i64 [ %31, %ft3 ], [ %43, %ft4 ]
  %32 = inttoptr i64 %.0 to ptr
  %33 = load float, ptr %32, align 4
  %34 = sext i32 %.07 to i64
  %35 = mul i64 %34, 4
  %36 = add i64 %28, %35
  %37 = getelementptr i8, ptr %root8, i64 %35
  %38 = load float, ptr %37, align 4
  %39 = fneg float %33
  %40 = call float @llvm.fma.f32(float %39, float %38, float %.05)
  %41 = add i32 %.06, -1
  %42 = add i32 %.07, %5
  %43 = add i64 %.0, 4
  %44 = icmp eq i32 %41, 0
  br i1 %44, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ %25, %ft ], [ %40, %L2 ]
  %45 = getelementptr i8, ptr %root, i64 %22
  store float %.1, ptr %45, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_u32idx(ptr noalias readonly %0, ptr %shared) #0 {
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
  %16 = call i32 @llvm.umax.i32(i32 %10, i32 %15)
  %17 = icmp uge i32 %16, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %18 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %18 to ptr
  %19 = load i64, ptr %3, align 8, !invariant.load !0
  %root7 = inttoptr i64 %19 to ptr
  %20 = load i64, ptr %2, align 8, !invariant.load !0
  %root6 = inttoptr i64 %20 to ptr
  %21 = mul i32 %10, %5
  br label %L1

L1:                                               ; preds = %ft3, %ft
  %.05 = phi i32 [ %15, %ft ], [ %35, %ft3 ]
  %.04 = phi i32 [ 0, %ft ], [ %34, %ft3 ]
  %.0 = phi float [ 0.000000e+00, %ft ], [ %33, %ft3 ]
  %22 = add i32 %21, %.04
  %23 = zext i32 %22 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %18, %24
  %26 = getelementptr i8, ptr %root, i64 %24
  %27 = load float, ptr %26, align 4
  %28 = zext i32 %.05 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %20, %29
  %31 = getelementptr i8, ptr %root6, i64 %29
  %32 = load float, ptr %31, align 4
  %33 = call float @llvm.fma.f32(float %27, float %32, float %.0)
  %34 = add i32 %.04, 1
  %35 = add i32 %.05, %5
  %36 = icmp eq i32 %5, %34
  br i1 %36, label %L2, label %ft3

ft3:                                              ; preds = %L1
  br label %L1

L2:                                               ; preds = %L1
  %37 = add i32 %21, %15
  %38 = zext i32 %37 to i64
  %39 = mul i64 %38, 4
  %40 = add i64 %19, %39
  %41 = getelementptr i8, ptr %root7, i64 %39
  store float %33, ptr %41, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.umax.i32(i32, i32) #2

; Function Attrs: nounwind
define void @mm_i64idx(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i64, ptr %4, align 8, !invariant.load !0
  %6 = call i32 @gw.ctaid.y()
  %7 = call i32 @gw.ntid.y()
  %8 = call i32 @gw.tid.y()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = zext i32 %10 to i64
  %12 = call i32 @gw.ctaid.x()
  %13 = call i32 @gw.ntid.x()
  %14 = call i32 @gw.tid.x()
  %15 = mul i32 %12, %13
  %16 = add i32 %15, %14
  %17 = zext i32 %16 to i64
  %18 = call i64 @llvm.smax.i64(i64 %11, i64 %17)
  %19 = icmp sge i64 %18, %5
  br i1 %19, label %L, label %ft

ft:                                               ; preds = %entry
  %20 = load i64, ptr %3, align 8, !invariant.load !0
  %root = inttoptr i64 %20 to ptr
  %21 = shl i64 %17, 2
  %22 = select i1 true, i64 %21, i64 0
  %23 = icmp slt i64 %5, 1
  %24 = mul i64 %11, %5
  br i1 %23, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %25 = load i64, ptr %1, align 8, !invariant.load !0
  %26 = load i64, ptr %2, align 8, !invariant.load !0
  %27 = add i64 %26, %22
  %28 = shl i64 %24, 2
  %29 = select i1 true, i64 %28, i64 0
  %30 = add i64 %25, %29
  %31 = shl i64 %5, 2
  %32 = select i1 true, i64 %31, i64 0
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi float [ 0.000000e+00, %ft3 ], [ %37, %ft4 ]
  %.06 = phi i64 [ %27, %ft3 ], [ %40, %ft4 ]
  %.05 = phi i64 [ %5, %ft3 ], [ %39, %ft4 ]
  %.0 = phi i64 [ %30, %ft3 ], [ %38, %ft4 ]
  %33 = inttoptr i64 %.0 to ptr
  %34 = load float, ptr %33, align 4
  %35 = inttoptr i64 %.06 to ptr
  %36 = load float, ptr %35, align 4
  %37 = call float @llvm.fma.f32(float %34, float %36, float %.07)
  %38 = add i64 %.0, 4
  %39 = add i64 %.05, -1
  %40 = add i64 %.06, %32
  %41 = icmp eq i64 %39, 0
  br i1 %41, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %37, %L2 ]
  %42 = shl i64 %24, 2
  %43 = select i1 true, i64 %42, i64 0
  %44 = add i64 %20, %43
  %45 = add i64 %44, %22
  %46 = getelementptr i8, ptr %root, i64 %43
  %47 = getelementptr i8, ptr %46, i64 %22
  store float %.1, ptr %47, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i64 @llvm.smax.i64(i64, i64) #2

; Function Attrs: nounwind
define void @mm_tiled(ptr noalias readonly %0, ptr %shared) #0 {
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
  call void @gw.barrier()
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

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.umin.i32(i32, i32) #2

; Function Attrs: convergent nounwind
declare void @gw.barrier() #3

; Function Attrs: nounwind
define void @mm_f64(ptr noalias readonly %0, ptr %shared) #0 {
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
  %24 = mul i64 %23, 8
  %25 = add i64 %20, %24
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %15, %ft3 ], [ %35, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %34, %ft4 ]
  %.05 = phi i64 [ %25, %ft3 ], [ %36, %ft4 ]
  %.0 = phi double [ 0.000000e+00, %ft3 ], [ %33, %ft4 ]
  %26 = inttoptr i64 %.05 to ptr
  %27 = load double, ptr %26, align 8
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 8
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load double, ptr %31, align 8
  %33 = call double @llvm.fma.f64(double %27, double %32, double %.0)
  %34 = add i32 %.06, -1
  %35 = add i32 %.07, %5
  %36 = add i64 %.05, 8
  %37 = icmp eq i32 %34, 0
  br i1 %37, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi double [ 0.000000e+00, %ft ], [ %33, %L2 ]
  %38 = mul i32 %10, %5
  %39 = add i32 %38, %15
  %40 = sext i32 %39 to i64
  %41 = mul i64 %40, 8
  %42 = add i64 %18, %41
  %43 = getelementptr i8, ptr %root8, i64 %41
  store double %.1, ptr %43, align 8
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare double @llvm.fma.f64(double, double, double) #2

; Function Attrs: nounwind
define void @imm_i32(ptr noalias readonly %0, ptr %shared) #0 {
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

; Function Attrs: nounwind
define void @imm_u32_acc(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = icmp slt i32 %5, 1
  %13 = or i1 %11, %12
  br i1 %13, label %L, label %ft

ft:                                               ; preds = %entry
  %14 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %14 to ptr
  %15 = load i64, ptr %3, align 8, !invariant.load !0
  %16 = load i64, ptr %2, align 8, !invariant.load !0
  %17 = mul i32 %10, %5
  %18 = sext i32 %17 to i64
  %19 = mul i64 %18, 4
  %20 = add i64 %15, %19
  %21 = sext i32 %5 to i64
  %22 = mul i64 %21, 4
  br label %L1

L1:                                               ; preds = %ft5, %ft
  %.09 = phi i32 [ 0, %ft ], [ %40, %ft5 ]
  %.07 = phi i64 [ %16, %ft ], [ %41, %ft5 ]
  %23 = add i32 %.09, %17
  %24 = sext i32 %23 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %14, %25
  br label %L2

L2:                                               ; preds = %ft4, %L1
  %.08 = phi i32 [ %5, %L1 ], [ %36, %ft4 ]
  %.06 = phi i64 [ %.07, %L1 ], [ %38, %ft4 ]
  %.0 = phi i64 [ %20, %L1 ], [ %37, %ft4 ]
  %27 = getelementptr i8, ptr %root, i64 %25
  %28 = load i32, ptr %27, align 4
  %29 = inttoptr i64 %.06 to ptr
  %30 = load i32, ptr %29, align 4
  %31 = inttoptr i64 %.0 to ptr
  %32 = load i32, ptr %31, align 4
  %33 = mul i32 %30, %28
  %34 = add i32 %33, %32
  %35 = inttoptr i64 %.0 to ptr
  store i32 %34, ptr %35, align 4
  %36 = add i32 %.08, -1
  %37 = add i64 %.0, 4
  %38 = add i64 %.06, 4
  %39 = icmp eq i32 %36, 0
  br i1 %39, label %L3, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %40 = add i32 %.09, 1
  %41 = add i64 %.07, %22
  %42 = icmp eq i32 %40, %5
  br i1 %42, label %L, label %ft5

ft5:                                              ; preds = %L3
  br label %L1

L:                                                ; preds = %L3, %entry
  ret void
}

; Function Attrs: nounwind
define void @gemv(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.07 = phi i32 [ %13, %ft3 ], [ %27, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %26, %ft4 ]
  %.05 = phi i64 [ %17, %ft3 ], [ %29, %ft4 ]
  %.0 = phi i64 [ %21, %ft3 ], [ %28, %ft4 ]
  %22 = inttoptr i64 %.0 to ptr
  %23 = load float, ptr %22, align 4
  %24 = inttoptr i64 %.05 to ptr
  %25 = load float, ptr %24, align 4
  %26 = call float @llvm.fma.f32(float %23, float %25, float %.06)
  %27 = add i32 %.07, -1
  %28 = add i64 %.0, 4
  %29 = add i64 %.05, 4
  %30 = icmp eq i32 %27, 0
  br i1 %30, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %26, %L2 ]
  %31 = sext i32 %11 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %14, %32
  %34 = getelementptr i8, ptr %root, i64 %32
  store float %.1, ptr %34, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @gemv_t(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = load i32, ptr %5, align 4, !invariant.load !0
  %7 = call i32 @gw.ctaid.x()
  %8 = call i32 @gw.ntid.x()
  %9 = call i32 @gw.tid.x()
  %10 = mul i32 %7, %8
  %11 = add i32 %10, %9
  %12 = icmp sge i32 %11, %6
  br i1 %12, label %L, label %ft

ft:                                               ; preds = %entry
  %13 = load i32, ptr %4, align 4, !invariant.load !0
  %14 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %14 to ptr
  %15 = icmp slt i32 %13, 1
  br i1 %15, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %16 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %16 to ptr
  %17 = load i64, ptr %2, align 8, !invariant.load !0
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %11, %ft3 ], [ %27, %ft4 ]
  %.06 = phi i32 [ %13, %ft3 ], [ %26, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %25, %ft4 ]
  %.0 = phi i64 [ %17, %ft3 ], [ %28, %ft4 ]
  %18 = sext i32 %.07 to i64
  %19 = mul i64 %18, 4
  %20 = add i64 %16, %19
  %21 = getelementptr i8, ptr %root, i64 %19
  %22 = load float, ptr %21, align 4
  %23 = inttoptr i64 %.0 to ptr
  %24 = load float, ptr %23, align 4
  %25 = call float @llvm.fma.f32(float %22, float %24, float %.05)
  %26 = add i32 %.06, -1
  %27 = add i32 %.07, %6
  %28 = add i64 %.0, 4
  %29 = icmp eq i32 %26, 0
  br i1 %29, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %25, %L2 ]
  %30 = sext i32 %11 to i64
  %31 = mul i64 %30, 4
  %32 = add i64 %14, %31
  %33 = getelementptr i8, ptr %root8, i64 %31
  store float %.1, ptr %33, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @dot_atomic(ptr noalias readonly %0, ptr %shared) #0 {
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
  %14 = load i64, ptr %2, align 8, !invariant.load !0
  %root1 = inttoptr i64 %14 to ptr
  %15 = sext i32 %10 to i64
  %16 = mul i64 %15, 4
  %17 = add i64 %12, %16
  %18 = add i64 %14, %16
  %19 = getelementptr i8, ptr %root, i64 %16
  %20 = load float, ptr %19, align 4
  %21 = getelementptr i8, ptr %root1, i64 %16
  %22 = load float, ptr %21, align 4
  %23 = fmul float %20, %22
  %24 = inttoptr i64 %13 to ptr
  %25 = atomicrmw fadd ptr %24, float %23 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @sum_atomic(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = atomicrmw fadd ptr %18, float %17 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @sum_i32(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = atomicrmw add ptr %18, i32 %17 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @max_i32(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = atomicrmw max ptr %18, i32 %17 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @row_sum(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.06 = phi i32 [ %12, %ft3 ], [ %23, %ft4 ]
  %.05 = phi i32 [ 0, %ft3 ], [ %22, %ft4 ]
  %.0 = phi i64 [ %19, %ft3 ], [ %24, %ft4 ]
  %20 = inttoptr i64 %.0 to ptr
  %21 = load i32, ptr %20, align 4
  %22 = add i32 %21, %.05
  %23 = add i32 %.06, -1
  %24 = add i64 %.0, 4
  %25 = icmp eq i32 %23, 0
  br i1 %25, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ 0, %ft ], [ %22, %L2 ]
  %26 = sext i32 %10 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %13, %27
  %29 = getelementptr i8, ptr %root, i64 %27
  store i32 %.1, ptr %29, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @scan_incl(ptr noalias readonly %0, ptr %shared) #0 {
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
define void @scan_excl(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.06 = phi i32 [ %9, %ft3 ], [ %17, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %16, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %18, %ft4 ]
  %14 = inttoptr i64 %.0 to ptr
  %15 = load float, ptr %14, align 4
  %16 = fadd float %.05, %15
  %17 = add i32 %.06, -1
  %18 = add i64 %.0, 4
  %19 = icmp eq i32 %17, 0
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
define void @scan_i32(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.05 = phi i32 [ 0, %ft3 ], [ %17, %ft4 ]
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
  %.1 = phi i32 [ 0, %ft ], [ %17, %L2 ]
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
define void @scan_rows(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = icmp sge i32 %11, %6
  %13 = icmp slt i32 %5, 1
  %14 = or i1 %12, %13
  br i1 %14, label %L, label %ft

ft:                                               ; preds = %entry
  %15 = load i64, ptr %1, align 8, !invariant.load !0
  %16 = load i64, ptr %2, align 8, !invariant.load !0
  %17 = mul i32 %11, %5
  %18 = sext i32 %17 to i64
  %19 = mul i64 %18, 4
  %20 = add i64 %15, %19
  %21 = add i64 %16, %19
  br label %L1

L1:                                               ; preds = %L1, %ft
  %.05 = phi i32 [ %5, %ft ], [ %26, %L1 ]
  %.04 = phi float [ 0.000000e+00, %ft ], [ %24, %L1 ]
  %.03 = phi i64 [ %21, %ft ], [ %28, %L1 ]
  %.0 = phi i64 [ %20, %ft ], [ %27, %L1 ]
  %22 = inttoptr i64 %.0 to ptr
  %23 = load float, ptr %22, align 4
  %24 = fadd float %.04, %23
  %25 = inttoptr i64 %.03 to ptr
  store float %24, ptr %25, align 4
  %26 = add i32 %.05, -1
  %27 = add i64 %.0, 4
  %28 = add i64 %.03, 4
  %29 = icmp ne i32 %26, 0
  br i1 %29, label %L1, label %ft2

ft2:                                              ; preds = %L1
  br label %L

L:                                                ; preds = %ft2, %entry
  ret void
}

; Function Attrs: nounwind
define void @hist_u8(ptr noalias readonly %0, ptr %shared) #0 {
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

; Function Attrs: nounwind
define void @hist_u8_scaled(ptr noalias readonly %0, ptr %shared) #0 {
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
  %14 = load i64, ptr %2, align 8, !invariant.load !0
  %root1 = inttoptr i64 %14 to ptr
  %15 = sext i32 %10 to i64
  %16 = add i64 %13, %15
  %17 = getelementptr i8, ptr %root, i64 %15
  %18 = load i8, ptr %17, align 1
  %19 = zext i8 %18 to i32
  %20 = mul i32 %19, %12
  %21 = call i32 @llvm.umin.i32(i32 31, i32 31)
  %22 = ashr i32 %20, %21
  %23 = lshr i32 %22, 24
  %24 = select i1 true, i32 %23, i32 0
  %25 = add i32 %20, %24
  %26 = call i32 @llvm.umin.i32(i32 8, i32 31)
  %27 = ashr i32 %25, %26
  %28 = sext i32 %27 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %14, %29
  %31 = getelementptr i8, ptr %root1, i64 %29
  %32 = atomicrmw add ptr %31, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @hist_i32(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = icmp slt i32 %18, 0
  %20 = icmp sge i32 %18, %12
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
define void @transpose(ptr noalias readonly %0, ptr %shared) #0 {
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
  %29 = mul i32 %16, %6
  %30 = add i32 %29, %11
  %31 = sext i32 %30 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %21, %32
  %34 = getelementptr i8, ptr %root1, i64 %32
  store float %28, ptr %34, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @transpose_u32(ptr noalias readonly %0, ptr %shared) #0 {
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
  %12 = mul i32 %5, %6
  %13 = icmp sge i32 %11, %12
  br i1 %13, label %L, label %ft

ft:                                               ; preds = %entry
  %14 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %14 to ptr
  %15 = load i64, ptr %2, align 8, !invariant.load !0
  %root1 = inttoptr i64 %15 to ptr
  %16 = icmp eq i32 %5, 0
  %17 = icmp eq i32 %11, -2147483648
  %18 = icmp eq i32 %5, -1
  %19 = and i1 %17, %18
  %20 = or i1 %16, %19
  %21 = select i1 %20, i32 1, i32 %5
  %22 = sdiv i32 %11, %21
  %23 = select i1 %16, i32 -1, i32 %22
  %24 = mul i32 %23, %5
  %25 = sub i32 %11, %24
  %26 = sext i32 %11 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %14, %27
  %29 = getelementptr i8, ptr %root, i64 %27
  %30 = load i32, ptr %29, align 4
  %31 = mul i32 %25, %6
  %32 = add i32 %31, %23
  %33 = sext i32 %32 to i64
  %34 = mul i64 %33, 4
  %35 = add i64 %15, %34
  %36 = getelementptr i8, ptr %root1, i64 %34
  store i32 %30, ptr %36, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @dft_mod(ptr noalias readonly %0, ptr %shared) #0 {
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
  %14 = icmp uge i32 %13, %8
  br i1 %14, label %L, label %ft

ft:                                               ; preds = %entry
  %15 = load i64, ptr %1, align 8, !invariant.load !0
  %16 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %16 to ptr
  %17 = uitofp i32 %8 to float
  %18 = add i64 %15, 4
  br label %L1

L1:                                               ; preds = %ft3, %ft
  %.07 = phi i32 [ 0, %ft ], [ %47, %ft3 ]
  %.06 = phi i32 [ %8, %ft ], [ %45, %ft3 ]
  %.05 = phi float [ 0.000000e+00, %ft ], [ %41, %ft3 ]
  %.04 = phi float [ 0.000000e+00, %ft ], [ %44, %ft3 ]
  %.0 = phi i64 [ %18, %ft ], [ %46, %ft3 ]
  %19 = icmp eq i32 %8, 0
  %20 = or i1 %19, false
  %21 = select i1 %20, i32 1, i32 %8
  %22 = urem i32 %.07, %21
  %23 = select i1 %19, i32 %.07, i32 %22
  %24 = uitofp i32 %23 to float
  %25 = fmul float %24, 0xC01921FB60000000
  %26 = fdiv float %25, %17
  store float %26, ptr %4, align 4
  %27 = load float, ptr %4, align 4
  %28 = call float @__gw_cosf(float %27)
  store float %28, ptr %5, align 4
  %29 = load float, ptr %5, align 4
  store float %26, ptr %6, align 4
  %30 = load float, ptr %6, align 4
  %31 = call float @__gw_sinf(float %30)
  store float %31, ptr %7, align 4
  %32 = load float, ptr %7, align 4
  %33 = inttoptr i64 %.0 to ptr
  %34 = getelementptr i8, ptr %33, i64 -4
  %35 = load float, ptr %34, align 4
  %36 = getelementptr inbounds i8, ptr %34, i64 4
  %37 = load float, ptr %36, align 4
  %38 = fmul float %32, %37
  %39 = fneg float %38
  %40 = call float @llvm.fma.f32(float %29, float %35, float %39)
  %41 = fadd float %.05, %40
  %42 = fmul float %29, %37
  %43 = call float @llvm.fma.f32(float %32, float %35, float %42)
  %44 = fadd float %.04, %43
  %45 = add i32 %.06, -1
  %46 = add i64 %.0, 8
  %47 = add i32 %.07, %13
  %48 = icmp eq i32 %45, 0
  br i1 %48, label %L2, label %ft3

ft3:                                              ; preds = %L1
  br label %L1

L2:                                               ; preds = %L1
  %49 = zext i32 %13 to i64
  %50 = mul i64 %49, 8
  %51 = add i64 %16, %50
  %52 = getelementptr i8, ptr %root, i64 %50
  store float %41, ptr %52, align 4
  %53 = getelementptr inbounds i8, ptr %52, i64 4
  store float %44, ptr %53, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind willreturn memory(none)
declare float @__gw_cosf(float) #1

; Function Attrs: nounwind willreturn memory(none)
declare float @__gw_sinf(float) #1

; Function Attrs: nounwind
define void @dft_plain(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = fmul float %18, 0x401921FB60000000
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

; Function Attrs: nounwind
define void @idft_split(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 32
  %6 = alloca [4 x i8], align 8
  %7 = alloca [4 x i8], align 8
  %8 = alloca [4 x i8], align 8
  %9 = alloca [4 x i8], align 8
  %10 = load i32, ptr %5, align 4, !invariant.load !0
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = icmp sge i32 %15, %10
  br i1 %16, label %L, label %ft

ft:                                               ; preds = %entry
  %17 = load i64, ptr %4, align 8, !invariant.load !0
  %root15 = inttoptr i64 %17 to ptr
  %18 = load i64, ptr %3, align 8, !invariant.load !0
  %root = inttoptr i64 %18 to ptr
  %19 = sitofp i32 %10 to float
  %20 = icmp slt i32 %10, 1
  br i1 %20, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %21 = load i64, ptr %1, align 8, !invariant.load !0
  %22 = load i64, ptr %2, align 8, !invariant.load !0
  %23 = fdiv float 0x401921FB60000000, %19
  %24 = sext i32 %15 to i64
  %25 = zext i32 %10 to i64
  %26 = trunc i64 %25 to i32
  br label %L2

L3:                                               ; preds = %L2
  %27 = icmp eq i64 %25, 0
  %28 = icmp eq i64 %.010, -9223372036854775808
  %29 = icmp eq i64 %25, -1
  %30 = and i1 %28, %29
  %31 = or i1 %27, %30
  %32 = select i1 %31, i64 1, i64 %25
  %33 = srem i64 %.010, %32
  %34 = select i1 %27, i64 %.010, i64 %33
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.0 = phi i64 [ %34, %L3 ], [ %67, %ft7 ]
  %35 = sitofp i64 %.0 to float
  %36 = fmul float %23, %35
  %37 = inttoptr i64 %.08 to ptr
  %38 = load float, ptr %37, align 4
  store float %36, ptr %6, align 4
  %39 = load float, ptr %6, align 4
  %40 = call float @__gw_cosf(float %39)
  store float %40, ptr %7, align 4
  %41 = load float, ptr %7, align 4
  %42 = inttoptr i64 %.09 to ptr
  %43 = load float, ptr %42, align 4
  store float %36, ptr %8, align 4
  %44 = load float, ptr %8, align 4
  %45 = call float @__gw_sinf(float %44)
  store float %45, ptr %9, align 4
  %46 = load float, ptr %9, align 4
  %47 = fmul float %43, %46
  %48 = fneg float %47
  %49 = call float @llvm.fma.f32(float %38, float %41, float %48)
  %50 = fadd float %.011, %49
  %51 = fmul float %38, %46
  %52 = call float @llvm.fma.f32(float %41, float %43, float %51)
  %53 = fadd float %.012, %52
  %54 = add i32 %.014, -1
  %55 = add i64 %.08, 4
  %56 = add i64 %.09, 4
  %57 = add i64 %.010, %24
  %58 = icmp eq i32 %54, 0
  br i1 %58, label %L1, label %ft6

ft6:                                              ; preds = %L4
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.014 = phi i32 [ %10, %ft5 ], [ %54, %ft6 ]
  %.012 = phi float [ 0.000000e+00, %ft5 ], [ %53, %ft6 ]
  %.011 = phi float [ 0.000000e+00, %ft5 ], [ %50, %ft6 ]
  %.010 = phi i64 [ 0, %ft5 ], [ %57, %ft6 ]
  %.09 = phi i64 [ %22, %ft5 ], [ %56, %ft6 ]
  %.08 = phi i64 [ %21, %ft5 ], [ %55, %ft6 ]
  %59 = and i64 %.010, -4294967296
  %60 = icmp ne i64 %59, 0
  br i1 %60, label %L3, label %ft7

ft7:                                              ; preds = %L2
  %61 = trunc i64 %.010 to i32
  %62 = icmp eq i32 %26, 0
  %63 = or i1 %62, false
  %64 = select i1 %63, i32 1, i32 %26
  %65 = urem i32 %61, %64
  %66 = select i1 %62, i32 %61, i32 %65
  %67 = zext i32 %66 to i64
  br label %L4

L1:                                               ; preds = %L4, %ft
  %.113 = phi float [ 0.000000e+00, %ft ], [ %53, %L4 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %50, %L4 ]
  %68 = fdiv float %.1, %19
  %69 = sext i32 %15 to i64
  %70 = mul i64 %69, 4
  %71 = add i64 %18, %70
  %72 = getelementptr i8, ptr %root, i64 %70
  store float %68, ptr %72, align 4
  %73 = fdiv float %.113, %19
  %74 = add i64 %17, %70
  %75 = getelementptr i8, ptr %root15, i64 %70
  store float %73, ptr %75, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @dft_real(ptr noalias readonly %0, ptr %shared) #0 {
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
  %21 = trunc i64 %19 to i32
  br label %L2

L3:                                               ; preds = %L2
  %22 = icmp eq i64 %19, 0
  %23 = icmp eq i64 %.09, -9223372036854775808
  %24 = icmp eq i64 %19, -1
  %25 = and i1 %23, %24
  %26 = or i1 %22, %25
  %27 = select i1 %26, i64 1, i64 %19
  %28 = srem i64 %.09, %27
  %29 = select i1 %22, i64 %.09, i64 %28
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.0 = phi i64 [ %29, %L3 ], [ %55, %ft7 ]
  %30 = sitofp i64 %.0 to float
  %31 = fmul float %30, 0xC01921FB60000000
  %32 = fdiv float %31, %20
  %33 = inttoptr i64 %.08 to ptr
  %34 = load float, ptr %33, align 4
  store float %32, ptr %4, align 4
  %35 = load float, ptr %4, align 4
  %36 = call float @__gw_cosf(float %35)
  store float %36, ptr %5, align 4
  %37 = load float, ptr %5, align 4
  %38 = call float @llvm.fma.f32(float %34, float %37, float %.010)
  store float %32, ptr %6, align 4
  %39 = load float, ptr %6, align 4
  %40 = call float @__gw_sinf(float %39)
  store float %40, ptr %7, align 4
  %41 = load float, ptr %7, align 4
  %42 = call float @llvm.fma.f32(float %34, float %41, float %.011)
  %43 = add i32 %.013, -1
  %44 = add i64 %.08, 4
  %45 = add i64 %.09, %18
  %46 = icmp eq i32 %43, 0
  br i1 %46, label %L1, label %ft6

ft6:                                              ; preds = %L4
  br label %L2

L2:                                               ; preds = %ft6, %ft5
  %.013 = phi i32 [ %8, %ft5 ], [ %43, %ft6 ]
  %.011 = phi float [ 0.000000e+00, %ft5 ], [ %42, %ft6 ]
  %.010 = phi float [ 0.000000e+00, %ft5 ], [ %38, %ft6 ]
  %.09 = phi i64 [ 0, %ft5 ], [ %45, %ft6 ]
  %.08 = phi i64 [ %17, %ft5 ], [ %44, %ft6 ]
  %47 = and i64 %.09, -4294967296
  %48 = icmp ne i64 %47, 0
  br i1 %48, label %L3, label %ft7

ft7:                                              ; preds = %L2
  %49 = trunc i64 %.09 to i32
  %50 = icmp eq i32 %21, 0
  %51 = or i1 %50, false
  %52 = select i1 %51, i32 1, i32 %21
  %53 = urem i32 %49, %52
  %54 = select i1 %50, i32 %49, i32 %53
  %55 = zext i32 %54 to i64
  br label %L4

L1:                                               ; preds = %L4, %ft
  %.112 = phi float [ 0.000000e+00, %ft ], [ %42, %L4 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %38, %L4 ]
  %56 = sext i32 %13 to i64
  %57 = mul i64 %56, 8
  %58 = add i64 %15, %57
  %59 = getelementptr i8, ptr %root, i64 %57
  store float %.1, ptr %59, align 4
  %60 = getelementptr inbounds i8, ptr %59, i64 4
  store float %.112, ptr %60, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @box_interior(ptr noalias readonly %0, ptr %shared) #0 {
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
  %30 = shl i32 %6, 1
  %31 = select i1 true, i32 %30, i32 0
  br i1 %29, label %L2, label %ft6

ft6:                                              ; preds = %L1
  %32 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %32 to ptr
  %33 = sub i32 0, %6
  %34 = or i32 %31, 1
  %35 = sub i32 %13, %6
  %36 = mul i32 %7, %35
  %37 = add i32 %36, %18
  %38 = sub i32 %37, %6
  br label %L3

L3:                                               ; preds = %ft8, %ft6
  %.012 = phi i32 [ %38, %ft6 ], [ %49, %ft8 ]
  %.011 = phi i32 [ %33, %ft6 ], [ %48, %ft8 ]
  %.0 = phi float [ 0.000000e+00, %ft6 ], [ %44, %ft8 ]
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.010 = phi i32 [ %.012, %L3 ], [ %46, %ft7 ]
  %.09 = phi i32 [ %34, %L3 ], [ %45, %ft7 ]
  %.1 = phi float [ %.0, %L3 ], [ %44, %ft7 ]
  %39 = sext i32 %.010 to i64
  %40 = mul i64 %39, 4
  %41 = add i64 %32, %40
  %42 = getelementptr i8, ptr %root, i64 %40
  %43 = load float, ptr %42, align 4
  %44 = fadd float %.1, %43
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
  %51 = or i32 %31, 1
  %52 = mul i32 %51, %51
  %53 = sitofp i32 %52 to float
  %54 = fdiv float %.2, %53
  %55 = mul i32 %13, %7
  %56 = add i32 %55, %18
  %57 = sext i32 %56 to i64
  %58 = mul i64 %57, 4
  %59 = add i64 %28, %58
  %60 = getelementptr i8, ptr %root13, i64 %58
  store float %54, ptr %60, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smin.i32(i32, i32) #2

; Function Attrs: nounwind
define void @box_i32(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.0 = phi i32 [ 0, %ft6 ], [ %44, %ft8 ]
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.010 = phi i32 [ %.012, %L3 ], [ %46, %ft7 ]
  %.09 = phi i32 [ %34, %L3 ], [ %45, %ft7 ]
  %.1 = phi i32 [ %.0, %L3 ], [ %44, %ft7 ]
  %39 = sext i32 %.010 to i64
  %40 = mul i64 %39, 4
  %41 = add i64 %30, %40
  %42 = getelementptr i8, ptr %root, i64 %40
  %43 = load i32, ptr %42, align 4
  %44 = add i32 %43, %.1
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
  %.2 = phi i32 [ 0, %L1 ], [ %44, %L5 ]
  %51 = mul i32 %13, %7
  %52 = add i32 %51, %18
  %53 = sext i32 %52 to i64
  %54 = mul i64 %53, 4
  %55 = add i64 %28, %54
  %56 = getelementptr i8, ptr %root13, i64 %54
  store i32 %.2, ptr %56, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind
define void @box_u8(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.0 = phi i32 [ 0, %ft6 ], [ %44, %ft8 ]
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.010 = phi i32 [ %.012, %L3 ], [ %46, %ft7 ]
  %.09 = phi i32 [ %34, %L3 ], [ %45, %ft7 ]
  %.1 = phi i32 [ %.0, %L3 ], [ %44, %ft7 ]
  %39 = sext i32 %.010 to i64
  %40 = add i64 %30, %39
  %41 = getelementptr i8, ptr %root, i64 %39
  %42 = load i8, ptr %41, align 1
  %43 = zext i8 %42 to i32
  %44 = add i32 %.1, %43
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
  %.2 = phi i32 [ 0, %L1 ], [ %44, %L5 ]
  %51 = mul i32 %13, %7
  %52 = add i32 %51, %18
  %53 = sext i32 %52 to i64
  %54 = mul i64 %53, 4
  %55 = add i64 %28, %54
  %56 = getelementptr i8, ptr %root13, i64 %54
  store i32 %.2, ptr %56, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind
define void @movsum(ptr noalias readonly %0, ptr %shared) #0 {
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
  %22 = fadd float %.0, %21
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
define void @conv2d(ptr noalias readonly %0, ptr %shared) #0 {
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
define void @blur3(ptr noalias readonly %0, ptr %shared) #0 {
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
  %35 = getelementptr i8, ptr %34, i64 -4
  %36 = load float, ptr %35, align 4
  %37 = getelementptr i8, ptr %root, i64 %32
  %38 = load float, ptr %37, align 4
  %39 = fmul float %38, 1.250000e-01
  %40 = call float @llvm.fma.f32(float %36, float 6.250000e-02, float %39)
  %41 = getelementptr i8, ptr %root, i64 %32
  %42 = getelementptr i8, ptr %41, i64 4
  %43 = load float, ptr %42, align 4
  %44 = call float @llvm.fma.f32(float %43, float 6.250000e-02, float %40)
  %45 = sext i32 %29 to i64
  %46 = mul i64 %45, 4
  %47 = add i64 %26, %46
  %48 = getelementptr i8, ptr %root, i64 %46
  %49 = getelementptr i8, ptr %48, i64 -4
  %50 = load float, ptr %49, align 4
  %51 = call float @llvm.fma.f32(float %50, float 1.250000e-01, float %44)
  %52 = getelementptr i8, ptr %root, i64 %46
  %53 = load float, ptr %52, align 4
  %54 = call float @llvm.fma.f32(float %53, float 2.500000e-01, float %51)
  %55 = getelementptr i8, ptr %root, i64 %46
  %56 = getelementptr i8, ptr %55, i64 4
  %57 = load float, ptr %56, align 4
  %58 = call float @llvm.fma.f32(float %57, float 1.250000e-01, float %54)
  %59 = sext i32 %5 to i64
  %60 = mul i64 %59, 4
  %61 = add i64 %47, %60
  %62 = getelementptr i8, ptr %root, i64 %46
  %63 = getelementptr i8, ptr %62, i64 %60
  %64 = getelementptr i8, ptr %63, i64 -4
  %65 = load float, ptr %64, align 4
  %66 = call float @llvm.fma.f32(float %65, float 6.250000e-02, float %58)
  %67 = getelementptr i8, ptr %root, i64 %46
  %68 = getelementptr i8, ptr %67, i64 %60
  %69 = load float, ptr %68, align 4
  %70 = call float @llvm.fma.f32(float %69, float 1.250000e-01, float %66)
  %71 = getelementptr i8, ptr %root, i64 %46
  %72 = getelementptr i8, ptr %71, i64 %60
  %73 = getelementptr i8, ptr %72, i64 4
  %74 = load float, ptr %73, align 4
  %75 = call float @llvm.fma.f32(float %74, float 6.250000e-02, float %70)
  %76 = add i64 %27, %46
  %77 = getelementptr i8, ptr %root2, i64 %46
  store float %75, ptr %77, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @nbody(ptr noalias readonly %0, ptr %shared) #0 {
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

attributes #0 = { nounwind }
attributes #1 = { nounwind willreturn memory(none) }
attributes #2 = { nocallback nofree nosync nounwind speculatable willreturn memory(none) }
attributes #3 = { convergent nounwind }

!0 = !{}
