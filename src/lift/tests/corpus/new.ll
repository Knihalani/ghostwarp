; ModuleID = 'ptx'
source_filename = "ptx"

; Function Attrs: nounwind
define void @hartley(ptr noalias readonly %0, ptr %shared) #0 {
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
  %18 = sitofp i32 %8 to float
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ 0, %ft3 ], [ %42, %ft4 ]
  %.06 = phi i32 [ %8, %ft3 ], [ %41, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %40, %ft4 ]
  %.0 = phi i64 [ %17, %ft3 ], [ %43, %ft4 ]
  %19 = icmp eq i32 %8, 0
  %20 = icmp eq i32 %.07, -2147483648
  %21 = icmp eq i32 %8, -1
  %22 = and i1 %20, %21
  %23 = or i1 %19, %22
  %24 = select i1 %23, i32 1, i32 %8
  %25 = srem i32 %.07, %24
  %26 = select i1 %19, i32 %.07, i32 %25
  %27 = sitofp i32 %26 to float
  %28 = fmul float %27, 0x401921FB60000000
  %29 = fdiv float %28, %18
  %30 = inttoptr i64 %.0 to ptr
  %31 = load float, ptr %30, align 4
  store float %29, ptr %4, align 4
  %32 = load float, ptr %4, align 4
  %33 = call float @__gw_cosf(float %32)
  store float %33, ptr %5, align 4
  %34 = load float, ptr %5, align 4
  store float %29, ptr %6, align 4
  %35 = load float, ptr %6, align 4
  %36 = call float @__gw_sinf(float %35)
  store float %36, ptr %7, align 4
  %37 = load float, ptr %7, align 4
  %38 = fmul float %31, %37
  %39 = call float @llvm.fma.f32(float %31, float %34, float %38)
  %40 = fadd float %.05, %39
  %41 = add i32 %.06, -1
  %42 = add i32 %.07, %13
  %43 = add i64 %.0, 4
  %44 = icmp eq i32 %41, 0
  br i1 %44, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %40, %L2 ]
  %45 = sext i32 %13 to i64
  %46 = mul i64 %45, 4
  %47 = add i64 %15, %46
  %48 = getelementptr i8, ptr %root, i64 %46
  store float %.1, ptr %48, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ctaid.x() #1

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ntid.x() #1

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.tid.x() #1

; Function Attrs: nounwind willreturn memory(none)
declare float @__gw_cosf(float) #1

; Function Attrs: nounwind willreturn memory(none)
declare float @__gw_sinf(float) #1

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.fma.f32(float, float, float) #2

; Function Attrs: nounwind
define void @dft_diagonal(ptr noalias readonly %0, ptr %shared) #0 {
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
  %18 = sitofp i32 %8 to float
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.09 = phi i32 [ 0, %ft3 ], [ %45, %ft4 ]
  %.08 = phi i32 [ %8, %ft3 ], [ %44, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %41, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %43, %ft4 ]
  %.0 = phi i64 [ %17, %ft3 ], [ %46, %ft4 ]
  %19 = icmp eq i32 %8, 0
  %20 = icmp eq i32 %.09, -2147483648
  %21 = icmp eq i32 %8, -1
  %22 = and i1 %20, %21
  %23 = or i1 %19, %22
  %24 = select i1 %23, i32 1, i32 %8
  %25 = srem i32 %.09, %24
  %26 = select i1 %19, i32 %.09, i32 %25
  %27 = sitofp i32 %26 to float
  %28 = fmul float %27, 0xC01921FB60000000
  %29 = fdiv float %28, %18
  store float %29, ptr %4, align 4
  %30 = load float, ptr %4, align 4
  %31 = call float @__gw_cosf(float %30)
  store float %31, ptr %5, align 4
  %32 = load float, ptr %5, align 4
  store float %29, ptr %6, align 4
  %33 = load float, ptr %6, align 4
  %34 = call float @__gw_sinf(float %33)
  store float %34, ptr %7, align 4
  %35 = load float, ptr %7, align 4
  %36 = inttoptr i64 %.0 to ptr
  %37 = load float, ptr %36, align 4
  %38 = fmul float %32, %37
  %39 = fneg float %35
  %40 = call float @llvm.fma.f32(float %39, float %37, float %38)
  %41 = fadd float %.06, %40
  %42 = call float @llvm.fma.f32(float %35, float %37, float %38)
  %43 = fadd float %.05, %42
  %44 = add i32 %.08, -1
  %45 = add i32 %.09, %13
  %46 = add i64 %.0, 4
  %47 = icmp eq i32 %44, 0
  br i1 %47, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.17 = phi float [ 0.000000e+00, %ft ], [ %41, %L2 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %43, %L2 ]
  %48 = sext i32 %13 to i64
  %49 = mul i64 %48, 8
  %50 = add i64 %15, %49
  %51 = getelementptr i8, ptr %root, i64 %49
  store float %.17, ptr %51, align 4
  %52 = getelementptr inbounds i8, ptr %51, i64 4
  store float %.1, ptr %52, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @dft_long(ptr noalias readonly %0, ptr %shared) #0 {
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
define void @dct2(ptr noalias readonly %0, ptr %shared) #0 {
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
define void @power_spectrum(ptr noalias readonly %0, ptr %shared) #0 {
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
  %49 = fmul float %41, %41
  %50 = call float @llvm.fma.f32(float %44, float %44, float %49)
  %51 = zext i32 %13 to i64
  %52 = mul i64 %51, 4
  %53 = add i64 %16, %52
  %54 = getelementptr i8, ptr %root, i64 %52
  store float %50, ptr %54, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind
