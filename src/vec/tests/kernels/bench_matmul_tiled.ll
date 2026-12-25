
declare i32 @gw.ctaid.y() #0

declare i32 @gw.tid.y() #0

declare i32 @gw.ctaid.x() #0

declare i32 @gw.tid.x() #0

declare float @llvm.fma.f32(float, float, float) #1

define void @k(ptr noalias readonly %0, ptr %shared) #2 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = load i32, ptr %4, align 4, !invariant.load !0
  %6 = load i64, ptr %3, align 8, !invariant.load !0
  %root7 = inttoptr i64 %6 to ptr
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
  %18 = mul i32 %12, %5
  br i1 %17, label %L, label %ft

ft:                                               ; preds = %entry
  %19 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %19 to ptr
  %20 = load i64, ptr %2, align 8, !invariant.load !0
  %root6 = inttoptr i64 %20 to ptr
  %21 = call i32 @llvm.umin.i32(i32 31, i32 31)
  %22 = ashr i32 %5, %21
  %23 = lshr i32 %22, 28
  %24 = select i1 true, i32 %23, i32 0
  %25 = add i32 %5, %24
  %26 = call i32 @llvm.umin.i32(i32 4, i32 31)
  %27 = ashr i32 %25, %26
  %28 = sext i32 %8 to i64
  %29 = mul i64 %28, 64
  %30 = add i64 0, %29
  %31 = sext i32 %7 to i64
  %32 = mul i64 %31, 4
  %33 = add i64 %30, %32
  %34 = add i64 1024, %32
  %35 = add i64 %34, %29
  %36 = add i32 %7, %18
  %37 = mul i32 %8, %5
  %38 = add i32 %37, %7
  %39 = add i32 %38, %15
  %40 = shl i32 %5, 4
  %41 = select i1 true, i32 %40, i32 0
  br label %L1

