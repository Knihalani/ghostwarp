; A private array that is written and read at computed indices, two early returns that store results, and a switch that falls through. A prototype disagreed with the
; reference here for a reason that was never found. From the same generator (seed 502, kernel 5). Block 128x1x1, grid 7x1x1.

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.tid.x() #0

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ctaid.x() #0

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ntid.x() #0

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ctaid.y() #0

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ntid.y() #0

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.tid.y() #0

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.abs.i32(i32, i1 immarg) #1

; Function Attrs: nounwind willreturn memory(none)

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.fma.f32(float, float, float) #1

; Function Attrs: nounwind willreturn memory(none)

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.sqrt.f32(float) #1

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.floor.f32(float) #1

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smin.i32(i32, i32) #1

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.fptosi.sat.i32.f32(float) #1

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.umin.i32(i32, i32) #1

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smax.i32(i32, i32) #1

; Function Attrs: nounwind
define void @k(ptr noalias readonly %0, ptr %shared) #2 {
entry:
  %1 = getelementptr inbounds i8, ptr %0, i64 0
  %2 = getelementptr inbounds i8, ptr %0, i64 8
  %3 = getelementptr inbounds i8, ptr %0, i64 16
  %4 = getelementptr inbounds i8, ptr %0, i64 24
  %5 = getelementptr inbounds i8, ptr %0, i64 32
  %6 = getelementptr inbounds i8, ptr %0, i64 40
  %7 = getelementptr inbounds i8, ptr %0, i64 44
  %8 = getelementptr inbounds i8, ptr %0, i64 48
  %9 = alloca [32 x i8], align 8
  %10 = ptrtoint ptr %9 to i64
  %11 = load i32, ptr %7, align 4, !invariant.load !0
  %12 = load i32, ptr %6, align 4, !invariant.load !0
  %13 = load i64, ptr %1, align 8, !invariant.load !0
  %root = inttoptr i64 %13 to ptr
  %14 = load i64, ptr %2, align 8, !invariant.load !0
  %root29 = inttoptr i64 %14 to ptr
  %15 = load i64, ptr %4, align 8, !invariant.load !0
  %root32 = inttoptr i64 %15 to ptr
  %16 = load i64, ptr %3, align 8, !invariant.load !0
  %root30 = inttoptr i64 %16 to ptr
  %17 = add i64 %10, 0
  %18 = call i32 @gw.ctaid.x()
  %19 = call i32 @gw.ntid.x()
  %20 = call i32 @gw.tid.x()
  %21 = mul i32 %18, %19
  %22 = add i32 %21, %20
  %23 = call i32 @gw.ctaid.y()
  %24 = call i32 @gw.ntid.y()
  %25 = call i32 @gw.tid.y()
  %26 = mul i32 %23, %24
  %27 = add i32 %26, %25
  %28 = mul i32 %27, %12
  %29 = add i32 %28, %22
  %30 = sext i32 %29 to i64
  %31 = mul i64 %30, 4
  %32 = add i64 %13, %31
  %33 = getelementptr i8, ptr %root, i64 %31
  %34 = load i32, ptr %33, align 4
  %35 = add i64 %14, %31
  %36 = getelementptr i8, ptr %root29, i64 %31
  %37 = load float, ptr %36, align 4
  %38 = getelementptr i8, ptr %9, i64 0
  store i32 0, ptr %38, align 4
  %39 = getelementptr i8, ptr %9, i64 0
  %40 = getelementptr i8, ptr %39, i64 4
  store i32 %29, ptr %40, align 4
  %41 = shl i32 %29, 1
  %42 = select i1 true, i32 %41, i32 0
  %43 = getelementptr i8, ptr %9, i64 0
  %44 = getelementptr i8, ptr %43, i64 8
  store i32 %42, ptr %44, align 4
  %45 = mul i32 %29, 3
  %46 = getelementptr i8, ptr %9, i64 0
  %47 = getelementptr i8, ptr %46, i64 12
  store i32 %45, ptr %47, align 4
  %48 = shl i32 %29, 2
  %49 = select i1 true, i32 %48, i32 0
  %50 = getelementptr i8, ptr %9, i64 0
  %51 = getelementptr i8, ptr %50, i64 16
  store i32 %49, ptr %51, align 4
  %52 = mul i32 %29, 5
  %53 = getelementptr i8, ptr %9, i64 0
  %54 = getelementptr i8, ptr %53, i64 20
  store i32 %52, ptr %54, align 4
  %55 = mul i32 %29, 6
  %56 = getelementptr i8, ptr %9, i64 0
  %57 = getelementptr i8, ptr %56, i64 24
  store i32 %55, ptr %57, align 4
  %58 = mul i32 %29, 7
  %59 = getelementptr i8, ptr %9, i64 0
  %60 = getelementptr i8, ptr %59, i64 28
  store i32 %58, ptr %60, align 4
  %61 = sitofp i32 %22 to float
  %62 = and i32 %34, 1
  %63 = icmp eq i32 %62, 1
  %64 = add i32 %29, -28
  %65 = call i32 @llvm.umin.i32(i32 6, i32 31)
  %66 = ashr i32 %29, %65
  %67 = select i1 %63, i32 %64, i32 %66
  %68 = call i32 @llvm.fptosi.sat.i32.f32(float %61)
  %69 = add i32 %34, %68
  %70 = and i32 %69, 7
  %71 = zext i32 %70 to i64
  %72 = mul i64 %71, 4
  %73 = add i64 %17, %72
  %74 = getelementptr i8, ptr %9, i64 0
  %75 = getelementptr i8, ptr %74, i64 %72
  store i32 %67, ptr %75, align 4
  %76 = and i32 %22, 7
  %77 = zext i32 %76 to i64
  %78 = mul i64 %77, 4
  %79 = add i64 %17, %78
  %80 = getelementptr i8, ptr %9, i64 0
  %81 = getelementptr i8, ptr %80, i64 %78
  %82 = load i32, ptr %81, align 4
  %83 = xor i32 %82, %29
  %84 = call i32 @llvm.umin.i32(i32 6, i32 31)
  %85 = ashr i32 %83, %84
  %86 = and i32 %85, %12
  %87 = icmp eq i32 %22, 35
  %88 = xor i32 %11, 34
  %89 = select i1 %87, i32 35, i32 %88
  %90 = icmp ne i32 %86, %89
  br i1 %90, label %L, label %ft