define void @dft_padded(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = alloca [4 x i8], align 8
  %6 = alloca [4 x i8], align 8
  %7 = alloca [4 x i8], align 8
  %8 = alloca [4 x i8], align 8
  %9 = load i32, ptr %4, align 4, !invariant.load !0
  %10 = call i32 @gw.ctaid.x()
  %11 = call i32 @gw.ntid.x()
  %12 = call i32 @gw.tid.x()
  %13 = mul i32 %10, %11
  %14 = add i32 %13, %12
  %15 = icmp sge i32 %14, %9
  br i1 %15, label %L, label %ft

ft:                                               ; preds = %entry
  %16 = load i32, ptr %3, align 4, !invariant.load !0
  %17 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %17 to ptr
  %18 = icmp slt i32 %16, 1
  br i1 %18, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %19 = load i64, ptr %1, align 8, !invariant.load !0
  %20 = sitofp i32 %9 to float
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.09 = phi i32 [ 0, %ft3 ], [ %43, %ft4 ]
  %.08 = phi i32 [ %16, %ft3 ], [ %42, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %41, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %37, %ft4 ]
  %.0 = phi i64 [ %19, %ft3 ], [ %44, %ft4 ]
  %21 = icmp eq i32 %9, 0
  %22 = icmp eq i32 %.09, -2147483648
  %23 = icmp eq i32 %9, -1
  %24 = and i1 %22, %23
  %25 = or i1 %21, %24
  %26 = select i1 %25, i32 1, i32 %9
  %27 = srem i32 %.09, %26
  %28 = select i1 %21, i32 %.09, i32 %27
  %29 = sitofp i32 %28 to float
  %30 = fmul float %29, 0xC01921FB60000000
  %31 = fdiv float %30, %20
  %32 = inttoptr i64 %.0 to ptr
  %33 = load float, ptr %32, align 4
  store float %31, ptr %5, align 4
  %34 = load float, ptr %5, align 4
  %35 = call float @__gw_cosf(float %34)
  store float %35, ptr %6, align 4
  %36 = load float, ptr %6, align 4
  %37 = call float @llvm.fma.f32(float %33, float %36, float %.05)
  store float %31, ptr %7, align 4
  %38 = load float, ptr %7, align 4
  %39 = call float @__gw_sinf(float %38)
  store float %39, ptr %8, align 4
  %40 = load float, ptr %8, align 4
  %41 = call float @llvm.fma.f32(float %33, float %40, float %.06)
  %42 = add i32 %.08, -1
  %43 = add i32 %.09, %14
  %44 = add i64 %.0, 4
  %45 = icmp eq i32 %42, 0
  br i1 %45, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.17 = phi float [ 0.000000e+00, %ft ], [ %41, %L2 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %37, %L2 ]
  %46 = sext i32 %14 to i64
  %47 = mul i64 %46, 8
  %48 = add i64 %17, %47
  %49 = getelementptr i8, ptr %root, i64 %47
  store float %.1, ptr %49, align 4
  %50 = getelementptr inbounds i8, ptr %49, i64 4
  store float %.17, ptr %50, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @dft_batch(ptr noalias readonly %0, ptr %shared) #0 {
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
  %10 = load i32, ptr %4, align 4, !invariant.load !0
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = call i32 @gw.ctaid.y()
  %17 = call i32 @gw.ntid.y()
  %18 = call i32 @gw.tid.y()
  %19 = mul i32 %16, %17
  %20 = add i32 %19, %18
  %21 = icmp sge i32 %15, %9
  %22 = icmp sge i32 %20, %10
  %23 = or i1 %21, %22
  br i1 %23, label %L, label %ft

ft:                                               ; preds = %entry
  %24 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %24 to ptr
  %25 = icmp slt i32 %9, 1
  br i1 %25, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %26 = load i64, ptr %1, align 8, !invariant.load !0
  %27 = sitofp i32 %9 to float
  %28 = mul i32 %20, %9
  %29 = sext i32 %28 to i64
  %30 = mul i64 %29, 8
  %31 = add i64 %30, %26
  %32 = add i64 %31, 4
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.09 = phi i32 [ 0, %ft3 ], [ %64, %ft4 ]
  %.08 = phi i32 [ %9, %ft3 ], [ %62, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %58, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %61, %ft4 ]
  %.0 = phi i64 [ %32, %ft3 ], [ %63, %ft4 ]
  %33 = icmp eq i32 %9, 0
  %34 = icmp eq i32 %.09, -2147483648
  %35 = icmp eq i32 %9, -1
  %36 = and i1 %34, %35
  %37 = or i1 %33, %36
  %38 = select i1 %37, i32 1, i32 %9
  %39 = srem i32 %.09, %38
  %40 = select i1 %33, i32 %.09, i32 %39
  %41 = sitofp i32 %40 to float
  %42 = fmul float %41, 0xC01921FB60000000
  %43 = fdiv float %42, %27
  store float %43, ptr %5, align 4
  %44 = load float, ptr %5, align 4
  %45 = call float @__gw_cosf(float %44)
  store float %45, ptr %6, align 4
  %46 = load float, ptr %6, align 4
  store float %43, ptr %7, align 4
  %47 = load float, ptr %7, align 4
  %48 = call float @__gw_sinf(float %47)
  store float %48, ptr %8, align 4
  %49 = load float, ptr %8, align 4
  %50 = inttoptr i64 %.0 to ptr
  %51 = getelementptr i8, ptr %50, i64 -4
  %52 = load float, ptr %51, align 4
  %53 = getelementptr inbounds i8, ptr %51, i64 4
  %54 = load float, ptr %53, align 4
  %55 = fmul float %49, %54
  %56 = fneg float %55
  %57 = call float @llvm.fma.f32(float %46, float %52, float %56)
  %58 = fadd float %.06, %57
  %59 = fmul float %46, %54
  %60 = call float @llvm.fma.f32(float %49, float %52, float %59)
  %61 = fadd float %.05, %60
  %62 = add i32 %.08, -1
  %63 = add i64 %.0, 8
  %64 = add i32 %.09, %15
  %65 = icmp eq i32 %62, 0
  br i1 %65, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.17 = phi float [ 0.000000e+00, %ft ], [ %58, %L2 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %61, %L2 ]
  %66 = mul i32 %20, %9
  %67 = add i32 %66, %15
  %68 = sext i32 %67 to i64
  %69 = mul i64 %68, 8
  %70 = add i64 %24, %69
  %71 = getelementptr i8, ptr %root, i64 %69
  store float %.17, ptr %71, align 4
  %72 = getelementptr inbounds i8, ptr %71, i64 4
  store float %.1, ptr %72, align 4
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

; Function Attrs: nounwind
define void @dft_zoom(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = alloca [4 x i8], align 8
  %7 = alloca [4 x i8], align 8
  %8 = alloca [4 x i8], align 8
  %9 = alloca [4 x i8], align 8
  %10 = load i32, ptr %4, align 4, !invariant.load !0
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = icmp sge i32 %15, %10
  br i1 %16, label %L, label %ft

ft:                                               ; preds = %entry
  %17 = load i32, ptr %3, align 4, !invariant.load !0
  %18 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %17, 1
  br i1 %19, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %20 = load float, ptr %5, align 4, !invariant.load !0
  %21 = load i64, ptr %1, align 8, !invariant.load !0
  %22 = add i64 %21, 4
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.09 = phi i32 [ 0, %ft3 ], [ %44, %ft4 ]
  %.08 = phi i32 [ %17, %ft3 ], [ %43, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %39, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %42, %ft4 ]
  %.0 = phi i64 [ %22, %ft3 ], [ %45, %ft4 ]
  %23 = sitofp i32 %.09 to float
  %24 = fmul float %23, %20
  store float %24, ptr %6, align 4
  %25 = load float, ptr %6, align 4
  %26 = call float @__gw_cosf(float %25)
  store float %26, ptr %7, align 4
  %27 = load float, ptr %7, align 4
  store float %24, ptr %8, align 4
  %28 = load float, ptr %8, align 4
  %29 = call float @__gw_sinf(float %28)
  store float %29, ptr %9, align 4
  %30 = load float, ptr %9, align 4
  %31 = inttoptr i64 %.0 to ptr
  %32 = getelementptr i8, ptr %31, i64 -4
  %33 = load float, ptr %32, align 4
  %34 = getelementptr inbounds i8, ptr %32, i64 4
  %35 = load float, ptr %34, align 4
  %36 = fmul float %30, %35
  %37 = fneg float %36
  %38 = call float @llvm.fma.f32(float %27, float %33, float %37)
  %39 = fadd float %.06, %38
  %40 = fmul float %27, %35
  %41 = call float @llvm.fma.f32(float %30, float %33, float %40)
  %42 = fadd float %.05, %41
  %43 = add i32 %.08, -1
  %44 = add i32 %.09, %15
  %45 = add i64 %.0, 8
  %46 = icmp eq i32 %43, 0
  br i1 %46, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.17 = phi float [ 0.000000e+00, %ft ], [ %39, %L2 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %42, %L2 ]
  %47 = sext i32 %15 to i64
  %48 = mul i64 %47, 8
  %49 = add i64 %18, %48
  %50 = getelementptr i8, ptr %root, i64 %48
  store float %.17, ptr %50, align 4
  %51 = getelementptr inbounds i8, ptr %50, i64 4
  store float %.1, ptr %51, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @dft_sloppy_pi(ptr noalias readonly %0, ptr %shared) #0 {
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
  %18 = sitofp i32 %8 to float
  %19 = add i64 %17, 4
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.09 = phi i32 [ 0, %ft3 ], [ %42, %ft4 ]
  %.08 = phi i32 [ %8, %ft3 ], [ %41, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %37, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %40, %ft4 ]
  %.0 = phi i64 [ %19, %ft3 ], [ %43, %ft4 ]
  %20 = sitofp i32 %.09 to float
  %21 = fmul float %20, 0xC01921FA00000000
  %22 = fdiv float %21, %18
  store float %22, ptr %4, align 4
  %23 = load float, ptr %4, align 4
  %24 = call float @__gw_cosf(float %23)
  store float %24, ptr %5, align 4
  %25 = load float, ptr %5, align 4
  store float %22, ptr %6, align 4
  %26 = load float, ptr %6, align 4
  %27 = call float @__gw_sinf(float %26)
  store float %27, ptr %7, align 4
  %28 = load float, ptr %7, align 4
  %29 = inttoptr i64 %.0 to ptr
  %30 = getelementptr i8, ptr %29, i64 -4
  %31 = load float, ptr %30, align 4
  %32 = getelementptr inbounds i8, ptr %30, i64 4
  %33 = load float, ptr %32, align 4
  %34 = fmul float %28, %33
  %35 = fneg float %34
  %36 = call float @llvm.fma.f32(float %25, float %31, float %35)
  %37 = fadd float %.06, %36
  %38 = fmul float %25, %33
  %39 = call float @llvm.fma.f32(float %28, float %31, float %38)
  %40 = fadd float %.05, %39
  %41 = add i32 %.08, -1
  %42 = add i32 %.09, %13
  %43 = add i64 %.0, 8
  %44 = icmp eq i32 %41, 0
  br i1 %44, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.17 = phi float [ 0.000000e+00, %ft ], [ %37, %L2 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %40, %L2 ]
  %45 = sext i32 %13 to i64
  %46 = mul i64 %45, 8
  %47 = add i64 %15, %46
  %48 = getelementptr i8, ptr %root, i64 %46
  store float %.17, ptr %48, align 4
  %49 = getelementptr inbounds i8, ptr %48, i64 4
  store float %.1, ptr %49, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @cos_only(ptr noalias readonly %0, ptr %shared) #0 {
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
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ 0, %ft3 ], [ %35, %ft4 ]
  %.06 = phi i32 [ %6, %ft3 ], [ %34, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %33, %ft4 ]
  %.0 = phi i64 [ %15, %ft3 ], [ %36, %ft4 ]
  %17 = inttoptr i64 %.0 to ptr
  %18 = load float, ptr %17, align 4
  %19 = icmp eq i32 %6, 0
  %20 = icmp eq i32 %.07, -2147483648
  %21 = icmp eq i32 %6, -1
  %22 = and i1 %20, %21
  %23 = or i1 %19, %22
  %24 = select i1 %23, i32 1, i32 %6
  %25 = srem i32 %.07, %24
  %26 = select i1 %19, i32 %.07, i32 %25
  %27 = sitofp i32 %26 to float
  %28 = fmul float %27, 0x401921FB60000000
  %29 = fdiv float %28, %16
  store float %29, ptr %4, align 4
  %30 = load float, ptr %4, align 4
  %31 = call float @__gw_cosf(float %30)
  store float %31, ptr %5, align 4
  %32 = load float, ptr %5, align 4
  %33 = call float @llvm.fma.f32(float %18, float %32, float %.05)
  %34 = add i32 %.06, -1
  %35 = add i32 %.07, %11
  %36 = add i64 %.0, 4
  %37 = icmp eq i32 %34, 0
  br i1 %37, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %33, %L2 ]
  %38 = sext i32 %11 to i64
  %39 = mul i64 %38, 4
  %40 = add i64 %13, %39
  %41 = getelementptr i8, ptr %root, i64 %39
  store float %.1, ptr %41, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @minplus_f32(ptr noalias readonly %0, ptr %shared) #0 {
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

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smax.i32(i32, i32) #2

; Function Attrs: nounwind willreturn memory(none)
declare float @gw.fmin.f32(float, float) #1

; Function Attrs: nounwind
define void @minplus_lt(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.07 = phi i32 [ %15, %ft3 ], [ %43, %ft4 ]
  %.06 = phi i32 [ %5, %ft3 ], [ %42, %ft4 ]
  %.05 = phi float [ %25, %ft3 ], [ %41, %ft4 ]
  %.0 = phi i64 [ %31, %ft3 ], [ %44, %ft4 ]
  %32 = inttoptr i64 %.0 to ptr
  %33 = load float, ptr %32, align 4
  %34 = sext i32 %.07 to i64
  %35 = mul i64 %34, 4
  %36 = add i64 %28, %35
  %37 = getelementptr i8, ptr %root8, i64 %35
  %38 = load float, ptr %37, align 4
  %39 = fadd float %33, %38
  %40 = fcmp olt float %39, %.05
  %41 = select i1 %40, float %39, float %.05
  %42 = add i32 %.06, -1
  %43 = add i32 %.07, %5
  %44 = add i64 %.0, 4
  %45 = icmp eq i32 %42, 0
  br i1 %45, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ %25, %ft ], [ %41, %L2 ]
  %46 = getelementptr i8, ptr %root, i64 %22
  store float %.1, ptr %46, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @maxplus_macro(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.05 = phi float [ 0xC6293E5940000000, %ft3 ], [ %35, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %38, %ft4 ]
  %26 = inttoptr i64 %.0 to ptr
  %27 = load float, ptr %26, align 4
  %28 = sext i32 %.07 to i64
  %29 = mul i64 %28, 4
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root, i64 %29
  %32 = load float, ptr %31, align 4
  %33 = fadd float %27, %32
  %34 = fcmp ogt float %.05, %33
  %35 = select i1 %34, float %.05, float %33
  %36 = add i32 %.06, -1
  %37 = add i32 %.07, %5
  %38 = add i64 %.0, 4
  %39 = icmp eq i32 %36, 0
  br i1 %39, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0xC6293E5940000000, %ft ], [ %35, %L2 ]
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

