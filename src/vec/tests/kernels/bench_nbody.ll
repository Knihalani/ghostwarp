
define void @k(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = load i32, ptr %3, align 4, !invariant.load !0
  %5 = load i64, ptr %2, align 8, !invariant.load !0
  %root15 = inttoptr i64 %5 to ptr
  %6 = call i32 @gw.ctaid.x()
  %7 = call i32 @gw.ntid.x()
  %8 = call i32 @gw.tid.x()
  %9 = mul i32 %6, %7
  %10 = add i32 %9, %8
  %11 = sext i32 %10 to i64
  %12 = icmp slt i32 %4, 1
  br i1 %12, label %L, label %ft

ft:                                               ; preds = %entry
  %13 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %13 to ptr
  %14 = sext i32 %10 to i64
  %15 = mul i64 %14, 16
  %16 = add i64 %13, %15
  %17 = getelementptr i8, ptr %root, i64 %15
  %18 = load float, ptr %17, align 4
  %19 = getelementptr inbounds i8, ptr %17, i64 4
  %20 = load float, ptr %19, align 4
  %21 = getelementptr i8, ptr %root, i64 %15
  %22 = getelementptr i8, ptr %21, i64 8
  %23 = load float, ptr %22, align 4
  %24 = and i32 %4, 1
  %25 = icmp eq i32 %4, 1
  br i1 %25, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %26 = call i32 @llvm.umin.i32(i32 30, i32 32)
  %27 = lshr i32 %4, 1
  %28 = select i1 true, i32 %27, i32 0
  %29 = icmp ult i32 %26, 32
  %30 = shl i32 -1, %26
  %31 = select i1 %29, i32 %30, i32 0
  %32 = xor i32 %31, -1
  %33 = and i32 %28, %32
  %34 = zext i32 %33 to i64
  %35 = mul i64 %34, 2
  %36 = add i64 %13, 16
  %37 = trunc i64 %35 to i32
  br label %L2

L2:                                               ; preds = %ft4, %ft3
  %.012 = phi float [ 0.000000e+00, %ft3 ], [ %80, %ft4 ]
  %.09 = phi float [ 0.000000e+00, %ft3 ], [ %81, %ft4 ]
  %.07 = phi float [ 0.000000e+00, %ft3 ], [ %82, %ft4 ]
  %.06 = phi i64 [ %36, %ft3 ], [ %85, %ft4 ]
  %.0 = phi i64 [ 0, %ft3 ], [ %83, %ft4 ]
  %38 = inttoptr i64 %.06 to ptr
  %39 = getelementptr i8, ptr %38, i64 -16
  %40 = load float, ptr %39, align 4
  %41 = getelementptr inbounds i8, ptr %39, i64 4
  %42 = load float, ptr %41, align 4
  %43 = getelementptr inbounds i8, ptr %39, i64 8
  %44 = load float, ptr %43, align 4
  %45 = getelementptr inbounds i8, ptr %39, i64 12
  %46 = load float, ptr %45, align 4
  %47 = fsub float %40, %18
  %48 = fsub float %42, %20
  %49 = fsub float %44, %23
  %50 = fmul float %48, %48
  %51 = call float @llvm.fma.f32(float %47, float %47, float %50)
  %52 = call float @llvm.fma.f32(float %49, float %49, float %51)
  %53 = fadd float %52, 0x3E112E0BE0000000
  %54 = call float @gw.approx.rsqrt.f32(float %53)
  %55 = fmul float %46, %54
  %56 = fmul float %54, %55
  %57 = fmul float %54, %56
  %58 = call float @llvm.fma.f32(float %47, float %57, float %.012)
  %59 = call float @llvm.fma.f32(float %48, float %57, float %.09)
  %60 = call float @llvm.fma.f32(float %49, float %57, float %.07)
  %61 = inttoptr i64 %.06 to ptr
  %62 = load float, ptr %61, align 4
  %63 = getelementptr inbounds i8, ptr %61, i64 4
  %64 = load float, ptr %63, align 4
  %65 = getelementptr inbounds i8, ptr %61, i64 8
  %66 = load float, ptr %65, align 4
  %67 = getelementptr inbounds i8, ptr %61, i64 12
  %68 = load float, ptr %67, align 4
  %69 = fsub float %62, %18
  %70 = fsub float %64, %20
  %71 = fsub float %66, %23
  %72 = fmul float %70, %70
  %73 = call float @llvm.fma.f32(float %69, float %69, float %72)
  %74 = call float @llvm.fma.f32(float %71, float %71, float %73)
  %75 = fadd float %74, 0x3E112E0BE0000000
  %76 = call float @gw.approx.rsqrt.f32(float %75)
  %77 = fmul float %68, %76
  %78 = fmul float %76, %77
  %79 = fmul float %76, %78
  %80 = call float @llvm.fma.f32(float %69, float %79, float %58)
  %81 = call float @llvm.fma.f32(float %70, float %79, float %59)
  %82 = call float @llvm.fma.f32(float %71, float %79, float %60)
  %83 = add i64 %.0, 2
  %84 = trunc i64 %83 to i32
  %85 = add i64 %.06, 32
  %86 = icmp eq i32 %37, %84
  br i1 %86, label %L1, label %ft4

ft4:                                              ; preds = %L2
  br label %L2

L1:                                               ; preds = %L2, %ft
  %.113 = phi float [ 0.000000e+00, %ft ], [ %80, %L2 ]
  %.110 = phi float [ 0.000000e+00, %ft ], [ %81, %L2 ]
  %.18 = phi float [ 0.000000e+00, %ft ], [ %82, %L2 ]
  %.1 = phi i64 [ 0, %ft ], [ %83, %L2 ]
  %87 = icmp eq i32 %24, 0
  br i1 %87, label %L, label %ft5

ft5:                                              ; preds = %L1
  %88 = shl i64 %.1, 4
  %89 = select i1 true, i64 %88, i64 0
  %90 = add i64 %13, %89
  %91 = getelementptr i8, ptr %root, i64 %89
  %92 = load float, ptr %91, align 4
  %93 = getelementptr inbounds i8, ptr %91, i64 4
  %94 = load float, ptr %93, align 4
  %95 = getelementptr inbounds i8, ptr %91, i64 8
  %96 = load float, ptr %95, align 4
  %97 = getelementptr inbounds i8, ptr %91, i64 12
  %98 = load float, ptr %97, align 4
  %99 = fsub float %92, %18
  %100 = fsub float %94, %20
  %101 = fsub float %96, %23
  %102 = fmul float %100, %100
  %103 = call float @llvm.fma.f32(float %99, float %99, float %102)
  %104 = call float @llvm.fma.f32(float %101, float %101, float %103)
  %105 = fadd float %104, 0x3E112E0BE0000000
  %106 = call float @gw.approx.rsqrt.f32(float %105)
  %107 = fmul float %98, %106
  %108 = fmul float %106, %107
  %109 = fmul float %106, %108
  %110 = call float @llvm.fma.f32(float %99, float %109, float %.113)
  %111 = call float @llvm.fma.f32(float %100, float %109, float %.110)
  %112 = call float @llvm.fma.f32(float %101, float %109, float %.18)
  br label %L

L:                                                ; preds = %ft5, %L1, %entry
  %.214 = phi float [ 0.000000e+00, %entry ], [ %.113, %L1 ], [ %110, %ft5 ]
  %.211 = phi float [ 0.000000e+00, %entry ], [ %.110, %L1 ], [ %111, %ft5 ]
  %.2 = phi float [ 0.000000e+00, %entry ], [ %.18, %L1 ], [ %112, %ft5 ]
  %113 = mul i64 %11, 12
  %114 = add i64 %5, %113
  %115 = getelementptr i8, ptr %root15, i64 %113
  store float %.214, ptr %115, align 4
  %116 = getelementptr i8, ptr %root15, i64 %113
  %117 = getelementptr i8, ptr %116, i64 4
  store float %.211, ptr %117, align 4
  %118 = getelementptr i8, ptr %root15, i64 %113
  %119 = getelementptr i8, ptr %118, i64 8
  store float %.2, ptr %119, align 4
  ret void
}

declare i32 @gw.ctaid.x() #1

declare i32 @gw.ntid.x() #1

declare i32 @gw.tid.x() #1

declare i32 @llvm.umin.i32(i32, i32) #2

declare float @llvm.fma.f32(float, float, float) #2

declare float @gw.approx.rsqrt.f32(float) #1

attributes #0 = { nounwind }
attributes #1 = { nounwind willreturn memory(none) }
attributes #2 = { nocallback nofree nosync nounwind speculatable willreturn memory(none) }

!0 = !{}
