
define void @k(ptr noalias readonly %0, ptr %shared) #0 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = load i32, ptr %3, align 4, !invariant.load !0
  %5 = call i32 @gw.tid.x()
  %6 = call i32 @gw.ctaid.x()
  %7 = call i32 @gw.ntid.x()
  %8 = mul i32 %6, %7
  %9 = add i32 %8, %5
  %10 = icmp sge i32 %9, %4
  br i1 %10, label %L, label %ft

ft:                                               ; preds = %entry
  %11 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %11 to ptr
  %12 = call i32 @gw.nctaid.x()
  %13 = mul i32 %12, %7
  br label %L1

L1:                                               ; preds = %L1, %ft
  %.013 = phi i32 [ %9, %ft ], [ %20, %L1 ]
  %.0 = phi float [ 0.000000e+00, %ft ], [ %19, %L1 ]
  %14 = sext i32 %.013 to i64
  %15 = mul i64 %14, 4
  %16 = add i64 %11, %15
  %17 = getelementptr i8, ptr %root, i64 %15
  %18 = load float, ptr %17, align 4
  %19 = fadd float %.0, %18
  %20 = add i32 %.013, %13
  %21 = icmp slt i32 %20, %4
  br i1 %21, label %L1, label %ft7

ft7:                                              ; preds = %L1
  br label %L

L:                                                ; preds = %ft7, %entry
  %.1 = phi float [ 0.000000e+00, %entry ], [ %19, %ft7 ]
  %22 = zext i32 %5 to i64
  %23 = mul i64 %22, 4
  %24 = add i64 0, %23
  %25 = add i64 %24, 0
  %26 = trunc i64 %25 to i32
  %27 = zext i32 %26 to i64
  %28 = getelementptr i8, ptr %shared, i64 %27
  store float %.1, ptr %28, align 4
  call void @gw.barrier(ptr %shared)
  %29 = icmp ult i32 %7, 2
  br i1 %29, label %L2, label %ft8

ft8:                                              ; preds = %L
  br label %L3

L2:                                               ; preds = %L6, %L
  %30 = icmp eq i32 %5, 0
  br i1 %30, label %L4, label %ft9

ft9:                                              ; preds = %L2
  br label %L5

L4:                                               ; preds = %L2
  %31 = load i64, ptr %2, align 8, !invariant.load !0
  %root14 = inttoptr i64 %31 to ptr
  %32 = zext i32 %6 to i64
  %33 = mul i64 %32, 4
  %34 = add i64 %31, %33
  %35 = getelementptr i8, ptr %shared, i64 0
  %36 = load float, ptr %35, align 4
  %37 = getelementptr i8, ptr %root14, i64 %33
  store float %36, ptr %37, align 4
  br label %L5

L5:                                               ; preds = %L4, %ft9
  ret void

L6:                                               ; preds = %ft11, %L3
  call void @gw.barrier(ptr %shared)
  %38 = icmp ult i32 %.012, 4
  br i1 %38, label %L2, label %ft10

ft10:                                             ; preds = %L6
  br label %L3

L3:                                               ; preds = %ft10, %ft8
  %.012 = phi i32 [ %7, %ft8 ], [ %40, %ft10 ]
  %39 = lshr i32 %.012, 1
  %40 = select i1 true, i32 %39, i32 0
  %41 = icmp uge i32 %5, %40
  br i1 %41, label %L6, label %ft11

ft11:                                             ; preds = %L3
  %42 = add i32 %40, %5
  %43 = zext i32 %42 to i64
  %44 = mul i64 %43, 4
  %45 = add i64 0, %44
  %46 = add i64 %45, 0
  %47 = trunc i64 %46 to i32
  %48 = zext i32 %47 to i64
  %49 = getelementptr i8, ptr %shared, i64 %48
  %50 = load float, ptr %49, align 4
  %51 = add i64 %24, 0
  %52 = trunc i64 %51 to i32
  %53 = zext i32 %52 to i64
  %54 = getelementptr i8, ptr %shared, i64 %53
  %55 = load float, ptr %54, align 4
  %56 = fadd float %50, %55
  %57 = add i64 %24, 0
  %58 = trunc i64 %57 to i32
  %59 = zext i32 %58 to i64
  %60 = getelementptr i8, ptr %shared, i64 %59
  store float %56, ptr %60, align 4
  br label %L6
}

declare i32 @gw.tid.x() #1

declare i32 @gw.ctaid.x() #1

declare i32 @gw.ntid.x() #1

declare i32 @gw.nctaid.x() #1

declare void @gw.barrier(ptr) #2

attributes #0 = { nounwind }
attributes #1 = { nounwind willreturn memory(none) }
attributes #2 = { convergent nounwind }

!0 = !{}