; Function Attrs: nounwind
define void @minplus_i32(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.05 = phi i32 [ 1073741823, %ft3 ], [ %34, %ft4 ]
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
  %.1 = phi i32 [ 1073741823, %ft ], [ %34, %L2 ]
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
define void @mm_s8(ptr noalias readonly %0, ptr %shared) #0 {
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
define void @mm_u8s8(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = getelementptr inbounds i8, ptr %0, i64 32
  %7 = load i32, ptr %5, align 4, !invariant.load !0
  %8 = load i32, ptr %4, align 4, !invariant.load !0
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
  %19 = icmp sge i32 %13, %8
  %20 = icmp sge i32 %18, %7
  %21 = or i1 %19, %20
  br i1 %21, label %L, label %ft

ft:                                               ; preds = %entry
  %22 = load i32, ptr %6, align 4, !invariant.load !0
  %23 = load i64, ptr %3, align 8, !invariant.load !0
  %root = inttoptr i64 %23 to ptr
  %24 = mul i32 %13, %7
  %25 = add i32 %24, %18
  %26 = sext i32 %25 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %23, %27
  %29 = getelementptr i8, ptr %root, i64 %27
  %30 = load i32, ptr %29, align 4
  %31 = icmp slt i32 %22, 1
  br i1 %31, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %32 = load i64, ptr %1, align 8, !invariant.load !0
  %33 = load i64, ptr %2, align 8, !invariant.load !0
  %root8 = inttoptr i64 %33 to ptr
  %34 = mul i32 %13, %22
  %35 = sext i32 %34 to i64
  %36 = add i64 %32, %35
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %18, %ft3 ], [ %48, %ft4 ]
  %.06 = phi i32 [ %22, %ft3 ], [ %47, %ft4 ]
  %.05 = phi i32 [ %30, %ft3 ], [ %46, %ft4 ]
  %.0 = phi i64 [ %36, %ft3 ], [ %49, %ft4 ]
  %37 = inttoptr i64 %.0 to ptr
  %38 = load i8, ptr %37, align 1
  %39 = zext i8 %38 to i32
  %40 = sext i32 %.07 to i64
  %41 = add i64 %33, %40
  %42 = getelementptr i8, ptr %root8, i64 %40
  %43 = load i8, ptr %42, align 1
  %44 = sext i8 %43 to i32
  %45 = mul i32 %44, %39
  %46 = add i32 %45, %.05
  %47 = add i32 %.06, -1
  %48 = add i32 %.07, %7
  %49 = add i64 %.0, 1
  %50 = icmp eq i32 %47, 0
  br i1 %50, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ %30, %ft ], [ %46, %L2 ]
  %51 = getelementptr i8, ptr %root, i64 %27
  store i32 %.1, ptr %51, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_u8_t(ptr noalias readonly %0, ptr %shared) #0 {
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
  %25 = add i64 %21, %24
  %26 = sext i32 %22 to i64
  %27 = add i64 %20, %26
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %5, %ft3 ], [ %36, %ft4 ]
  %.06 = phi i32 [ 0, %ft3 ], [ %35, %ft4 ]
  %.05 = phi i64 [ %27, %ft3 ], [ %38, %ft4 ]
  %.0 = phi i64 [ %25, %ft3 ], [ %37, %ft4 ]
  %28 = inttoptr i64 %.05 to ptr
  %29 = load i8, ptr %28, align 1
  %30 = zext i8 %29 to i32
  %31 = inttoptr i64 %.0 to ptr
  %32 = load i8, ptr %31, align 1
  %33 = zext i8 %32 to i32
  %34 = mul i32 %33, %30
  %35 = add i32 %34, %.06
  %36 = add i32 %.07, -1
  %37 = add i64 %.0, 1
  %38 = add i64 %.05, 1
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
  %45 = getelementptr i8, ptr %root, i64 %43
  store i32 %.1, ptr %45, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @mm_f64acc(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.05 = phi i64 [ %25, %ft3 ], [ %38, %ft4 ]
  %.0 = phi double [ 0.000000e+00, %ft3 ], [ %35, %ft4 ]
  %26 = inttoptr i64 %.05 to ptr
  %27 = load float, ptr %26, align 4
  %28 = fpext float %27 to double
  %29 = sext i32 %.07 to i64
  %30 = mul i64 %29, 4
  %31 = add i64 %21, %30
  %32 = getelementptr i8, ptr %root, i64 %30
  %33 = load float, ptr %32, align 4
  %34 = fpext float %33 to double
  %35 = call double @llvm.fma.f64(double %28, double %34, double %.0)
  %36 = add i32 %.06, -1
  %37 = add i32 %.07, %5
  %38 = add i64 %.05, 4
  %39 = icmp eq i32 %36, 0
  br i1 %39, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi double [ 0.000000e+00, %ft ], [ %35, %L2 ]
  %40 = mul i32 %10, %5
  %41 = add i32 %40, %15
  %42 = sext i32 %41 to i64
  %43 = mul i64 %42, 8
  %44 = add i64 %18, %43
  %45 = getelementptr i8, ptr %root8, i64 %43
  store double %.1, ptr %45, align 8
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare double @llvm.fma.f64(double, double, double) #2

; Function Attrs: nounwind
define void @mm_relu(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = load i64, ptr %4, align 8, !invariant.load !0
  %root9 = inttoptr i64 %19 to ptr
  %20 = load i64, ptr %3, align 8, !invariant.load !0
  %root8 = inttoptr i64 %20 to ptr
  %21 = icmp slt i32 %6, 1
  br i1 %21, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %22 = load i64, ptr %1, align 8, !invariant.load !0
  %23 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %23 to ptr
  %24 = mul i32 %11, %6
  %25 = sext i32 %24 to i64
  %26 = mul i64 %25, 4
  %27 = add i64 %22, %26
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %16, %ft3 ], [ %37, %ft4 ]
  %.06 = phi i32 [ %6, %ft3 ], [ %36, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %35, %ft4 ]
  %.0 = phi i64 [ %27, %ft3 ], [ %38, %ft4 ]
  %28 = inttoptr i64 %.0 to ptr
  %29 = load float, ptr %28, align 4
  %30 = sext i32 %.07 to i64
  %31 = mul i64 %30, 4
  %32 = add i64 %23, %31
  %33 = getelementptr i8, ptr %root, i64 %31
  %34 = load float, ptr %33, align 4
  %35 = call float @llvm.fma.f32(float %29, float %34, float %.05)
  %36 = add i32 %.06, -1
  %37 = add i32 %.07, %6
  %38 = add i64 %.0, 4
  %39 = icmp eq i32 %36, 0
  br i1 %39, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %35, %L2 ]
  %40 = sext i32 %16 to i64
  %41 = mul i64 %40, 4
  %42 = add i64 %20, %41
  %43 = getelementptr i8, ptr %root8, i64 %41
  %44 = load float, ptr %43, align 4
  %45 = fadd float %.1, %44
  %46 = call float @gw.fmax.f32(float %45, float 0.000000e+00)
  %47 = mul i32 %11, %6
  %48 = add i32 %47, %16
  %49 = sext i32 %48 to i64
  %50 = mul i64 %49, 4
  %51 = add i64 %19, %50
  %52 = getelementptr i8, ptr %root9, i64 %50
  store float %46, ptr %52, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind willreturn memory(none)
declare float @gw.fmax.f32(float, float) #1

