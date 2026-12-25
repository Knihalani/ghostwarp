
declare i32 @gw.ctaid.x() #0

declare i32 @gw.ntid.x() #0

declare i32 @gw.tid.x() #0

declare i32 @gw.ctaid.y() #0

declare i32 @gw.ntid.y() #0

declare i32 @gw.tid.y() #0

define void @k(ptr noalias readonly %0, ptr %shared) #1 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 20
  %5 = getelementptr inbounds i8, ptr %0, i64 24
  %6 = getelementptr inbounds i8, ptr %0, i64 32
  %7 = getelementptr inbounds i8, ptr %0, i64 40
  %8 = load i32, ptr %5, align 4, !invariant.load !0
  %9 = load i32, ptr %3, align 4, !invariant.load !0
  %10 = load i32, ptr %4, align 4, !invariant.load !0
  %11 = call i32 @gw.ctaid.x()
  %12 = call i32 @gw.ntid.x()
  %13 = call i32 @gw.tid.x()
  %14 = mul i32 %11, %12
  %15 = add i32 %14, %13
  %16 = add i32 %15, 1
  %17 = call i32 @gw.ctaid.y()
  %18 = call i32 @gw.ntid.y()
  %19 = call i32 @gw.tid.y()
  %20 = mul i32 %17, %18
  %21 = add i32 %20, %19
  %22 = add i32 %21, 1
  %23 = add i32 %9, -1
  %24 = icmp sge i32 %16, %23
  %25 = add i32 %10, -1
  %26 = icmp sge i32 %22, %25
  %27 = or i1 %24, %26
  %28 = icmp slt i32 %8, 3
  %29 = or i1 %27, %28
  br i1 %29, label %L, label %ft

ft:                                               ; preds = %entry
  %30 = load double, ptr %7, align 8, !invariant.load !0
  %31 = load double, ptr %6, align 8, !invariant.load !0
  %32 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %32 to ptr
  %33 = load i64, ptr %2, align 8, !invariant.load !0
  %root8 = inttoptr i64 %33 to ptr
  %34 = sext i32 %9 to i64
  %35 = sext i32 %10 to i64
  %36 = sext i32 %9 to i64
  %37 = mul i64 %35, %36
  %38 = sext i32 %22 to i64
  %39 = mul i64 %34, %38
  %40 = sext i32 %16 to i64
  %41 = add i64 %39, %40
  %42 = and i32 %8, 1
  %43 = icmp eq i32 %8, 3
  %44 = shl i64 %34, 3
  %45 = select i1 true, i64 %44, i64 0
  %46 = shl i64 %37, 3
  %47 = select i1 true, i64 %46, i64 0
  br i1 %43, label %L1, label %ft3

ft3:                                              ; preds = %ft
  %48 = sext i32 %10 to i64
  %49 = and i32 %8, -2
  %50 = add i32 %49, -2
  %51 = shl i64 %41, 3
  %52 = select i1 true, i64 %51, i64 0
  %53 = add i64 %32, %52
  %54 = shl i64 %37, 4
  %55 = select i1 true, i64 %54, i64 0
  %56 = shl i64 %48, 1
  %57 = select i1 true, i64 %56, i64 0
  %58 = add i64 %57, %38
  %59 = mul i64 %58, %34
  %60 = shl i64 %59, 3
  %61 = select i1 true, i64 %60, i64 0
  %62 = shl i64 %40, 3
  %63 = select i1 true, i64 %62, i64 0
  %64 = add i64 %61, %63
  %65 = add i64 %64, %32
  %66 = add i64 %65, 8
  %67 = shl i64 %48, 4
  %68 = select i1 true, i64 %67, i64 0
  %69 = shl i64 %38, 3
  %70 = select i1 true, i64 %69, i64 0
  %71 = add i64 %68, %70
  %72 = add i64 %71, 8
  %73 = mul i64 %72, %34
  %74 = add i64 %73, %63
  %75 = add i64 %32, %74
  %76 = mul i64 %48, 24
  %77 = add i64 %76, %70
  %78 = mul i64 %77, %34
  %79 = add i64 %78, %63
  %80 = add i64 %32, %79
  %81 = add i64 %33, %64
  %82 = add i64 %48, %38
  %83 = add i64 %82, -1
  %84 = mul i64 %83, %34
  %85 = shl i64 %84, 3
  %86 = select i1 true, i64 %85, i64 0
  %87 = add i64 %86, %63
  %88 = add i64 %32, %87
  %89 = add i64 %58, -1
  %90 = mul i64 %89, %34
  %91 = shl i64 %90, 3
  %92 = select i1 true, i64 %91, i64 0
  %93 = add i64 %92, %63
  %94 = add i64 %32, %93
  %95 = mul i64 %82, %34
  %96 = add i64 %95, %40
  %97 = shl i64 %96, 3
  %98 = select i1 true, i64 %97, i64 0
  %99 = add i64 %33, %98
  %100 = add i64 %32, %98
  %101 = add i64 %98, %45
  %102 = add i64 %32, %101
  %103 = add i64 %47, %98
  %104 = add i64 %32, %103
  br label %L2