L1:                                               ; preds = %ft2, %ft
  %.05 = phi i32 [ %39, %ft ], [ %238, %ft2 ]
  %.04 = phi i32 [ %36, %ft ], [ %237, %ft2 ]
  %.03 = phi i32 [ %27, %ft ], [ %236, %ft2 ]
  %.0 = phi float [ 0.000000e+00, %ft ], [ %235, %ft2 ]
  %42 = sext i32 %.04 to i64
  %43 = mul i64 %42, 4
  %44 = add i64 %19, %43
  %45 = getelementptr i8, ptr %root, i64 %43
  %46 = load float, ptr %45, align 4
  %47 = add i64 %33, 0
  %48 = trunc i64 %47 to i32
  %49 = zext i32 %48 to i64
  %50 = getelementptr i8, ptr %shared, i64 %49
  store float %46, ptr %50, align 4
  %51 = sext i32 %.05 to i64
  %52 = mul i64 %51, 4
  %53 = add i64 %20, %52
  %54 = getelementptr i8, ptr %root6, i64 %52
  %55 = load float, ptr %54, align 4
  %56 = add i64 %35, 0
  %57 = trunc i64 %56 to i32
  %58 = zext i32 %57 to i64
  %59 = getelementptr i8, ptr %shared, i64 %58
  store float %55, ptr %59, align 4
  call void @gw.barrier(ptr %shared)
  %60 = add i64 %30, 0
  %61 = trunc i64 %60 to i32
  %62 = zext i32 %61 to i64
  %63 = getelementptr i8, ptr %shared, i64 %62
  %64 = load float, ptr %63, align 4
  %65 = add i64 %34, 0
  %66 = trunc i64 %65 to i32
  %67 = zext i32 %66 to i64
  %68 = getelementptr i8, ptr %shared, i64 %67
  %69 = load float, ptr %68, align 4
  %70 = call float @llvm.fma.f32(float %64, float %69, float %.0)
  %71 = add i64 %30, 4
  %72 = trunc i64 %71 to i32
  %73 = zext i32 %72 to i64
  %74 = getelementptr i8, ptr %shared, i64 %73
  %75 = load float, ptr %74, align 4
  %76 = add i64 %34, 64
  %77 = trunc i64 %76 to i32
  %78 = zext i32 %77 to i64
  %79 = getelementptr i8, ptr %shared, i64 %78
  %80 = load float, ptr %79, align 4
  %81 = call float @llvm.fma.f32(float %75, float %80, float %70)
  %82 = add i64 %30, 8
  %83 = trunc i64 %82 to i32
  %84 = zext i32 %83 to i64
  %85 = getelementptr i8, ptr %shared, i64 %84
  %86 = load float, ptr %85, align 4
  %87 = add i64 %34, 128
  %88 = trunc i64 %87 to i32
  %89 = zext i32 %88 to i64
  %90 = getelementptr i8, ptr %shared, i64 %89
  %91 = load float, ptr %90, align 4
  %92 = call float @llvm.fma.f32(float %86, float %91, float %81)
  %93 = add i64 %30, 12
  %94 = trunc i64 %93 to i32
  %95 = zext i32 %94 to i64
  %96 = getelementptr i8, ptr %shared, i64 %95
  %97 = load float, ptr %96, align 4
  %98 = add i64 %34, 192
  %99 = trunc i64 %98 to i32
  %100 = zext i32 %99 to i64
  %101 = getelementptr i8, ptr %shared, i64 %100
  %102 = load float, ptr %101, align 4
  %103 = call float @llvm.fma.f32(float %97, float %102, float %92)
  %104 = add i64 %30, 16
  %105 = trunc i64 %104 to i32
  %106 = zext i32 %105 to i64
  %107 = getelementptr i8, ptr %shared, i64 %106
  %108 = load float, ptr %107, align 4
  %109 = add i64 %34, 256
  %110 = trunc i64 %109 to i32
  %111 = zext i32 %110 to i64
  %112 = getelementptr i8, ptr %shared, i64 %111
  %113 = load float, ptr %112, align 4
  %114 = call float @llvm.fma.f32(float %108, float %113, float %103)
  %115 = add i64 %30, 20
  %116 = trunc i64 %115 to i32
  %117 = zext i32 %116 to i64
  %118 = getelementptr i8, ptr %shared, i64 %117
  %119 = load float, ptr %118, align 4
  %120 = add i64 %34, 320
  %121 = trunc i64 %120 to i32
  %122 = zext i32 %121 to i64
  %123 = getelementptr i8, ptr %shared, i64 %122
  %124 = load float, ptr %123, align 4
  %125 = call float @llvm.fma.f32(float %119, float %124, float %114)
  %126 = add i64 %30, 24
  %127 = trunc i64 %126 to i32
  %128 = zext i32 %127 to i64
  %129 = getelementptr i8, ptr %shared, i64 %128
  %130 = load float, ptr %129, align 4
  %131 = add i64 %34, 384
  %132 = trunc i64 %131 to i32
  %133 = zext i32 %132 to i64
  %134 = getelementptr i8, ptr %shared, i64 %133
  %135 = load float, ptr %134, align 4
  %136 = call float @llvm.fma.f32(float %130, float %135, float %125)
  %137 = add i64 %30, 28
  %138 = trunc i64 %137 to i32
  %139 = zext i32 %138 to i64
  %140 = getelementptr i8, ptr %shared, i64 %139
  %141 = load float, ptr %140, align 4
  %142 = add i64 %34, 448
  %143 = trunc i64 %142 to i32
  %144 = zext i32 %143 to i64
  %145 = getelementptr i8, ptr %shared, i64 %144
  %146 = load float, ptr %145, align 4
  %147 = call float @llvm.fma.f32(float %141, float %146, float %136)
  %148 = add i64 %30, 32
  %149 = trunc i64 %148 to i32
  %150 = zext i32 %149 to i64
  %151 = getelementptr i8, ptr %shared, i64 %150
  %152 = load float, ptr %151, align 4
  %153 = add i64 %34, 512
  %154 = trunc i64 %153 to i32
  %155 = zext i32 %154 to i64
  %156 = getelementptr i8, ptr %shared, i64 %155
  %157 = load float, ptr %156, align 4
  %158 = call float @llvm.fma.f32(float %152, float %157, float %147)
  %159 = add i64 %30, 36
  %160 = trunc i64 %159 to i32
  %161 = zext i32 %160 to i64
  %162 = getelementptr i8, ptr %shared, i64 %161
  %163 = load float, ptr %162, align 4
  %164 = add i64 %34, 576
  %165 = trunc i64 %164 to i32
  %166 = zext i32 %165 to i64
  %167 = getelementptr i8, ptr %shared, i64 %166
  %168 = load float, ptr %167, align 4
  %169 = call float @llvm.fma.f32(float %163, float %168, float %158)
  %170 = add i64 %30, 40
  %171 = trunc i64 %170 to i32
  %172 = zext i32 %171 to i64
  %173 = getelementptr i8, ptr %shared, i64 %172
  %174 = load float, ptr %173, align 4
  %175 = add i64 %34, 640
  %176 = trunc i64 %175 to i32
  %177 = zext i32 %176 to i64
  %178 = getelementptr i8, ptr %shared, i64 %177
  %179 = load float, ptr %178, align 4
  %180 = call float @llvm.fma.f32(float %174, float %179, float %169)
  %181 = add i64 %30, 44
  %182 = trunc i64 %181 to i32
  %183 = zext i32 %182 to i64
  %184 = getelementptr i8, ptr %shared, i64 %183
  %185 = load float, ptr %184, align 4
  %186 = add i64 %34, 704
  %187 = trunc i64 %186 to i32
  %188 = zext i32 %187 to i64
  %189 = getelementptr i8, ptr %shared, i64 %188
  %190 = load float, ptr %189, align 4
  %191 = call float @llvm.fma.f32(float %185, float %190, float %180)
  %192 = add i64 %30, 48
  %193 = trunc i64 %192 to i32
  %194 = zext i32 %193 to i64
  %195 = getelementptr i8, ptr %shared, i64 %194
  %196 = load float, ptr %195, align 4
  %197 = add i64 %34, 768
  %198 = trunc i64 %197 to i32
  %199 = zext i32 %198 to i64
  %200 = getelementptr i8, ptr %shared, i64 %199
  %201 = load float, ptr %200, align 4
  %202 = call float @llvm.fma.f32(float %196, float %201, float %191)
  %203 = add i64 %30, 52
  %204 = trunc i64 %203 to i32
  %205 = zext i32 %204 to i64
  %206 = getelementptr i8, ptr %shared, i64 %205
  %207 = load float, ptr %206, align 4
  %208 = add i64 %34, 832
  %209 = trunc i64 %208 to i32
  %210 = zext i32 %209 to i64
  %211 = getelementptr i8, ptr %shared, i64 %210
  %212 = load float, ptr %211, align 4
  %213 = call float @llvm.fma.f32(float %207, float %212, float %202)
  %214 = add i64 %30, 56
  %215 = trunc i64 %214 to i32
  %216 = zext i32 %215 to i64
  %217 = getelementptr i8, ptr %shared, i64 %216
  %218 = load float, ptr %217, align 4
  %219 = add i64 %34, 896
  %220 = trunc i64 %219 to i32
  %221 = zext i32 %220 to i64
  %222 = getelementptr i8, ptr %shared, i64 %221
  %223 = load float, ptr %222, align 4
  %224 = call float @llvm.fma.f32(float %218, float %223, float %213)
  %225 = add i64 %30, 60
  %226 = trunc i64 %225 to i32
  %227 = zext i32 %226 to i64
  %228 = getelementptr i8, ptr %shared, i64 %227
  %229 = load float, ptr %228, align 4
  %230 = add i64 %34, 960
  %231 = trunc i64 %230 to i32
  %232 = zext i32 %231 to i64
  %233 = getelementptr i8, ptr %shared, i64 %232
  %234 = load float, ptr %233, align 4
  %235 = call float @llvm.fma.f32(float %229, float %234, float %224)
  call void @gw.barrier(ptr %shared)
  %236 = add i32 %.03, -1
  %237 = add i32 %.04, 16
  %238 = add i32 %.05, %41
  %239 = icmp eq i32 %236, 0
  br i1 %239, label %L, label %ft2

ft2:                                              ; preds = %L1
  br label %L1

L:                                                ; preds = %L1, %entry
  %.1 = phi float [ 0.000000e+00, %entry ], [ %235, %L1 ]
  %240 = add i32 %18, %16
  %241 = sext i32 %240 to i64
  %242 = mul i64 %241, 4
  %243 = add i64 %6, %242
  %244 = getelementptr i8, ptr %root7, i64 %242
  store float %.1, ptr %244, align 4
  ret void
}

declare i32 @llvm.umin.i32(i32, i32) #1

declare void @gw.barrier(ptr) #3

attributes #0 = { nounwind willreturn memory(none) }
attributes #1 = { nocallback nofree nosync nounwind speculatable willreturn memory(none) }
attributes #2 = { nounwind }
attributes #3 = { convergent nounwind }

!0 = !{}
