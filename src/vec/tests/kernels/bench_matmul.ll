
define void @k(ptr noalias readonly %0, ptr %shared) #0 {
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
  %root17 = inttoptr i64 %18 to ptr
  %19 = icmp slt i32 %5, 1
  %20 = mul i32 %10, %5
  br i1 %19, label %L1, label %ft5

ft5:                                              ; preds = %ft
  %21 = load i64, ptr %1, align 8, !invariant.load !0
  %22 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %22 to ptr
  %23 = and i32 %5, 3
  %24 = icmp ult i32 %5, 4
  br i1 %24, label %L2, label %ft6

ft6:                                              ; preds = %ft5
  %25 = and i32 %5, 2147483644
  %26 = shl i32 %5, 2
  %27 = select i1 true, i32 %26, i32 0
  %28 = shl i32 %5, 1
  %29 = select i1 true, i32 %28, i32 0
  %30 = mul i32 %5, 3
  %31 = sext i32 %20 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %32, %21
  %34 = add i64 %33, 8
  br label %L3

L3:                                               ; preds = %ft7, %ft6
  %.013 = phi i32 [ %15, %ft6 ], [ %74, %ft7 ]
  %.012 = phi i32 [ 0, %ft6 ], [ %73, %ft7 ]
  %.011 = phi float [ 0.000000e+00, %ft6 ], [ %72, %ft7 ]
  %.0 = phi i64 [ %34, %ft6 ], [ %75, %ft7 ]
  %35 = inttoptr i64 %.0 to ptr
  %36 = getelementptr i8, ptr %35, i64 -8
  %37 = load float, ptr %36, align 4
  %38 = sext i32 %.013 to i64
  %39 = mul i64 %38, 4
  %40 = add i64 %22, %39
  %41 = getelementptr i8, ptr %root, i64 %39
  %42 = load float, ptr %41, align 4
  %43 = call float @llvm.fma.f32(float %37, float %42, float %.011)
  %44 = inttoptr i64 %.0 to ptr
  %45 = getelementptr i8, ptr %44, i64 -4
  %46 = load float, ptr %45, align 4
  %47 = add i32 %5, %.013
  %48 = sext i32 %47 to i64
  %49 = mul i64 %48, 4
  %50 = add i64 %22, %49
  %51 = getelementptr i8, ptr %root, i64 %49
  %52 = load float, ptr %51, align 4
  %53 = call float @llvm.fma.f32(float %46, float %52, float %43)
  %54 = inttoptr i64 %.0 to ptr
  %55 = load float, ptr %54, align 4
  %56 = add i32 %29, %.013
  %57 = sext i32 %56 to i64
  %58 = mul i64 %57, 4
  %59 = add i64 %22, %58
  %60 = getelementptr i8, ptr %root, i64 %58
  %61 = load float, ptr %60, align 4
  %62 = call float @llvm.fma.f32(float %55, float %61, float %53)
  %63 = inttoptr i64 %.0 to ptr
  %64 = getelementptr i8, ptr %63, i64 4
  %65 = load float, ptr %64, align 4
  %66 = add i32 %30, %.013
  %67 = sext i32 %66 to i64
  %68 = mul i64 %67, 4
  %69 = add i64 %22, %68
  %70 = getelementptr i8, ptr %root, i64 %68
  %71 = load float, ptr %70, align 4
  %72 = call float @llvm.fma.f32(float %65, float %71, float %62)
  %73 = add i32 %.012, 4
  %74 = add i32 %.013, %27
  %75 = add i64 %.0, 16
  %76 = icmp eq i32 %25, %73
  br i1 %76, label %L2, label %ft7

ft7:                                              ; preds = %L3
  br label %L3

L2:                                               ; preds = %L3, %ft5
  %.016 = phi i32 [ 0, %ft5 ], [ %25, %L3 ]
  %.1 = phi float [ 0.000000e+00, %ft5 ], [ %72, %L3 ]
  %77 = icmp eq i32 %23, 0
  br i1 %77, label %L1, label %ft8

ft8:                                              ; preds = %L2
  %78 = mul i32 %.016, %5
  %79 = add i32 %78, %15
  %80 = add i32 %.016, %20
  %81 = sext i32 %80 to i64
  %82 = mul i64 %81, 4
  %83 = add i64 %21, %82
  br label %L4

L4:                                               ; preds = %L4, %ft8
  %.015 = phi i32 [ %23, %ft8 ], [ %94, %L4 ]
  %.014 = phi i32 [ %79, %ft8 ], [ %92, %L4 ]
  %.2 = phi float [ %.1, %ft8 ], [ %91, %L4 ]
  %.010 = phi i64 [ %83, %ft8 ], [ %93, %L4 ]
  %84 = inttoptr i64 %.010 to ptr
  %85 = load float, ptr %84, align 4
  %86 = sext i32 %.014 to i64
  %87 = mul i64 %86, 4
  %88 = add i64 %22, %87
  %89 = getelementptr i8, ptr %root, i64 %87
  %90 = load float, ptr %89, align 4
  %91 = call float @llvm.fma.f32(float %85, float %90, float %.2)
  %92 = add i32 %.014, %5
  %93 = add i64 %.010, 4
  %94 = add i32 %.015, -1
  %95 = icmp ne i32 %94, 0
  br i1 %95, label %L4, label %ft9

ft9:                                              ; preds = %L4
  br label %L1

L1:                                               ; preds = %ft9, %L2, %ft
  %.3 = phi float [ 0.000000e+00, %ft ], [ %.1, %L2 ], [ %91, %ft9 ]
  %96 = add i32 %20, %15
  %97 = sext i32 %96 to i64
  %98 = mul i64 %97, 4
  %99 = add i64 %18, %98
  %100 = getelementptr i8, ptr %root17, i64 %98
  store float %.3, ptr %100, align 4
  br label %L

L:                                                ; preds = %L1, %entry
  ret void
}

declare i32 @gw.ctaid.y() #1

declare i32 @gw.ntid.y() #1

declare i32 @gw.tid.y() #1

declare i32 @gw.ctaid.x() #1

declare i32 @gw.ntid.x() #1

declare i32 @gw.tid.x() #1

declare i32 @llvm.smax.i32(i32, i32) #2

declare float @llvm.fma.f32(float, float, float) #2

attributes #0 = { nounwind }
attributes #1 = { nounwind willreturn memory(none) }
attributes #2 = { nocallback nofree nosync nounwind speculatable willreturn memory(none) }

!0 = !{}