L2:                                               ; preds = %L2, %ft3
  %.07 = phi i64 [ 0, %ft3 ], [ %182, %L2 ]
  %.06 = phi i64 [ 0, %ft3 ], [ %180, %L2 ]
  %105 = add i64 %100, %.07
  %106 = getelementptr i8, ptr %root, i64 %98
  %107 = getelementptr i8, ptr %106, i64 %.07
  %108 = load double, ptr %107, align 8, !invariant.load !0
  %109 = getelementptr i8, ptr %root, i64 %98
  %110 = getelementptr i8, ptr %109, i64 %.07
  %111 = getelementptr i8, ptr %110, i64 -8
  %112 = load double, ptr %111, align 8, !invariant.load !0
  %113 = getelementptr i8, ptr %root, i64 %98
  %114 = getelementptr i8, ptr %113, i64 %.07
  %115 = getelementptr i8, ptr %114, i64 8
  %116 = load double, ptr %115, align 8, !invariant.load !0
  %117 = fadd double %112, %116
  %118 = add i64 %88, %.07
  %119 = getelementptr i8, ptr %root, i64 %87
  %120 = getelementptr i8, ptr %119, i64 %.07
  %121 = load double, ptr %120, align 8, !invariant.load !0
  %122 = fadd double %117, %121
  %123 = add i64 %102, %.07
  %124 = getelementptr i8, ptr %root, i64 %101
  %125 = getelementptr i8, ptr %124, i64 %.07
  %126 = load double, ptr %125, align 8, !invariant.load !0
  %127 = fadd double %122, %126
  %128 = add i64 %53, %.07
  %129 = getelementptr i8, ptr %root, i64 %52
  %130 = getelementptr i8, ptr %129, i64 %.07
  %131 = load double, ptr %130, align 8, !invariant.load !0
  %132 = fadd double %127, %131
  %133 = add i64 %104, %.07
  %134 = getelementptr i8, ptr %root, i64 %103
  %135 = getelementptr i8, ptr %134, i64 %.07
  %136 = load double, ptr %135, align 8, !invariant.load !0
  %137 = fadd double %132, %136
  %138 = fmul double %137, %30
  %139 = call double @llvm.fma.f64(double %108, double %31, double %138)
  %140 = add i64 %99, %.07
  %141 = getelementptr i8, ptr %root8, i64 %98
  %142 = getelementptr i8, ptr %141, i64 %.07
  store double %139, ptr %142, align 8
  %143 = add i64 %66, %.07
  %144 = getelementptr i8, ptr %root, i64 %64
  %145 = getelementptr i8, ptr %144, i64 8
  %146 = getelementptr i8, ptr %145, i64 %.07
  %147 = getelementptr i8, ptr %146, i64 -8
  %148 = load double, ptr %147, align 8, !invariant.load !0
  %149 = getelementptr i8, ptr %root, i64 %64
  %150 = getelementptr i8, ptr %149, i64 8
  %151 = getelementptr i8, ptr %150, i64 %.07
  %152 = getelementptr i8, ptr %151, i64 -16
  %153 = load double, ptr %152, align 8, !invariant.load !0
  %154 = getelementptr i8, ptr %root, i64 %64
  %155 = getelementptr i8, ptr %154, i64 8
  %156 = getelementptr i8, ptr %155, i64 %.07
  %157 = load double, ptr %156, align 8, !invariant.load !0
  %158 = fadd double %153, %157
  %159 = add i64 %94, %.07
  %160 = getelementptr i8, ptr %root, i64 %93
  %161 = getelementptr i8, ptr %160, i64 %.07
  %162 = load double, ptr %161, align 8, !invariant.load !0
  %163 = fadd double %158, %162
  %164 = add i64 %75, %.07
  %165 = getelementptr i8, ptr %root, i64 %74
  %166 = getelementptr i8, ptr %165, i64 %.07
  %167 = load double, ptr %166, align 8, !invariant.load !0
  %168 = fadd double %163, %167
  %169 = fadd double %168, %108
  %170 = add i64 %80, %.07
  %171 = getelementptr i8, ptr %root, i64 %79
  %172 = getelementptr i8, ptr %171, i64 %.07
  %173 = load double, ptr %172, align 8, !invariant.load !0
  %174 = fadd double %169, %173
  %175 = fmul double %174, %30
  %176 = call double @llvm.fma.f64(double %148, double %31, double %175)
  %177 = add i64 %81, %.07
  %178 = getelementptr i8, ptr %root8, i64 %64
  %179 = getelementptr i8, ptr %178, i64 %.07
  store double %176, ptr %179, align 8
  %180 = add i64 %.06, 2
  %181 = trunc i64 %180 to i32
  %182 = add i64 %.07, %55
  %183 = icmp ne i32 %50, %181
  br i1 %183, label %L2, label %ft4