ft:                                               ; preds = %entry
  %91 = sext i32 %49 to i64
  %92 = mul i64 %91, 4
  %93 = add i64 %16, %92
  %94 = getelementptr i8, ptr %root30, i64 %92
  store i32 %83, ptr %94, align 4
  %95 = or i32 %49, 1
  %96 = sext i32 %95 to i64
  br label %L1

L:                                                ; preds = %entry
  %97 = call i32 @llvm.smin.i32(i32 %34, i32 -2)
  %98 = sub i32 0, %97
  %99 = xor i32 %22, %98
  %100 = xor i32 %83, %11
  %101 = add i32 %100, %99
  %102 = trunc i32 %11 to i16
  %103 = and i16 %102, 31
  %104 = add i16 %103, 1
  %105 = icmp eq i16 %104, 0
  %106 = or i1 %105, false
  %107 = select i1 %106, i16 1, i16 %104
  %108 = urem i16 29, %107
  %109 = select i1 %105, i16 29, i16 %108
  %110 = call i16 @llvm.umin.i16(i16 %109, i16 2)
  %111 = zext i16 %110 to i32
  %112 = sub i32 %101, %111
  %113 = sub i32 %83, %112
  %114 = mul i32 %113, %83
  %115 = and i32 %11, 7
  %116 = zext i32 %115 to i64
  %117 = mul i64 %116, 4
  %118 = add i64 %17, %117
  %119 = getelementptr i8, ptr %9, i64 0
  %120 = getelementptr i8, ptr %119, i64 %117
  store i32 %114, ptr %120, align 4
  %121 = add i32 %29, 2
  %122 = and i32 %121, 4095
  %123 = zext i32 %122 to i64
  %124 = mul i64 %123, 4
  %125 = add i64 %13, %124
  %126 = getelementptr i8, ptr %root, i64 %124
  %127 = load i32, ptr %126, align 4
  %128 = and i32 %127, 15
  %129 = add i32 %128, 1
  %130 = icmp eq i32 %129, 0
  %131 = icmp eq i32 %112, -2147483648
  %132 = icmp eq i32 %129, -1
  %133 = and i1 %131, %132
  %134 = or i1 %130, %133
  %135 = select i1 %134, i32 1, i32 %129
  %136 = sdiv i32 %112, %135
  %137 = select i1 %130, i32 -1, i32 %136
  %138 = sub i32 %22, %11
  %139 = call i32 @llvm.smin.i32(i32 %138, i32 %112)
  %140 = icmp sge i32 %137, %139
  br i1 %140, label %L2, label %ft13