; Function Attrs: nounwind
define void @mm_s8_requant(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = load float, ptr %5, align 4, !invariant.load !0
  %20 = load i64, ptr %3, align 8, !invariant.load !0
  %root10 = inttoptr i64 %20 to ptr
  %21 = icmp slt i32 %6, 1
  br i1 %21, label %L1, label %ft4

ft4:                                              ; preds = %ft
  %22 = load i64, ptr %1, align 8, !invariant.load !0
  %23 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %23 to ptr
  %24 = mul i32 %11, %6
  %25 = sext i32 %24 to i64
  %26 = add i64 %22, %25
  br label %L2

L2:                                               ; preds = %ft5, %ft4
  %.09 = phi i32 [ %16, %ft4 ], [ %38, %ft5 ]
  %.08 = phi i32 [ %6, %ft4 ], [ %37, %ft5 ]
  %.07 = phi i32 [ 0, %ft4 ], [ %36, %ft5 ]
  %.0 = phi i64 [ %26, %ft4 ], [ %39, %ft5 ]
  %27 = inttoptr i64 %.0 to ptr
  %28 = load i8, ptr %27, align 1
  %29 = sext i8 %28 to i32
  %30 = sext i32 %.09 to i64
  %31 = add i64 %23, %30
  %32 = getelementptr i8, ptr %root, i64 %30
  %33 = load i8, ptr %32, align 1
  %34 = sext i8 %33 to i32
  %35 = mul i32 %34, %29
  %36 = add i32 %35, %.07
  %37 = add i32 %.08, -1
  %38 = add i32 %.09, %6
  %39 = add i64 %.0, 1
  %40 = icmp eq i32 %37, 0
  br i1 %40, label %L3, label %ft5

ft5:                                              ; preds = %L2
  br label %L2

L3:                                               ; preds = %L2
  %41 = sitofp i32 %36 to float
  br label %L1

L1:                                               ; preds = %L3, %ft
  %.06 = phi float [ 0.000000e+00, %ft ], [ %41, %L3 ]
  %42 = fmul float %.06, %19
  %43 = call float @gw.fmax.f32(float %42, float -1.280000e+02)
  %44 = call float @gw.fmin.f32(float %43, float 1.270000e+02)
  %45 = mul i32 %11, %6
  %46 = add i32 %45, %16
  %47 = sext i32 %46 to i64
  %48 = mul i64 %47, 4
  %49 = add i64 %20, %48
  %50 = getelementptr i8, ptr %root10, i64 %48
  store float %44, ptr %50, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @dilate_f32(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = load i32, ptr %5, align 4, !invariant.load !0
  %7 = load i32, ptr %3, align 4, !invariant.load !0
  %8 = load i32, ptr %4, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.x()
  %10 = call i32 @gw.ntid.x()
  %11 = call i32 @gw.tid.x()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = call i32 @gw.ctaid.y()
  %15 = call i32 @gw.ntid.y()
  %16 = call i32 @gw.tid.y()
  %17 = mul i32 %14, %15
  %18 = add i32 %17, %16
  %19 = call i32 @llvm.smin.i32(i32 %13, i32 %18)
  %20 = icmp sge i32 %19, %6
  %21 = sub i32 %7, %6
  %22 = icmp slt i32 %13, %21
  %23 = sub i32 %8, %6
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
  %35 = sub i32 %18, %6
  %36 = mul i32 %7, %35
  %37 = add i32 %36, %13
  %38 = sub i32 %37, %6
  br label %L3

L3:                                               ; preds = %ft8, %ft6
  %.012 = phi i32 [ %38, %ft6 ], [ %49, %ft8 ]
  %.011 = phi i32 [ %31, %ft6 ], [ %48, %ft8 ]
  %.0 = phi float [ 0xFFF0000000000000, %ft6 ], [ %44, %ft8 ]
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
  %.2 = phi float [ 0xFFF0000000000000, %L1 ], [ %44, %L5 ]
  %51 = mul i32 %18, %7
  %52 = add i32 %51, %13
  %53 = sext i32 %52 to i64
  %54 = mul i64 %53, 4
  %55 = add i64 %28, %54
  %56 = getelementptr i8, ptr %root13, i64 %54
  store float %.2, ptr %56, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind
define void @erode_clamp(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = load i32, ptr %4, align 4, !invariant.load !0
  %7 = load i32, ptr %3, align 4, !invariant.load !0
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
  %21 = load i32, ptr %5, align 4, !invariant.load !0
  %22 = load i64, ptr %2, align 8, !invariant.load !0
  %root11 = inttoptr i64 %22 to ptr
  %23 = icmp slt i32 %21, 0
  br i1 %23, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %24 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %24 to ptr
  %25 = sub i32 0, %21
  %26 = add i32 %6, -1
  %27 = add i32 %7, -1
  %28 = shl i32 %21, 1
  %29 = select i1 true, i32 %28, i32 0
  %30 = or i32 %29, 1
  %31 = sub i32 %12, %21
  br label %L2

L2:                                               ; preds = %ft7, %ft5
  %.010 = phi i32 [ %25, %ft5 ], [ %48, %ft7 ]
  %.0 = phi float [ 0x46293E5940000000, %ft5 ], [ %44, %ft7 ]
  %32 = add i32 %.010, %17
  %33 = call i32 @llvm.smax.i32(i32 %32, i32 0)
  %34 = call i32 @llvm.smin.i32(i32 %33, i32 %26)
  %35 = mul i32 %34, %7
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
  %44 = call float @gw.fmin.f32(float %.1, float %43)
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
  %.2 = phi float [ 0x46293E5940000000, %ft ], [ %44, %L4 ]
  %50 = mul i32 %17, %7
  %51 = add i32 %50, %12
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
define void @dilate_u8(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = load i32, ptr %5, align 4, !invariant.load !0
  %7 = load i32, ptr %3, align 4, !invariant.load !0
  %8 = load i32, ptr %4, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.x()
  %10 = call i32 @gw.ntid.x()
  %11 = call i32 @gw.tid.x()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = call i32 @gw.ctaid.y()
  %15 = call i32 @gw.ntid.y()
  %16 = call i32 @gw.tid.y()
  %17 = mul i32 %14, %15
  %18 = add i32 %17, %16
  %19 = shl i32 %6, 1
  %20 = select i1 true, i32 %19, i32 0
  %21 = add i32 %20, %13
  %22 = icmp slt i32 %21, %7
  %23 = add i32 %20, %18
  %24 = icmp slt i32 %23, %8
  %25 = and i1 %22, %24
  %26 = xor i1 %25, true
  br i1 %26, label %L, label %ft

ft:                                               ; preds = %entry
  br label %L1

L1:                                               ; preds = %ft
  %27 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %27 to ptr
  %28 = icmp slt i32 %6, 0
  br i1 %28, label %L2, label %ft6

ft6:                                              ; preds = %L1
  %29 = load i64, ptr %1, align 8, !invariant.load !0
  %30 = add i32 %20, 1
  %31 = mul i32 %7, %18
  %32 = add i32 %31, %13
  br label %L3

L3:                                               ; preds = %ft8, %ft6
  %.012 = phi i32 [ %32, %ft6 ], [ %43, %ft8 ]
  %.011 = phi i32 [ 0, %ft6 ], [ %42, %ft8 ]
  %.09 = phi i32 [ 0, %ft6 ], [ %38, %ft8 ]
  %33 = sext i32 %.012 to i64
  %34 = add i64 %29, %33
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.010 = phi i32 [ %30, %L3 ], [ %39, %ft7 ]
  %.1 = phi i32 [ %.09, %L3 ], [ %38, %ft7 ]
  %.0 = phi i64 [ %34, %L3 ], [ %40, %ft7 ]
  %35 = inttoptr i64 %.0 to ptr
  %36 = load i8, ptr %35, align 1
  %37 = zext i8 %36 to i32
  %38 = call i32 @llvm.smax.i32(i32 %.1, i32 %37)
  %39 = add i32 %.010, -1
  %40 = add i64 %.0, 1
  %41 = icmp eq i32 %39, 0
  br i1 %41, label %L5, label %ft7

ft7:                                              ; preds = %L4
  br label %L4

L5:                                               ; preds = %L4
  %42 = add i32 %.011, 1
  %43 = add i32 %.012, %7
  %44 = icmp eq i32 %.011, %20
  br i1 %44, label %L2, label %ft8

ft8:                                              ; preds = %L5
  br label %L3

L2:                                               ; preds = %L5, %L1
  %.2 = phi i32 [ 0, %L1 ], [ %38, %L5 ]
  %45 = mul i32 %18, %7
  %46 = add i32 %45, %13
  %47 = sext i32 %46 to i64
  %48 = mul i64 %47, 4
  %49 = add i64 %27, %48
  %50 = getelementptr i8, ptr %root, i64 %48
  store i32 %.2, ptr %50, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind
define void @box_clamp(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = load i32, ptr %4, align 4, !invariant.load !0
  %7 = load i32, ptr %3, align 4, !invariant.load !0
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
  %28 = add i32 %6, -1
  %29 = add i32 %7, -1
  %30 = or i32 %25, 1
  %31 = sub i32 %12, %21
  br label %L2

L2:                                               ; preds = %ft7, %ft5
  %.010 = phi i32 [ %27, %ft5 ], [ %48, %ft7 ]
  %.0 = phi float [ 0.000000e+00, %ft5 ], [ %44, %ft7 ]
  %32 = add i32 %.010, %17
  %33 = call i32 @llvm.smax.i32(i32 %32, i32 0)
  %34 = call i32 @llvm.smin.i32(i32 %33, i32 %28)
  %35 = mul i32 %34, %7
  br label %L3

L3:                                               ; preds = %ft6, %L2
  %.09 = phi i32 [ %31, %L2 ], [ %46, %ft6 ]
  %.08 = phi i32 [ %30, %L2 ], [ %45, %ft6 ]
  %.1 = phi float [ %.0, %L2 ], [ %44, %ft6 ]
  %36 = call i32 @llvm.smax.i32(i32 %.09, i32 0)
  %37 = call i32 @llvm.smin.i32(i32 %36, i32 %29)
  %38 = add i32 %37, %35
  %39 = sext i32 %38 to i64
  %40 = mul i64 %39, 4
  %41 = add i64 %26, %40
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
  %50 = or i32 %25, 1
  %51 = mul i32 %50, %50
  %52 = sitofp i32 %51 to float
  %53 = fdiv float %.2, %52
  %54 = mul i32 %17, %7
  %55 = add i32 %54, %12
  %56 = sext i32 %55 to i64
  %57 = mul i64 %56, 4
  %58 = add i64 %22, %57
  %59 = getelementptr i8, ptr %root11, i64 %57
  store float %53, ptr %59, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @box_zero(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = load i32, ptr %4, align 4, !invariant.load !0
  %7 = load i32, ptr %3, align 4, !invariant.load !0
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
  %21 = load i32, ptr %5, align 4, !invariant.load !0
  %22 = load i64, ptr %2, align 8, !invariant.load !0
  %root16 = inttoptr i64 %22 to ptr
  %23 = icmp slt i32 %21, 0
  br i1 %23, label %L1, label %ft7

ft7:                                              ; preds = %ft
  %24 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %24 to ptr
  %25 = sub i32 0, %21
  %26 = shl i32 %21, 1
  %27 = select i1 true, i32 %26, i32 0
  %28 = or i32 %27, 1
  %29 = sub i32 %12, %21
  %30 = sub i32 %17, %21
  %31 = mul i32 %7, %30
  br label %L2

L3:                                               ; preds = %L5
  %32 = add i32 %.014, 1
  %33 = add i32 %.015, %7
  %34 = icmp eq i32 %.014, %21
  br i1 %34, label %L1, label %ft8

ft8:                                              ; preds = %L3
  br label %L2

L2:                                               ; preds = %ft8, %ft7
  %.015 = phi i32 [ %31, %ft7 ], [ %33, %ft8 ]
  %.014 = phi i32 [ %25, %ft7 ], [ %32, %ft8 ]
  %.0 = phi i32 [ 0, %ft7 ], [ %.1, %ft8 ]
  %35 = add i32 %.014, %17
  %36 = icmp slt i32 %35, 0
  %37 = icmp slt i32 %35, %6
  br label %L4

L5:                                               ; preds = %L6, %ft10, %L4
  %.1 = phi i32 [ %.2, %L4 ], [ %.2, %ft10 ], [ %52, %L6 ]
  %38 = add i32 %.012, -1
  %39 = add i32 %.013, 1
  %40 = icmp eq i32 %38, 0
  br i1 %40, label %L3, label %ft9

ft9:                                              ; preds = %L5
  br label %L4

L4:                                               ; preds = %ft9, %L2
  %.013 = phi i32 [ %29, %L2 ], [ %39, %ft9 ]
  %.012 = phi i32 [ %28, %L2 ], [ %38, %ft9 ]
  %.2 = phi i32 [ %.0, %L2 ], [ %.1, %ft9 ]
  br i1 %36, label %L5, label %ft10

ft10:                                             ; preds = %L4
  %41 = icmp sgt i32 %.013, -1
  %42 = icmp slt i32 %.013, %7
  %43 = and i1 %37, %42
  %44 = and i1 %43, %41
  %45 = xor i1 %44, true
  br i1 %45, label %L5, label %ft11

ft11:                                             ; preds = %ft10
  br label %L6

L6:                                               ; preds = %ft11
  %46 = add i32 %.015, %.013
  %47 = sext i32 %46 to i64
  %48 = mul i64 %47, 4
  %49 = add i64 %24, %48
  %50 = getelementptr i8, ptr %root, i64 %48
  %51 = load i32, ptr %50, align 4
  %52 = add i32 %51, %.2
  br label %L5

L1:                                               ; preds = %L3, %ft
  %.3 = phi i32 [ 0, %ft ], [ %.1, %L3 ]
  %53 = mul i32 %17, %7
  %54 = add i32 %53, %12
  %55 = sext i32 %54 to i64
  %56 = mul i64 %55, 4
  %57 = add i64 %22, %56
  %58 = getelementptr i8, ptr %root16, i64 %56
  store i32 %.3, ptr %58, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @gauss_clamp(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = getelementptr inbounds i8, ptr %0, i64 32
  %7 = load i32, ptr %5, align 4, !invariant.load !0
  %8 = load i32, ptr %4, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.x()
  %10 = call i32 @gw.ntid.x()
  %11 = call i32 @gw.tid.x()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = call i32 @gw.ctaid.y()
  %15 = call i32 @gw.ntid.y()
  %16 = call i32 @gw.tid.y()
  %17 = mul i32 %14, %15
  %18 = add i32 %17, %16
  %19 = icmp sge i32 %13, %8
  %20 = icmp sge i32 %18, %7
  %21 = or i1 %19, %20
  br i1 %21, label %L, label %ft

ft:                                               ; preds = %entry
  %22 = load i32, ptr %6, align 4, !invariant.load !0
  %23 = load i64, ptr %3, align 8, !invariant.load !0
  %root11 = inttoptr i64 %23 to ptr
  %24 = icmp slt i32 %22, 0
  br i1 %24, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %25 = load i64, ptr %1, align 8, !invariant.load !0
  %root10 = inttoptr i64 %25 to ptr
  %26 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %26 to ptr
  %27 = sub i32 0, %22
  %28 = add i32 %7, -1
  %29 = add i32 %8, -1
  %30 = shl i32 %22, 1
  %31 = select i1 true, i32 %30, i32 0
  %32 = or i32 %31, 1
  %33 = sub i32 %13, %22
  br label %L2

L2:                                               ; preds = %ft7, %ft5
  %.09 = phi i32 [ %27, %ft5 ], [ %62, %ft7 ]
  %.0 = phi float [ 0.000000e+00, %ft5 ], [ %59, %ft7 ]
  %34 = add i32 %.09, %18
  %35 = call i32 @llvm.smax.i32(i32 %34, i32 0)
  %36 = call i32 @llvm.smin.i32(i32 %35, i32 %28)
  %37 = add i32 %.09, %22
  %38 = sext i32 %37 to i64
  %39 = mul i64 %38, 4
  %40 = add i64 %26, %39
  %41 = getelementptr i8, ptr %root, i64 %39
  %42 = load float, ptr %41, align 4
  %43 = mul i32 %36, %8
  br label %L3

L3:                                               ; preds = %ft6, %L2
  %.08 = phi i32 [ 0, %L2 ], [ %60, %ft6 ]
  %.1 = phi float [ %.0, %L2 ], [ %59, %ft6 ]
  %44 = add i32 %33, %.08
  %45 = call i32 @llvm.smax.i32(i32 %44, i32 0)
  %46 = call i32 @llvm.smin.i32(i32 %45, i32 %29)
  %47 = sext i32 %.08 to i64
  %48 = mul i64 %47, 4
  %49 = add i64 %26, %48
  %50 = getelementptr i8, ptr %root, i64 %48
  %51 = load float, ptr %50, align 4
  %52 = fmul float %42, %51
  %53 = add i32 %46, %43
  %54 = sext i32 %53 to i64
  %55 = mul i64 %54, 4
  %56 = add i64 %25, %55
  %57 = getelementptr i8, ptr %root10, i64 %55
  %58 = load float, ptr %57, align 4
  %59 = call float @llvm.fma.f32(float %52, float %58, float %.1)
  %60 = add i32 %.08, 1
  %61 = icmp eq i32 %32, %60
  br i1 %61, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L3

L4:                                               ; preds = %L3
  %62 = add i32 %.09, 1
  %63 = icmp eq i32 %.09, %22
  br i1 %63, label %L1, label %ft7

ft7:                                              ; preds = %L4
  br label %L2

L1:                                               ; preds = %L4, %ft
  %.2 = phi float [ 0.000000e+00, %ft ], [ %59, %L4 ]
  %64 = mul i32 %18, %8
  %65 = add i32 %64, %13
  %66 = sext i32 %65 to i64
  %67 = mul i64 %66, 4
  %68 = add i64 %23, %67
  %69 = getelementptr i8, ptr %root11, i64 %67
  store float %.2, ptr %69, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @conv_wrap(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = getelementptr inbounds i8, ptr %0, i64 32
  %7 = load i32, ptr %5, align 4, !invariant.load !0
  %8 = load i32, ptr %4, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.x()
  %10 = call i32 @gw.ntid.x()
  %11 = mul i32 %9, %10
  %12 = call i32 @gw.tid.x()
  %13 = add i32 %11, %12
  %14 = call i32 @gw.ctaid.y()
  %15 = call i32 @gw.ntid.y()
  %16 = call i32 @gw.tid.y()
  %17 = mul i32 %14, %15
  %18 = add i32 %17, %16
  %19 = icmp sge i32 %13, %8
  %20 = icmp sge i32 %18, %7
  %21 = or i1 %19, %20
  br i1 %21, label %L, label %ft

ft:                                               ; preds = %entry
  %22 = load i32, ptr %6, align 4, !invariant.load !0
  %23 = load i64, ptr %3, align 8, !invariant.load !0
  %root14 = inttoptr i64 %23 to ptr
  %24 = icmp slt i32 %22, 0
  br i1 %24, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %25 = load i64, ptr %1, align 8, !invariant.load !0
  %root13 = inttoptr i64 %25 to ptr
  %26 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %26 to ptr
  %27 = sub i32 0, %22
  %28 = add i32 %18, %7
  %29 = shl i32 %22, 1
  %30 = select i1 true, i32 %29, i32 0
  %31 = or i32 %30, 1
  %32 = add i32 %12, %8
  %33 = add i32 %32, %11
  %34 = sub i32 %33, %22
  br label %L2

L2:                                               ; preds = %ft7, %ft5
  %.012 = phi i32 [ 0, %ft5 ], [ %70, %ft7 ]
  %.011 = phi i32 [ %27, %ft5 ], [ %69, %ft7 ]
  %.0 = phi float [ 0.000000e+00, %ft5 ], [ %64, %ft7 ]
  %35 = add i32 %28, %.011
  %36 = icmp eq i32 %7, 0
  %37 = icmp eq i32 %35, -2147483648
  %38 = icmp eq i32 %7, -1
  %39 = and i1 %37, %38
  %40 = or i1 %36, %39
  %41 = select i1 %40, i32 1, i32 %7
  %42 = srem i32 %35, %41
  %43 = select i1 %36, i32 %35, i32 %42
  %44 = mul i32 %43, %8
  br label %L3

L3:                                               ; preds = %ft6, %L2
  %.010 = phi i32 [ %.012, %L2 ], [ %67, %ft6 ]
  %.09 = phi i32 [ %34, %L2 ], [ %66, %ft6 ]
  %.08 = phi i32 [ %31, %L2 ], [ %65, %ft6 ]
  %.1 = phi float [ %.0, %L2 ], [ %64, %ft6 ]
  %45 = icmp eq i32 %8, 0
  %46 = icmp eq i32 %.09, -2147483648
  %47 = icmp eq i32 %8, -1
  %48 = and i1 %46, %47
  %49 = or i1 %45, %48
  %50 = select i1 %49, i32 1, i32 %8
  %51 = srem i32 %.09, %50
  %52 = select i1 %45, i32 %.09, i32 %51
  %53 = sext i32 %.010 to i64
  %54 = mul i64 %53, 4
  %55 = add i64 %26, %54
  %56 = getelementptr i8, ptr %root, i64 %54
  %57 = load float, ptr %56, align 4
  %58 = add i32 %44, %52
  %59 = sext i32 %58 to i64
  %60 = mul i64 %59, 4
  %61 = add i64 %25, %60
  %62 = getelementptr i8, ptr %root13, i64 %60
  %63 = load float, ptr %62, align 4
  %64 = call float @llvm.fma.f32(float %57, float %63, float %.1)
  %65 = add i32 %.08, -1
  %66 = add i32 %.09, 1
  %67 = add i32 %.010, 1
  %68 = icmp eq i32 %65, 0
  br i1 %68, label %L4, label %ft6

ft6:                                              ; preds = %L3
  br label %L3

L4:                                               ; preds = %L3
  %69 = add i32 %.011, 1
  %70 = add i32 %.012, %31
  %71 = icmp eq i32 %.011, %22
  br i1 %71, label %L1, label %ft7

ft7:                                              ; preds = %L4
  br label %L2

L1:                                               ; preds = %L4, %ft
  %.2 = phi float [ 0.000000e+00, %ft ], [ %64, %L4 ]
  %72 = mul i32 %18, %8
  %73 = add i32 %72, %13
  %74 = sext i32 %73 to i64
  %75 = mul i64 %74, 4
  %76 = add i64 %23, %75
  %77 = getelementptr i8, ptr %root14, i64 %75
  store float %.2, ptr %77, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @conv_zero(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = getelementptr inbounds i8, ptr %0, i64 32
  %7 = load i32, ptr %5, align 4, !invariant.load !0
  %8 = load i32, ptr %4, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.x()
  %10 = call i32 @gw.ntid.x()
  %11 = call i32 @gw.tid.x()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = call i32 @gw.ctaid.y()
  %15 = call i32 @gw.ntid.y()
  %16 = call i32 @gw.tid.y()
  %17 = mul i32 %14, %15
  %18 = add i32 %17, %16
  %19 = icmp sge i32 %13, %8
  %20 = icmp sge i32 %18, %7
  %21 = or i1 %19, %20
  br i1 %21, label %L, label %ft

ft:                                               ; preds = %entry
  %22 = load i32, ptr %6, align 4, !invariant.load !0
  %23 = load i64, ptr %3, align 8, !invariant.load !0
  %root19 = inttoptr i64 %23 to ptr
  %24 = icmp slt i32 %22, 0
  br i1 %24, label %L1, label %ft7

ft7:                                              ; preds = %ft
  %25 = load i64, ptr %1, align 8, !invariant.load !0
  %root18 = inttoptr i64 %25 to ptr
  %26 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %26 to ptr
  %27 = sub i32 0, %22
  %28 = shl i32 %22, 1
  %29 = select i1 true, i32 %28, i32 0
  %30 = or i32 %29, 1
  %31 = sub i32 %13, %22
  %32 = sub i32 %18, %22
  %33 = mul i32 %8, %32
  br label %L2

L3:                                               ; preds = %L5
  %34 = add i32 %.015, 1
  %35 = add i32 %.016, %8
  %36 = add i32 %.017, %30
  %37 = icmp eq i32 %.015, %22
  br i1 %37, label %L1, label %ft8

ft8:                                              ; preds = %L3
  br label %L2

L2:                                               ; preds = %ft8, %ft7
  %.017 = phi i32 [ 0, %ft7 ], [ %36, %ft8 ]
  %.016 = phi i32 [ %33, %ft7 ], [ %35, %ft8 ]
  %.015 = phi i32 [ %27, %ft7 ], [ %34, %ft8 ]
  %.0 = phi float [ 0.000000e+00, %ft7 ], [ %.1, %ft8 ]
  %38 = add i32 %.015, %18
  %39 = icmp slt i32 %38, 0
  %40 = icmp slt i32 %38, %7
  br label %L4

L5:                                               ; preds = %L6, %ft10, %L4
  %.1 = phi float [ %.2, %L4 ], [ %.2, %ft10 ], [ %61, %L6 ]
  %41 = add i32 %.012, -1
  %42 = add i32 %.013, 1
  %43 = add i32 %.014, 1
  %44 = icmp eq i32 %41, 0
  br i1 %44, label %L3, label %ft9

ft9:                                              ; preds = %L5
  br label %L4

L4:                                               ; preds = %ft9, %L2
  %.014 = phi i32 [ %.017, %L2 ], [ %43, %ft9 ]
  %.013 = phi i32 [ %31, %L2 ], [ %42, %ft9 ]
  %.012 = phi i32 [ %30, %L2 ], [ %41, %ft9 ]
  %.2 = phi float [ %.0, %L2 ], [ %.1, %ft9 ]
  br i1 %39, label %L5, label %ft10

ft10:                                             ; preds = %L4
  %45 = icmp sgt i32 %.013, -1
  %46 = icmp slt i32 %.013, %8
  %47 = and i1 %40, %46
  %48 = and i1 %47, %45
  %49 = xor i1 %48, true
  br i1 %49, label %L5, label %ft11

ft11:                                             ; preds = %ft10
  br label %L6

L6:                                               ; preds = %ft11
  %50 = sext i32 %.014 to i64
  %51 = mul i64 %50, 4
  %52 = add i64 %26, %51
  %53 = add i32 %.016, %.013
  %54 = sext i32 %53 to i64
  %55 = mul i64 %54, 4
  %56 = add i64 %25, %55
  %57 = getelementptr i8, ptr %root, i64 %51
  %58 = load float, ptr %57, align 4
  %59 = getelementptr i8, ptr %root18, i64 %55
  %60 = load float, ptr %59, align 4
  %61 = call float @llvm.fma.f32(float %58, float %60, float %.2)
  br label %L5

L1:                                               ; preds = %L3, %ft
  %.3 = phi float [ 0.000000e+00, %ft ], [ %.1, %L3 ]
  %62 = mul i32 %18, %8
  %63 = add i32 %62, %13
  %64 = sext i32 %63 to i64
  %65 = mul i64 %64, 4
  %66 = add i64 %23, %65
  %67 = getelementptr i8, ptr %root19, i64 %65
  store float %.3, ptr %67, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @conv_int(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 28
  %6 = getelementptr inbounds i8, ptr %0, i64 32
  %7 = load i32, ptr %6, align 4, !invariant.load !0
  %8 = load i32, ptr %4, align 4, !invariant.load !0
  %9 = load i32, ptr %5, align 4, !invariant.load !0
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
  %20 = call i32 @llvm.smin.i32(i32 %14, i32 %19)
  %21 = icmp sge i32 %20, %7
  %22 = sub i32 %8, %7
  %23 = icmp slt i32 %14, %22
  %24 = sub i32 %9, %7
  %25 = icmp slt i32 %19, %24
  %26 = and i1 %23, %25
  %27 = and i1 %26, %21
  %28 = xor i1 %27, true
  br i1 %28, label %L, label %ft

ft:                                               ; preds = %entry
  br label %L1

L1:                                               ; preds = %ft
  %29 = load i64, ptr %3, align 8, !invariant.load !0
  %root16 = inttoptr i64 %29 to ptr
  %30 = icmp slt i32 %7, 0
  br i1 %30, label %L2, label %ft6

ft6:                                              ; preds = %L1
  %31 = load i64, ptr %1, align 8, !invariant.load !0
  %root15 = inttoptr i64 %31 to ptr
  %32 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %32 to ptr
  %33 = sub i32 0, %7
  %34 = shl i32 %7, 1
  %35 = select i1 true, i32 %34, i32 0
  %36 = or i32 %35, 1
  %37 = sub i32 %19, %7
  %38 = mul i32 %8, %37
  %39 = add i32 %38, %14
  %40 = sub i32 %39, %7
  br label %L3

L3:                                               ; preds = %ft8, %ft6
  %.014 = phi i32 [ 0, %ft6 ], [ %59, %ft8 ]
  %.013 = phi i32 [ %40, %ft6 ], [ %58, %ft8 ]
  %.012 = phi i32 [ %33, %ft6 ], [ %57, %ft8 ]
  %.0 = phi i32 [ 0, %ft6 ], [ %52, %ft8 ]
  br label %L4

L4:                                               ; preds = %ft7, %L3
  %.011 = phi i32 [ %.014, %L3 ], [ %55, %ft7 ]
  %.010 = phi i32 [ %.013, %L3 ], [ %54, %ft7 ]
  %.09 = phi i32 [ %36, %L3 ], [ %53, %ft7 ]
  %.1 = phi i32 [ %.0, %L3 ], [ %52, %ft7 ]
  %41 = sext i32 %.011 to i64
  %42 = mul i64 %41, 4
  %43 = add i64 %32, %42
  %44 = getelementptr i8, ptr %root, i64 %42
  %45 = load i32, ptr %44, align 4
  %46 = sext i32 %.010 to i64
  %47 = mul i64 %46, 4
  %48 = add i64 %31, %47
  %49 = getelementptr i8, ptr %root15, i64 %47
  %50 = load i32, ptr %49, align 4
  %51 = mul i32 %50, %45
  %52 = add i32 %51, %.1
  %53 = add i32 %.09, -1
  %54 = add i32 %.010, 1
  %55 = add i32 %.011, 1
  %56 = icmp eq i32 %53, 0
  br i1 %56, label %L5, label %ft7

ft7:                                              ; preds = %L4
  br label %L4

L5:                                               ; preds = %L4
  %57 = add i32 %.012, 1
  %58 = add i32 %.013, %8
  %59 = add i32 %.014, %36
  %60 = icmp eq i32 %.012, %7
  br i1 %60, label %L2, label %ft8

ft8:                                              ; preds = %L5
  br label %L3

L2:                                               ; preds = %L5, %L1
  %.2 = phi i32 [ 0, %L1 ], [ %52, %L5 ]
  %61 = mul i32 %19, %8
  %62 = add i32 %61, %14
  %63 = sext i32 %62 to i64
  %64 = mul i64 %63, 4
  %65 = add i64 %29, %64
  %66 = getelementptr i8, ptr %root16, i64 %64
  store i32 %.2, ptr %66, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind
define void @fir_causal(ptr noalias readonly %0, ptr %shared) #0 {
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
  %root10 = inttoptr i64 %14 to ptr
  %15 = icmp slt i32 %13, 1
  br i1 %15, label %L1, label %ft4

ft4:                                              ; preds = %ft
  %16 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %16 to ptr
  %17 = load i64, ptr %2, align 8, !invariant.load !0
  br label %L2

L3:                                               ; preds = %ft6, %L2
  %.07 = phi float [ %.1, %L2 ], [ %30, %ft6 ]
  %18 = add i32 %.08, -1
  %19 = add i32 %.09, -1
  %20 = add i64 %.0, 4
  %21 = icmp eq i32 %18, 0
  br i1 %21, label %L1, label %ft5

ft5:                                              ; preds = %L3
  br label %L2

L2:                                               ; preds = %ft5, %ft4
  %.09 = phi i32 [ %11, %ft4 ], [ %19, %ft5 ]
  %.08 = phi i32 [ %13, %ft4 ], [ %18, %ft5 ]
  %.1 = phi float [ 0.000000e+00, %ft4 ], [ %.07, %ft5 ]
  %.0 = phi i64 [ %17, %ft4 ], [ %20, %ft5 ]
  %22 = icmp slt i32 %.09, 0
  br i1 %22, label %L3, label %ft6

ft6:                                              ; preds = %L2
  %23 = zext i32 %.09 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %16, %24
  %26 = inttoptr i64 %.0 to ptr
  %27 = load float, ptr %26, align 4
  %28 = getelementptr i8, ptr %root, i64 %24
  %29 = load float, ptr %28, align 4
  %30 = call float @llvm.fma.f32(float %27, float %29, float %.1)
  br label %L3

L1:                                               ; preds = %L3, %ft
  %.2 = phi float [ 0.000000e+00, %ft ], [ %.07, %L3 ]
  %31 = sext i32 %11 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %14, %32
  %34 = getelementptr i8, ptr %root10, i64 %32
  store float %.2, ptr %34, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @fir_valid(ptr noalias readonly %0, ptr %shared) #0 {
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
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.07 = phi i32 [ %12, %ft3 ], [ %28, %ft4 ]
  %.06 = phi i32 [ %6, %ft3 ], [ %27, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %26, %ft4 ]
  %.0 = phi i64 [ %18, %ft3 ], [ %29, %ft4 ]
  %19 = inttoptr i64 %.0 to ptr
  %20 = load float, ptr %19, align 4
  %21 = sext i32 %.07 to i64
  %22 = mul i64 %21, 4
  %23 = add i64 %17, %22
  %24 = getelementptr i8, ptr %root, i64 %22
  %25 = load float, ptr %24, align 4
  %26 = call float @llvm.fma.f32(float %20, float %25, float %.05)
  %27 = add i32 %.06, -1
  %28 = add i32 %.07, 1
  %29 = add i64 %.0, 4
  %30 = icmp eq i32 %27, 0
  br i1 %30, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %26, %L2 ]
  %31 = sext i32 %12 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %15, %32
  %34 = getelementptr i8, ptr %root8, i64 %32
  store float %.1, ptr %34, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @local_contrast(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = load i32, ptr %5, align 4, !invariant.load !0
  %7 = load i32, ptr %3, align 4, !invariant.load !0
  %8 = load i32, ptr %4, align 4, !invariant.load !0
  %9 = call i32 @gw.ctaid.x()
  %10 = call i32 @gw.ntid.x()
  %11 = call i32 @gw.tid.x()
  %12 = mul i32 %9, %10
  %13 = add i32 %12, %11
  %14 = call i32 @gw.ctaid.y()
  %15 = call i32 @gw.ntid.y()
  %16 = call i32 @gw.tid.y()
  %17 = mul i32 %14, %15
  %18 = add i32 %17, %16
  %19 = call i32 @llvm.smin.i32(i32 %13, i32 %18)
  %20 = icmp sge i32 %19, %6
  %21 = sub i32 %7, %6
  %22 = icmp slt i32 %13, %21
  %23 = sub i32 %8, %6
  %24 = icmp slt i32 %18, %23
  %25 = and i1 %22, %24
  %26 = and i1 %25, %20
  %27 = xor i1 %26, true
  br i1 %27, label %L, label %ft

ft:                                               ; preds = %entry
  br label %L1

L1:                                               ; preds = %ft
  %28 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %28 to ptr
  %29 = load i64, ptr %2, align 8, !invariant.load !0
  %root13 = inttoptr i64 %29 to ptr
  %30 = icmp slt i32 %6, 0
  %31 = shl i32 %6, 1
  %32 = select i1 true, i32 %31, i32 0
  br i1 %30, label %L2, label %ft6

ft6:                                              ; preds = %L1
  %33 = sub i32 0, %6
  %34 = or i32 %32, 1
  %35 = sub i32 %18, %6
  %36 = mul i32 %7, %35
  %37 = add i32 %36, %13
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
  %41 = add i64 %28, %40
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
  %51 = mul i32 %18, %7
  %52 = add i32 %51, %13
  %53 = sext i32 %52 to i64
  %54 = mul i64 %53, 4
  %55 = add i64 %28, %54
  %56 = getelementptr i8, ptr %root, i64 %54
  %57 = load float, ptr %56, align 4
  %58 = or i32 %32, 1
  %59 = mul i32 %58, %58
  %60 = sitofp i32 %59 to float
  %61 = fdiv float %.2, %60
  %62 = fsub float %57, %61
  %63 = add i64 %29, %54
  %64 = getelementptr i8, ptr %root13, i64 %54
  store float %62, ptr %64, align 4
  br label %L

L:                                                ; preds = %L2, %entry
  ret void
}

; Function Attrs: nounwind
define void @ema(ptr noalias readonly %0, ptr %shared) #0 {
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
  %root = inttoptr i64 %12 to ptr
  %13 = icmp slt i32 %10, 0
  br i1 %13, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %14 = load float, ptr %4, align 4, !invariant.load !0
  %15 = load i64, ptr %1, align 8, !invariant.load !0
  %16 = fsub float 1.000000e+00, %14
  %17 = add i32 %10, 1
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %17, %ft3 ], [ %22, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %21, %ft4 ]
  %.0 = phi i64 [ %15, %ft3 ], [ %23, %ft4 ]
  %18 = inttoptr i64 %.0 to ptr
  %19 = load float, ptr %18, align 4
  %20 = fmul float %19, %14
  %21 = call float @llvm.fma.f32(float %16, float %.05, float %20)
  %22 = add i32 %.06, -1
  %23 = add i64 %.0, 4
  %24 = icmp eq i32 %22, 0
  br i1 %24, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %21, %L2 ]
  %25 = sext i32 %10 to i64
  %26 = mul i64 %25, 4
  %27 = add i64 %12, %26
  %28 = getelementptr i8, ptr %root, i64 %26
  store float %.1, ptr %28, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @running_dot(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %21, %ft4 ]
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
  %.1 = phi float [ 0.000000e+00, %ft ], [ %21, %L2 ]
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
define void @drain(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.06 = phi i32 [ %9, %ft3 ], [ %18, %ft4 ]
  %.05 = phi float [ 1.000000e+02, %ft3 ], [ %17, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %19, %ft4 ]
  %14 = inttoptr i64 %.0 to ptr
  %15 = load float, ptr %14, align 4
  %16 = fneg float %15
  %17 = call float @llvm.fma.f32(float %16, float %15, float %.05)
  %18 = add i32 %.06, -1
  %19 = add i64 %.0, 4
  %20 = icmp eq i32 %18, 0
  br i1 %20, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 1.000000e+02, %ft ], [ %17, %L2 ]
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
define void @biquad(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = getelementptr inbounds i8, ptr %0, i64 28
  %7 = getelementptr inbounds i8, ptr %0, i64 32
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
  %16 = icmp slt i32 %13, 0
  br i1 %16, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %17 = load float, ptr %7, align 4, !invariant.load !0
  %18 = load float, ptr %6, align 4, !invariant.load !0
  %19 = load float, ptr %5, align 4, !invariant.load !0
  %20 = load float, ptr %4, align 4, !invariant.load !0
  %21 = load i64, ptr %1, align 8, !invariant.load !0
  %22 = add i32 %13, 1
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.08 = phi i32 [ %22, %ft3 ], [ %31, %ft4 ]
  %.07 = phi float [ 0.000000e+00, %ft3 ], [ %30, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %24, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %.07, %ft4 ]
  %.0 = phi i64 [ %21, %ft3 ], [ %32, %ft4 ]
  %23 = inttoptr i64 %.0 to ptr
  %24 = load float, ptr %23, align 4
  %25 = fmul float %24, %20
  %26 = call float @llvm.fma.f32(float %.06, float %19, float %25)
  %27 = fneg float %.07
  %28 = call float @llvm.fma.f32(float %27, float %18, float %26)
  %29 = fneg float %.05
  %30 = call float @llvm.fma.f32(float %29, float %17, float %28)
  %31 = add i32 %.08, -1
  %32 = add i64 %.0, 4
  %33 = icmp eq i32 %31, 0
  br i1 %33, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %30, %L2 ]
  %34 = sext i32 %13 to i64
  %35 = mul i64 %34, 4
  %36 = add i64 %15, %35
  %37 = getelementptr i8, ptr %root, i64 %35
  store float %.1, ptr %37, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @cummax(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.05 = phi float [ 0xFFF0000000000000, %ft3 ], [ %17, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %19, %ft4 ]
  %15 = inttoptr i64 %.0 to ptr
  %16 = load float, ptr %15, align 4
  %17 = call float @gw.fmax.f32(float %.05, float %16)
  %18 = add i32 %.06, -1
  %19 = add i64 %.0, 4
  %20 = icmp eq i32 %18, 0
  br i1 %20, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0xFFF0000000000000, %ft ], [ %17, %L2 ]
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
define void @cummax_gt(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.06 = phi i32 [ %14, %ft3 ], [ %19, %ft4 ]
  %.05 = phi float [ 0xC6293E5940000000, %ft3 ], [ %18, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %20, %ft4 ]
  %15 = inttoptr i64 %.0 to ptr
  %16 = load float, ptr %15, align 4
  %17 = fcmp ogt float %16, %.05
  %18 = select i1 %17, float %16, float %.05
  %19 = add i32 %.06, -1
  %20 = add i64 %.0, 4
  %21 = icmp eq i32 %19, 0
  br i1 %21, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0xC6293E5940000000, %ft ], [ %18, %L2 ]
  %22 = sext i32 %9 to i64
  %23 = mul i64 %22, 4
  %24 = add i64 %11, %23
  %25 = getelementptr i8, ptr %root, i64 %23
  store float %.1, ptr %25, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @horner_hash(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.06 = phi i32 [ %14, %ft3 ], [ %19, %ft4 ]
  %.05 = phi i32 [ 5381, %ft3 ], [ %18, %ft4 ]
  %.0 = phi i64 [ %13, %ft3 ], [ %20, %ft4 ]
  %15 = inttoptr i64 %.0 to ptr
  %16 = load i32, ptr %15, align 4
  %17 = mul i32 %.05, 33
  %18 = add i32 %17, %16
  %19 = add i32 %.06, -1
  %20 = add i64 %.0, 4
  %21 = icmp eq i32 %19, 0
  br i1 %21, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ 5381, %ft ], [ %18, %L2 ]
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
define void @lcg_jump(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 12
  %4 = load i32, ptr %2, align 4, !invariant.load !0
  %5 = call i32 @gw.ctaid.x()
  %6 = call i32 @gw.ntid.x()
  %7 = call i32 @gw.tid.x()
  %8 = mul i32 %5, %6
  %9 = add i32 %8, %7
  %10 = icmp sge i32 %9, %4
  br i1 %10, label %L, label %ft

ft:                                               ; preds = %entry
  %11 = load i32, ptr %3, align 4, !invariant.load !0
  %12 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %12 to ptr
  %13 = icmp slt i32 %9, 1
  br i1 %13, label %L1, label %ft3

ft3:                                              ; preds = %ft
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.05 = phi i32 [ %11, %ft3 ], [ %15, %ft4 ]
  %.0 = phi i32 [ %9, %ft3 ], [ %16, %ft4 ]
  %14 = mul i32 %.05, 1664525
  %15 = add i32 %14, 1013904223
  %16 = add i32 %.0, -1
  %17 = icmp eq i32 %16, 0
  br i1 %17, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ %11, %ft ], [ %15, %L2 ]
  %18 = sext i32 %9 to i64
  %19 = mul i64 %18, 4
  %20 = add i64 %12, %19
  %21 = getelementptr i8, ptr %root, i64 %19
  store i32 %.1, ptr %21, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @xorshift(ptr noalias readonly %0, ptr %shared) #0 {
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
  %11 = icmp slt i32 %8, 1
  br i1 %11, label %L1, label %ft3

ft3:                                              ; preds = %ft
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.05 = phi i32 [ %8, %ft3 ], [ %21, %ft4 ]
  %.0 = phi i32 [ -1831433054, %ft3 ], [ %20, %ft4 ]
  %12 = shl i32 %.0, 13
  %13 = select i1 true, i32 %12, i32 0
  %14 = xor i32 %13, %.0
  %15 = lshr i32 %14, 17
  %16 = select i1 true, i32 %15, i32 0
  %17 = xor i32 %16, %14
  %18 = shl i32 %17, 5
  %19 = select i1 true, i32 %18, i32 0
  %20 = xor i32 %19, %17
  %21 = add i32 %.05, -1
  %22 = icmp eq i32 %21, 0
  br i1 %22, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi i32 [ -1831433054, %ft ], [ %20, %L2 ]
  %23 = sext i32 %8 to i64
  %24 = mul i64 %23, 4
  %25 = add i64 %10, %24
  %26 = getelementptr i8, ptr %root, i64 %24
  store i32 %.1, ptr %26, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @suffix_i32(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.03 = phi i32 [ 0, %ft ], [ %19, %L1 ]
  %.0 = phi i64 [ %16, %ft ], [ %21, %L1 ]
  %17 = inttoptr i64 %.0 to ptr
  %18 = load i32, ptr %17, align 4
  %19 = add i32 %18, %.03
  %20 = add i32 %.04, 1
  %21 = add i64 %.0, 4
  %22 = icmp slt i32 %20, %4
  br i1 %22, label %L1, label %ft2

ft2:                                              ; preds = %L1
  %23 = shl i64 %13, 2
  %24 = select i1 true, i64 %23, i64 0
  %25 = add i64 %12, %24
  %26 = getelementptr i8, ptr %root, i64 %24
  store i32 %19, ptr %26, align 4
  br label %L

L:                                                ; preds = %ft2, %entry
  ret void
}

; Function Attrs: nounwind
define void @suffix_max(ptr noalias readonly %0, ptr %shared) #0 {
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
  %.03 = phi float [ 0xFFF0000000000000, %ft ], [ %19, %L1 ]
  %.0 = phi i64 [ %16, %ft ], [ %21, %L1 ]
  %17 = inttoptr i64 %.0 to ptr
  %18 = load float, ptr %17, align 4
  %19 = call float @gw.fmax.f32(float %.03, float %18)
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
define void @leaky_rows(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = load i32, ptr %3, align 4, !invariant.load !0
  %6 = load i32, ptr %4, align 4, !invariant.load !0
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
  %17 = icmp sge i32 %11, %5
  %18 = icmp sge i32 %16, %6
  %19 = or i1 %17, %18
  br i1 %19, label %L, label %ft

ft:                                               ; preds = %entry
  %20 = load i64, ptr %2, align 8, !invariant.load !0
  %root7 = inttoptr i64 %20 to ptr
  %21 = icmp slt i32 %11, 0
  br i1 %21, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %22 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %22 to ptr
  %23 = mul i32 %16, %5
  %24 = add i32 %11, 1
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.06 = phi i32 [ %23, %ft3 ], [ %34, %ft4 ]
  %.05 = phi i32 [ %24, %ft3 ], [ %33, %ft4 ]
  %.0 = phi float [ 0.000000e+00, %ft3 ], [ %32, %ft4 ]
  %25 = sext i32 %.06 to i64
  %26 = mul i64 %25, 4
  %27 = add i64 %22, %26
  %28 = getelementptr i8, ptr %root, i64 %26
  %29 = load float, ptr %28, align 4
  %30 = call float @llvm.fma.f32(float %.0, float 0x3FECCCCCC0000000, float %29)
  %31 = fcmp olt float %30, 0.000000e+00
  %32 = select i1 %31, float 0.000000e+00, float %30
  %33 = add i32 %.05, -1
  %34 = add i32 %.06, 1
  %35 = icmp eq i32 %33, 0
  br i1 %35, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.1 = phi float [ 0.000000e+00, %ft ], [ %32, %L2 ]
  %36 = mul i32 %16, %5
  %37 = add i32 %36, %11
  %38 = sext i32 %37 to i64
  %39 = mul i64 %38, 4
  %40 = add i64 %20, %39
  %41 = getelementptr i8, ptr %root7, i64 %39
  store float %.1, ptr %41, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @prefix_mean(ptr noalias readonly %0, ptr %shared) #0 {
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
  %21 = add i32 %9, 1
  %22 = sitofp i32 %21 to float
  %23 = fdiv float %.1, %22
  %24 = sext i32 %9 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %11, %25
  %27 = getelementptr i8, ptr %root, i64 %25
  store float %23, ptr %27, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nounwind
define void @hist_u16(ptr noalias readonly %0, ptr %shared) #0 {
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
define void @hist_shift(ptr noalias readonly %0, ptr %shared) #0 {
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
  %18 = call i32 @llvm.umin.i32(i32 8, i32 32)
  %19 = lshr i32 %17, 20
  %20 = select i1 true, i32 %19, i32 0
  %21 = icmp ult i32 %18, 32
  %22 = shl i32 -1, %18
  %23 = select i1 %21, i32 %22, i32 0
  %24 = xor i32 %23, -1
  %25 = and i32 %20, %24
  %26 = zext i32 %25 to i64
  %27 = mul i64 %26, 4
  %28 = add i64 %12, %27
  %29 = getelementptr i8, ptr %root1, i64 %27
  %30 = atomicrmw add ptr %29, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.umin.i32(i32, i32) #2

; Function Attrs: nounwind
define void @hist_two(ptr noalias readonly %0, ptr %shared) #0 {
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
  %25 = getelementptr i8, ptr %root, i64 %15
  %26 = load i8, ptr %25, align 1
  %27 = zext i8 %26 to i16
  %28 = lshr i16 %27, 4
  %29 = select i1 true, i16 %28, i16 0
  %30 = zext i16 %29 to i32
  %31 = zext i32 %30 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %13, %32
  %34 = getelementptr i8, ptr %root2, i64 %32
  %35 = atomicrmw add ptr %34, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @hist_2d(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = load i32, ptr %3, align 4, !invariant.load !0
  %6 = load i32, ptr %4, align 4, !invariant.load !0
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
  %17 = icmp sge i32 %11, %5
  %18 = icmp sge i32 %16, %6
  %19 = or i1 %17, %18
  br i1 %19, label %L, label %ft

ft:                                               ; preds = %entry
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %20 to ptr
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %root1 = inttoptr i64 %21 to ptr
  %22 = mul i32 %16, %5
  %23 = add i32 %22, %11
  %24 = sext i32 %23 to i64
  %25 = add i64 %20, %24
  %26 = getelementptr i8, ptr %root, i64 %24
  %27 = load i8, ptr %26, align 1
  %28 = zext i8 %27 to i64
  %29 = and i64 %28, 252
  %30 = add i64 %21, %29
  %31 = getelementptr i8, ptr %root1, i64 %29
  %32 = atomicrmw add ptr %31, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @hist_weighted(ptr noalias readonly %0, ptr %shared) #0 {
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
  %18 = lshr i32 %17, 3
  %19 = select i1 true, i32 %18, i32 0
  %20 = zext i32 %19 to i64
  %21 = mul i64 %20, 4
  %22 = add i64 %12, %21
  %23 = getelementptr i8, ptr %root1, i64 %21
  %24 = atomicrmw add ptr %23, i32 %17 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @joint_hist(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = zext i8 %18 to i16
  %20 = and i16 %19, 240
  %21 = add i64 %14, %15
  %22 = getelementptr i8, ptr %root1, i64 %15
  %23 = load i8, ptr %22, align 1
  %24 = zext i8 %23 to i16
  %25 = lshr i16 %24, 4
  %26 = select i1 true, i16 %25, i16 0
  %27 = or i16 %26, %20
  %28 = zext i16 %27 to i32
  %29 = zext i32 %28 to i64
  %30 = mul i64 %29, 4
  %31 = add i64 %13, %30
  %32 = getelementptr i8, ptr %root2, i64 %30
  %33 = atomicrmw add ptr %32, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @bucket_max(ptr noalias readonly %0, ptr %shared) #0 {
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
  %18 = and i32 %17, 63
  %19 = zext i32 %18 to i64
  %20 = mul i64 %19, 4
  %21 = add i64 %12, %20
  %22 = lshr i32 %17, 6
  %23 = select i1 true, i32 %22, i32 0
  %24 = getelementptr i8, ptr %root1, i64 %20
  %25 = atomicrmw max ptr %24, i32 %23 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @count_if(ptr noalias readonly %0, ptr %shared) #0 {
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
  %19 = icmp sge i32 %18, %12
  br i1 %19, label %L, label %ft1

ft1:                                              ; preds = %ft
  %20 = load i64, ptr %2, align 8, !invariant.load !0
  %21 = inttoptr i64 %20 to ptr
  %22 = atomicrmw add ptr %21, i32 1 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft1, %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @sum_2d(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = load i32, ptr %3, align 4, !invariant.load !0
  %6 = load i32, ptr %4, align 4, !invariant.load !0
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
  %17 = icmp sge i32 %11, %5
  %18 = icmp sge i32 %16, %6
  %19 = or i1 %17, %18
  br i1 %19, label %L, label %ft

ft:                                               ; preds = %entry
  %20 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %20 to ptr
  %21 = load i64, ptr %2, align 8, !invariant.load !0
  %22 = mul i32 %16, %5
  %23 = add i32 %22, %11
  %24 = sext i32 %23 to i64
  %25 = mul i64 %24, 4
  %26 = add i64 %20, %25
  %27 = getelementptr i8, ptr %root, i64 %25
  %28 = load i32, ptr %27, align 4
  %29 = inttoptr i64 %21 to ptr
  %30 = atomicrmw add ptr %29, i32 %28 syncscope("gw.device") monotonic, align 4
  br label %L

L:                                                ; preds = %ft, %entry
  ret void
}

; Function Attrs: nounwind
define void @coulomb(ptr noalias readonly %0, ptr %shared) #0 {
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
  %root11 = inttoptr i64 %11 to ptr
  %12 = icmp slt i32 %4, 1
  %13 = sext i32 %9 to i64
  %14 = mul i64 %13, 16
  br i1 %12, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %15 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %15 to ptr
  %16 = add i64 %15, %14
  %17 = getelementptr i8, ptr %root, i64 %14
  %18 = load float, ptr %17, align 4
  %19 = getelementptr inbounds i8, ptr %17, i64 4
  %20 = load float, ptr %19, align 4
  %21 = getelementptr i8, ptr %root, i64 %14
  %22 = getelementptr i8, ptr %21, i64 8
  %23 = load float, ptr %22, align 4
  %24 = add i64 %15, 8
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.010 = phi i32 [ %4, %ft3 ], [ %49, %ft4 ]
  %.08 = phi float [ 0.000000e+00, %ft3 ], [ %46, %ft4 ]
  %.06 = phi float [ 0.000000e+00, %ft3 ], [ %47, %ft4 ]
  %.05 = phi float [ 0.000000e+00, %ft3 ], [ %48, %ft4 ]
  %.0 = phi i64 [ %24, %ft3 ], [ %50, %ft4 ]
  %25 = inttoptr i64 %.0 to ptr
  %26 = getelementptr i8, ptr %25, i64 -8
  %27 = load float, ptr %26, align 4
  %28 = getelementptr inbounds i8, ptr %26, i64 4
  %29 = load float, ptr %28, align 4
  %30 = getelementptr inbounds i8, ptr %26, i64 8
  %31 = load float, ptr %30, align 4
  %32 = getelementptr inbounds i8, ptr %26, i64 12
  %33 = load float, ptr %32, align 4
  %34 = fsub float %27, %18
  %35 = fsub float %29, %20
  %36 = fsub float %31, %23
  %37 = fmul float %35, %35
  %38 = call float @llvm.fma.f32(float %34, float %34, float %37)
  %39 = call float @llvm.fma.f32(float %36, float %36, float %38)
  %40 = fadd float %39, 0x3F50624DE0000000
  %41 = call float @llvm.sqrt.f32(float %40)
  %42 = fdiv float 1.000000e+00, %41
  %43 = fmul float %33, %42
  %44 = fmul float %42, %43
  %45 = fmul float %42, %44
  %46 = call float @llvm.fma.f32(float %34, float %45, float %.08)
  %47 = call float @llvm.fma.f32(float %35, float %45, float %.06)
  %48 = call float @llvm.fma.f32(float %36, float %45, float %.05)
  %49 = add i32 %.010, -1
  %50 = add i64 %.0, 16
  %51 = icmp eq i32 %49, 0
  br i1 %51, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.19 = phi float [ 0.000000e+00, %ft ], [ %46, %L2 ]
  %.17 = phi float [ 0.000000e+00, %ft ], [ %47, %L2 ]
  %.1 = phi float [ 0.000000e+00, %ft ], [ %48, %L2 ]
  %52 = add i64 %11, %14
  %53 = getelementptr i8, ptr %root11, i64 %14
  store float %.19, ptr %53, align 4
  %54 = getelementptr inbounds i8, ptr %53, i64 4
  store float %.17, ptr %54, align 4
  %55 = getelementptr inbounds i8, ptr %53, i64 8
  store float %.1, ptr %55, align 4
  %56 = getelementptr inbounds i8, ptr %53, i64 12
  store float 0.000000e+00, ptr %56, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.sqrt.f32(float) #2

attributes #0 = { nounwind }
attributes #1 = { nounwind willreturn memory(none) }
attributes #2 = { nocallback nofree nosync nounwind speculatable willreturn memory(none) }

!0 = !{}