ft4:                                              ; preds = %L2
  %184 = add i64 %180, 1
  br label %L1

L1:                                               ; preds = %ft4, %ft
  %.0 = phi i64 [ 1, %ft ], [ %184, %ft4 ]
  %185 = icmp eq i32 %42, 0
  br i1 %185, label %L, label %ft5

ft5:                                              ; preds = %L1
  %186 = mul i64 %37, %.0
  %187 = add i64 %41, %186
  %188 = shl i64 %187, 3
  %189 = select i1 true, i64 %188, i64 0
  %190 = add i64 %32, %189
  %191 = getelementptr i8, ptr %root, i64 %189
  %192 = load double, ptr %191, align 8, !invariant.load !0
  %193 = getelementptr i8, ptr %root, i64 %189
  %194 = getelementptr i8, ptr %193, i64 -8
  %195 = load double, ptr %194, align 8, !invariant.load !0
  %196 = getelementptr i8, ptr %root, i64 %189
  %197 = getelementptr i8, ptr %196, i64 8
  %198 = load double, ptr %197, align 8, !invariant.load !0
  %199 = fadd double %195, %198
  %200 = sub i64 %187, %34
  %201 = shl i64 %200, 3
  %202 = select i1 true, i64 %201, i64 0
  %203 = add i64 %32, %202
  %204 = getelementptr i8, ptr %root, i64 %202
  %205 = load double, ptr %204, align 8, !invariant.load !0
  %206 = fadd double %199, %205
  %207 = add i64 %190, %45
  %208 = getelementptr i8, ptr %root, i64 %189
  %209 = getelementptr i8, ptr %208, i64 %45
  %210 = load double, ptr %209, align 8, !invariant.load !0
  %211 = fadd double %206, %210
  %212 = sub i64 %187, %37
  %213 = shl i64 %212, 3
  %214 = select i1 true, i64 %213, i64 0
  %215 = add i64 %32, %214
  %216 = getelementptr i8, ptr %root, i64 %214
  %217 = load double, ptr %216, align 8, !invariant.load !0
  %218 = fadd double %211, %217
  %219 = add i64 %190, %47
  %220 = getelementptr i8, ptr %root, i64 %189
  %221 = getelementptr i8, ptr %220, i64 %47
  %222 = load double, ptr %221, align 8, !invariant.load !0
  %223 = fadd double %218, %222
  %224 = fmul double %223, %30
  %225 = call double @llvm.fma.f64(double %192, double %31, double %224)
  %226 = add i64 %33, %189
  %227 = getelementptr i8, ptr %root8, i64 %189
  store double %225, ptr %227, align 8
  br label %L

L:                                                ; preds = %ft5, %L1, %entry
  ret void
}

declare double @llvm.fma.f64(double, double, double) #2

attributes #0 = { nounwind willreturn memory(none) }
attributes #1 = { nounwind }
attributes #2 = { nocallback nofree nosync nounwind speculatable willreturn memory(none) }

!0 = !{}