ft13:                                             ; preds = %L
  %141 = shl i32 %22, 7
  %142 = select i1 true, i32 %141, i32 0
  %143 = call i32 @llvm.umin.i32(i32 9, i32 31)
  %144 = ashr i32 %22, %143
  %145 = call i32 @llvm.smax.i32(i32 %142, i32 %144)
  %146 = icmp sle i32 %145, %29
  br i1 %146, label %L3, label %ft14

ft14:                                             ; preds = %ft13
  %147 = sext i32 %49 to i64
  %148 = mul i64 %147, 4
  %149 = add i64 %16, %148
  %150 = getelementptr i8, ptr %root30, i64 %148
  store i32 %83, ptr %150, align 4
  %151 = or i32 %49, 1
  %152 = sext i32 %151 to i64
  br label %L1

L2:                                               ; preds = %L
  %153 = load float, ptr %8, align 4, !invariant.load !0
  %154 = and i32 %22, %11
  %155 = add i32 %97, 8
  %156 = call i32 @llvm.smin.i32(i32 %154, i32 %155)
  %157 = and i32 %156, 7
  %158 = zext i32 %157 to i64
  %159 = mul i64 %158, 4
  %160 = add i64 %17, %159
  %161 = getelementptr i8, ptr %9, i64 0
  %162 = getelementptr i8, ptr %161, i64 %159
  %163 = load i32, ptr %162, align 4
  %164 = xor i32 %163, %98
  %165 = fadd float %153, -1.500000e+00
  %166 = fneg float %37
  %167 = call float @llvm.fma.f32(float %166, float %153, float %165)
  %168 = fcmp ult float %167, 0.000000e+00
  br i1 %168, label %L4, label %ft15

ft15:                                             ; preds = %L2
  br label %L5

L4:                                               ; preds = %L2
  %169 = load i64, ptr %5, align 8, !invariant.load !0
  %root31 = inttoptr i64 %169 to ptr
  %170 = and i32 %29, 4095
  %171 = zext i32 %170 to i64
  %172 = mul i64 %171, 4
  %173 = add i64 %13, %172
  %174 = getelementptr i8, ptr %root, i64 %172
  %175 = load i32, ptr %174, align 4
  %176 = sub i32 %12, %175
  %177 = and i32 %176, 255
  %178 = zext i32 %177 to i64
  %179 = mul i64 %178, 4
  %180 = add i64 %169, %179
  %181 = getelementptr i8, ptr %root31, i64 %179
  %182 = atomicrmw or ptr %181, i32 0 syncscope("gw.device") monotonic, align 4
  br label %L6

L5:                                               ; preds = %ft15
  %183 = and i32 %83, 3
  %184 = icmp eq i32 %183, 1
  br i1 %184, label %L6, label %ft16

ft16:                                             ; preds = %L5
  %185 = icmp ne i32 %183, 0
  br i1 %185, label %L7, label %ft17

ft17:                                             ; preds = %ft16
  %186 = and i32 %29, 4095
  %187 = zext i32 %186 to i64
  %188 = mul i64 %187, 4
  %189 = add i64 %13, %188
  %190 = getelementptr i8, ptr %root, i64 %188
  %191 = load i32, ptr %190, align 4
  %192 = lshr i32 %191, 8
  %193 = select i1 true, i32 %192, i32 0
  br label %L6

L7:                                               ; preds = %ft16
  %194 = call i32 @llvm.umin.i32(i32 17, i32 31)
  %195 = ashr i32 %22, %194
  %196 = lshr i32 %195, 2
  %197 = select i1 true, i32 %196, i32 0
  br label %L6

L6:                                               ; preds = %L7, %ft17, %L5, %L4
  %.027 = phi i32 [ %112, %L4 ], [ %112, %L5 ], [ %197, %L7 ], [ %193, %ft17 ]
  %198 = fdiv float %37, %153
  %199 = fadd float %198, %61
  %200 = fdiv float %199, %37
  %201 = sub i32 %12, %164
  %202 = icmp sle i32 %201, %22
  br i1 %202, label %L8, label %ft18

ft18:                                             ; preds = %L6
  %less.203 = fcmp ogt float %153, -5.000000e+00
  %203 = select i1 %less.203, float %153, float -5.000000e+00
  %204 = fmul float %200, 5.000000e-01
  %205 = fcmp ule float %203, %204
  br i1 %205, label %L9, label %ft19

ft19:                                             ; preds = %ft18
  br label %L8

L8:                                               ; preds = %ft19, %L6
  %206 = call i32 @llvm.smin.i32(i32 %83, i32 %11)
  %207 = icmp slt i32 %206, 25
  br i1 %207, label %L10, label %ft20

ft20:                                             ; preds = %L8
  %208 = icmp slt i32 %164, %11
  %209 = icmp ne i32 %12, %11
  %210 = or i1 %209, %208
  br i1 %210, label %L11, label %ft21

ft21:                                             ; preds = %ft20
  br label %L10

L10:                                              ; preds = %ft21, %L8
  %211 = call i32 @llvm.umin.i32(i32 6, i32 31)
  %212 = ashr i32 %12, %211
  %213 = sub i32 %164, %212
  %214 = or i32 %.027, %213
  %215 = call float @llvm.fma.f32(float %153, float 5.000000e-01, float %200)
  %216 = fneg float %215
  br label %L3

L9:                                               ; preds = %ft18
  %217 = call i32 @llvm.abs.i32(i32 %11, i1 false)
  %218 = sub i32 %.027, %217
  br label %L3

L11:                                              ; preds = %ft20
  %219 = fsub float %153, %200
  %220 = fcmp ule float %219, 0x3FBC71C720000000
  br i1 %220, label %L12, label %ft22

ft22:                                             ; preds = %L11
  %221 = call float @llvm.sqrt.f32(float %37)
  br label %L3

L12:                                              ; preds = %L11
  %less.222 = fcmp olt float %153, %200
  %222 = select i1 %less.222, float %153, float %200
  %223 = call float @llvm.floor.f32(float %222)
  br label %L3

L3:                                               ; preds = %L12, %ft22, %L9, %L10, %ft13
  %.128 = phi i32 [ %214, %L10 ], [ %.027, %L12 ], [ %.027, %ft22 ], [ %22, %L9 ], [ %112, %ft13 ]
  %.026 = phi i32 [ %164, %L10 ], [ %164, %L12 ], [ %164, %ft22 ], [ %218, %L9 ], [ %29, %ft13 ]
  %.025 = phi i32 [ %214, %L10 ], [ 29, %L12 ], [ 29, %ft22 ], [ %83, %L9 ], [ %83, %ft13 ]
  %.024 = phi float [ %37, %L10 ], [ %223, %L12 ], [ %221, %ft22 ], [ %37, %L9 ], [ %37, %ft13 ]
  %.023 = phi float [ %216, %L10 ], [ %200, %L12 ], [ %200, %ft22 ], [ %200, %L9 ], [ %61, %ft13 ]
  %224 = sext i32 %49 to i64
  %225 = mul i64 %224, 4
  %226 = add i64 %16, %225
  %227 = getelementptr i8, ptr %root30, i64 %225
  store i32 %.025, ptr %227, align 4
  %228 = getelementptr i8, ptr %root30, i64 %225
  %229 = getelementptr i8, ptr %228, i64 4
  store i32 %.026, ptr %229, align 4
  %230 = or i32 %49, 2
  %231 = sext i32 %230 to i64
  %232 = getelementptr i8, ptr %root30, i64 %225
  %233 = getelementptr i8, ptr %232, i64 8
  store i32 %.128, ptr %233, align 4
  %234 = add i64 %15, %225
  %235 = getelementptr i8, ptr %root32, i64 %225
  store float %.024, ptr %235, align 4
  %236 = getelementptr i8, ptr %root32, i64 %225
  %237 = getelementptr i8, ptr %236, i64 4
  store float %.023, ptr %237, align 4
  br label %L1

L1:                                               ; preds = %L3, %ft14, %ft
  %.1 = phi float [ 5.000000e-01, %L3 ], [ %37, %ft14 ], [ %37, %ft ]
  %.0 = phi i64 [ %231, %L3 ], [ %152, %ft14 ], [ %96, %ft ]
  %238 = shl i64 %.0, 2
  %239 = select i1 true, i64 %238, i64 0
  %240 = add i64 %15, %239
  %241 = getelementptr i8, ptr %root32, i64 %239
  store float %.1, ptr %241, align 4
  ret void
}

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i16 @llvm.umin.i16(i16, i16) #1

attributes #0 = { nounwind willreturn memory(none) }
attributes #1 = { nocallback nofree nosync nounwind speculatable willreturn memory(none) }
attributes #2 = { nounwind }

!0 = !{}
