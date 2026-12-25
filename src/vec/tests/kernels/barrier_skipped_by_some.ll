; A loop in which some threads skip both barriers of an iteration and meet the others at the first one an iteration later. The prototype held them at the end of
; the iteration and paired the wrong barriers. Found by the random kernel generator of the CUDA prototype (batch r3, kernel 25). Block 7x5x2, grid 7x1x1.
; The threads clear their slot of shared memory first, because some never write it and others read it.
; The original has two more barriers in the second loop, where threads can wait at different places at the same time; kernel_ir.h excludes that.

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

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.tid.z() #0

; Function Attrs: nounwind willreturn memory(none)
declare i32 @gw.ntid.z() #0

; Function Attrs: convergent nounwind
declare void @gw.barrier(ptr) #1

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smax.i32(i32, i32) #2

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.fptosi.sat.i32.f32(float) #2

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.abs.i32(i32, i1 immarg) #2

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.floor.f32(float) #2

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.smin.i32(i32, i32) #2

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare i32 @llvm.umin.i32(i32, i32) #2

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.fma.f32(float, float, float) #2

; Function Attrs: nocallback nofree nosync nounwind speculatable willreturn memory(none)
declare float @llvm.sqrt.f32(float) #2

; Function Attrs: nounwind willreturn memory(none)

; Function Attrs: nounwind
define void @k(ptr noalias readonly %0, ptr %shared) #3 {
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
  %11 = load float, ptr %8, align 4, !invariant.load !0
  %12 = load i32, ptr %7, align 4, !invariant.load !0
  %13 = load i32, ptr %6, align 4, !invariant.load !0
  %14 = load i64, ptr %1, align 8, !invariant.load !0
  %root108 = inttoptr i64 %14 to ptr
  %15 = load i64, ptr %2, align 8, !invariant.load !0
  %root = inttoptr i64 %15 to ptr
  %16 = add i64 %10, 0
  %17 = call i32 @gw.tid.x()
  %18 = call i32 @gw.ctaid.x()
  %19 = call i32 @gw.ntid.x()
  %20 = call i32 @gw.ctaid.y()
  %21 = call i32 @gw.ntid.y()
  %22 = call i32 @gw.tid.y()
  %23 = call i32 @gw.tid.z()
  %24 = call i32 @gw.ntid.z()
  %25 = mul i32 %19, %21
  %26 = mul i32 %25, %24
  %27 = mul i32 %23, %21
  %28 = add i32 %27, %22
  %29 = mul i32 %28, %19
  %30 = add i32 %29, %17
  %31 = mul i32 %20, 7
  %32 = add i32 %31, %18
  %33 = mul i32 %32, %26
  %34 = add i32 %33, %30
  %35 = sext i32 %34 to i64
  %36 = sext i32 %34 to i64
  %37 = mul i64 %36, 4
  %38 = add i64 %15, %37
  %39 = getelementptr i8, ptr %root, i64 %37
  %40 = load float, ptr %39, align 4
  %41 = getelementptr i8, ptr %9, i64 0
  store i32 0, ptr %41, align 4
  %own = sext i32 %30 to i64
  %own.bytes = mul i64 %own, 4
  %own.at = add i64 24576, %own.bytes
  %own.slot = getelementptr i8, ptr %shared, i64 %own.at
  store i32 0, ptr %own.slot, align 4
  %42 = mul i32 %18, %19
  %43 = add i32 %42, %17
  %44 = mul i32 %20, %21
  %45 = add i32 %44, %22
  %46 = mul i32 %17, 3
  %47 = add i32 %46, %45
  %48 = sitofp i32 %43 to float
  %49 = trunc i32 %47 to i16
  %50 = zext i16 %49 to i32
  %51 = mul i32 %50, 43691
  %52 = lshr i32 %51, 16
  %53 = trunc i32 %52 to i16
  %54 = lshr i16 %53, 1
  %55 = select i1 true, i16 %54, i16 0
  %56 = zext i16 %55 to i32
  %57 = call i32 @llvm.abs.i32(i32 %13, i1 false)
  %58 = or i32 %57, %56
  %59 = sub i32 %47, %17
  %60 = sext i32 %59 to i64
  %61 = mul i64 %60, 1717986919
  %62 = lshr i64 %61, 32
  %63 = trunc i64 %62 to i32
  %64 = lshr i32 %63, 31
  %65 = select i1 true, i32 %64, i32 0
  %66 = call i32 @llvm.umin.i32(i32 1, i32 31)
  %67 = ashr i32 %63, %66
  %68 = add i32 %67, %65
  %69 = icmp ne i32 %68, %34
  br i1 %69, label %L, label %ft

ft:                                               ; preds = %entry
  %70 = call i32 @llvm.smin.i32(i32 %12, i32 1)
  %71 = lshr i32 %34, 7
  %72 = select i1 true, i32 %71, i32 0
  %73 = add i32 %70, %72
  %74 = and i32 %73, 15
  %75 = icmp eq i32 %74, 0
  %76 = call float @llvm.sqrt.f32(float %11)
  br i1 %75, label %L, label %ft31

ft31:                                             ; preds = %ft
  %77 = and i32 %34, 3
  %78 = fneg float %40
  %79 = and i32 %73, 3
  %80 = icmp eq i32 %79, 0
  %81 = call float @llvm.sqrt.f32(float %78)
  br i1 %80, label %L1, label %ft32

ft32:                                             ; preds = %ft31
  br label %L2

L3:                                               ; preds = %L2
  %82 = fdiv float %76, %81
  br label %L4

L4:                                               ; preds = %L5, %ft36, %ft34, %L3
  %.090 = phi i32 [ %.191, %L3 ], [ %.191, %ft34 ], [ %.191, %L5 ], [ %92, %ft36 ]
  %.068 = phi float [ %82, %L3 ], [ %.169, %ft34 ], [ %40, %L5 ], [ %.169, %ft36 ]
  %83 = add i32 %.0107, -1
  %84 = add i32 %.0105, -1
  %85 = icmp ne i32 %83, 0
  br i1 %85, label %L2, label %ft33

ft33:                                             ; preds = %L4
  br label %L1

L2:                                               ; preds = %L4, %ft32
  %.0107 = phi i32 [ %79, %ft32 ], [ %83, %L4 ]
  %.0105 = phi i32 [ %74, %ft32 ], [ %84, %L4 ]
  %.191 = phi i32 [ %58, %ft32 ], [ %.090, %L4 ]
  %.169 = phi float [ 5.000000e-01, %ft32 ], [ %.068, %L4 ]
  %86 = and i32 %77, %.191
  %87 = icmp eq i32 %86, 0
  br i1 %87, label %L3, label %ft34

ft34:                                             ; preds = %L2
  %88 = icmp eq i32 %86, 1
  br i1 %88, label %L4, label %ft35

ft35:                                             ; preds = %ft34
  %89 = icmp ne i32 %86, 2
  br i1 %89, label %L5, label %ft36

ft36:                                             ; preds = %ft35
  %90 = call i32 @llvm.fptosi.sat.i32.f32(float %.169)
  %91 = xor i32 %90, %12
  %92 = call i32 @llvm.abs.i32(i32 %91, i1 false)
  br label %L4

L5:                                               ; preds = %ft35
  br label %L4

L1:                                               ; preds = %ft33, %ft31
  %.1106 = phi i32 [ %74, %ft31 ], [ %84, %ft33 ]
  %.292 = phi i32 [ %58, %ft31 ], [ %.090, %ft33 ]
  %.270 = phi float [ 5.000000e-01, %ft31 ], [ %.068, %ft33 ]
  %93 = icmp ult i32 %74, 4
  br i1 %93, label %L, label %ft37

ft37:                                             ; preds = %L1
  br label %L6

L:                                                ; preds = %ft53, %L1, %ft, %entry
  %.393 = phi i32 [ %58, %entry ], [ %58, %ft ], [ %.292, %L1 ], [ %.11101, %ft53 ]
  %.371 = phi float [ 5.000000e-01, %entry ], [ 5.000000e-01, %ft ], [ %.270, %L1 ], [ %.9, %ft53 ]
  %.067 = phi float [ %48, %entry ], [ %76, %ft ], [ %76, %L1 ], [ %76, %ft53 ]
  %94 = load i64, ptr %4, align 8, !invariant.load !0
  %root111 = inttoptr i64 %94 to ptr
  %95 = load i64, ptr %3, align 8, !invariant.load !0
  %root110 = inttoptr i64 %95 to ptr
  %96 = mul i32 %12, 3
  %97 = add i32 %96, %34
  %98 = and i32 %97, 2047
  %99 = zext i32 %98 to i64
  %100 = mul i64 %99, 4
  %101 = add i64 %14, %100
  %102 = getelementptr i8, ptr %root108, i64 %100
  %103 = load i32, ptr %102, align 4
  %104 = icmp slt i32 %12, 1
  %105 = shl i64 %35, 2
  %106 = select i1 true, i64 %105, i64 0
  %107 = sext i32 %30 to i64
  %108 = mul i64 %107, 4
  br i1 %104, label %L7, label %ft38

ft38:                                             ; preds = %L
  %109 = add i64 %14, %106
  %110 = and i32 %103, 2
  %111 = call i32 @llvm.abs.i32(i32 %103, i1 false)
  %112 = xor i32 %111, %103
  %113 = add i32 %12, 13
  %114 = add i32 %103, %17
  %115 = mul i32 %114, %113
  %116 = add i64 24576, %108
  %117 = add i32 %30, %13
  %118 = xor i32 %114, %12
  %119 = lshr i32 %118, 31
  %120 = select i1 true, i32 %119, i32 0
  %121 = add i32 %118, %120
  %122 = call i32 @llvm.umin.i32(i32 1, i32 31)
  %123 = ashr i32 %121, %122
  %124 = icmp sgt i32 %13, %12
  %125 = icmp eq i32 %110, 0
  %126 = icmp eq i32 %26, 0
  %127 = icmp eq i32 %117, -2147483648
  %128 = icmp eq i32 %26, -1
  %129 = and i1 %127, %128
  %130 = or i1 %126, %129
  %131 = select i1 %130, i32 1, i32 %26
  %132 = srem i32 %117, %131
  %133 = select i1 %126, i32 %117, i32 %132
  %134 = sext i32 %133 to i64
  %135 = mul i64 %134, 4
  %136 = add i64 24576, %135
  br label %L8

L9:                                               ; preds = %ft40, %L8
  %.494 = phi i32 [ %.595, %L8 ], [ %169, %ft40 ]
  %137 = add i32 %.089, -1
  %138 = icmp eq i32 %137, 0
  br i1 %138, label %L7, label %ft39

ft39:                                             ; preds = %L9
  br label %L8

L8:                                               ; preds = %ft39, %ft38
  %.595 = phi i32 [ %.393, %ft38 ], [ %.494, %ft39 ]
  %.089 = phi i32 [ %12, %ft38 ], [ %137, %ft39 ]
  %.077 = phi i32 [ %34, %ft38 ], [ %150, %ft39 ]
  %139 = getelementptr i8, ptr %root108, i64 %106
  %140 = getelementptr i8, ptr %139, i64 36
  %141 = load i32, ptr %140, align 4
  %142 = and i32 %.077, 7
  %143 = zext i32 %142 to i64
  %144 = mul i64 %143, 4
  %145 = add i64 %16, %144
  %146 = getelementptr i8, ptr %9, i64 0
  %147 = getelementptr i8, ptr %146, i64 %144
  store i32 %141, ptr %147, align 4
  %148 = getelementptr i8, ptr %9, i64 0
  %149 = load i32, ptr %148, align 4
  %150 = xor i32 %149, %.077
  %151 = select i1 %124, i32 %103, i32 %150
  %152 = select i1 %125, i32 %.595, i32 %151
  %153 = icmp sle i32 %152, %112
  br i1 %153, label %L9, label %ft40

ft40:                                             ; preds = %L8
  %154 = add i64 %116, 0
  %155 = trunc i64 %154 to i32
  %156 = zext i32 %155 to i64
  %157 = getelementptr i8, ptr %shared, i64 %156
  store i32 %115, ptr %157, align 4
  call void @gw.barrier(ptr %shared)
  %158 = add i64 %136, 0
  %159 = trunc i64 %158 to i32
  %160 = zext i32 %159 to i64
  %161 = getelementptr i8, ptr %shared, i64 %160
  %162 = load i32, ptr %161, align 4
  %163 = add i32 %162, %.595
  call void @gw.barrier(ptr %shared)
  %164 = call i32 @llvm.umin.i32(i32 4, i32 31)
  %165 = ashr i32 %150, %164
  %166 = and i32 %163, %150
  %167 = or i32 %166, %165
  %168 = icmp sgt i32 %167, 11
  %169 = select i1 %168, i32 %163, i32 %123
  br label %L9

L7:                                               ; preds = %L9, %L
  %.696 = phi i32 [ %.393, %L ], [ %.494, %L9 ]
  %.178 = phi i32 [ %34, %L ], [ %150, %L9 ]
  %170 = call float @llvm.fma.f32(float %11, float %40, float %.371)
  %171 = fdiv float %.067, %11
  %172 = fadd float %171, %170
  %173 = fdiv float %172, %11
  br i1 %104, label %L10, label %ft41

ft41:                                             ; preds = %L7
  %174 = load i64, ptr %5, align 8, !invariant.load !0
  %root109 = inttoptr i64 %174 to ptr
  %175 = and i32 %13, 7
  %176 = fadd float %.067, -3.750000e+00
  %177 = call float @llvm.floor.f32(float %176)
  %178 = add i64 %14, %106
  %179 = shl i32 %12, 1
  %180 = select i1 true, i32 %179, i32 0
  %181 = add i32 %180, %13
  %182 = lshr i32 %12, 4
  %183 = select i1 true, i32 %182, i32 0
  %184 = xor i32 %181, %183
  %185 = shl i32 %12, 2
  %186 = select i1 true, i32 %185, i32 0
  %187 = and i32 %17, 2
  %188 = call i32 @llvm.umin.i32(i32 31, i32 31)
  %189 = ashr i32 %17, %188
  %190 = lshr i32 %189, 29
  %191 = select i1 true, i32 %190, i32 0
  %192 = add i32 %17, %191
  %193 = call i32 @llvm.umin.i32(i32 3, i32 31)
  %194 = ashr i32 %192, %193
  %195 = lshr i32 %194, 17
  %196 = select i1 true, i32 %195, i32 0
  %197 = add i64 24576, %108
  %198 = shl i32 %30, 1
  %199 = select i1 true, i32 %198, i32 0
  %200 = and i32 %12, 31
  %201 = add i32 %200, 1
  %202 = icmp eq i32 %175, 0
  %203 = fcmp ogt float %.067, %11
  %204 = icmp eq i32 %26, 0
  %205 = icmp eq i32 %199, -2147483648
  %206 = icmp eq i32 %26, -1
  %207 = and i1 %205, %206
  %208 = or i1 %204, %207
  %209 = select i1 %208, i32 1, i32 %26
  %210 = srem i32 %199, %209
  %211 = select i1 %204, i32 %199, i32 %210
  %212 = sext i32 %211 to i64
  %213 = mul i64 %212, 4
  %214 = add i64 24576, %213
  %215 = icmp eq i32 %187, 0
  br label %L11

L11:                                              ; preds = %ft52, %ft41
  %.797 = phi i32 [ %.696, %ft41 ], [ %337, %ft52 ]
  %.088 = phi i32 [ 0, %ft41 ], [ %352, %ft52 ]
  %.279 = phi i32 [ %.178, %ft41 ], [ %.582, %ft52 ]
  %.074 = phi i32 [ %103, %ft41 ], [ 29, %ft52 ]
  %.472 = phi float [ %.371, %ft41 ], [ %.8, %ft52 ]
  %.066 = phi float [ %173, %ft41 ], [ %.4, %ft52 ]
  br i1 %202, label %L12, label %ft42

ft42:                                             ; preds = %L11
  %216 = call float @llvm.sqrt.f32(float 5.000000e-01)
  %217 = call float @llvm.floor.f32(float %216)
  %218 = sub i32 %.088, %34
  %219 = call i32 @llvm.smax.i32(i32 %218, i32 %17)
  %220 = and i32 %219, 255
  %221 = zext i32 %220 to i64
  %222 = mul i64 %221, 4
  %223 = add i64 %174, %222
  %224 = lshr i32 %.088, 14
  %225 = select i1 true, i32 %224, i32 0
  %226 = call i32 @llvm.umin.i32(i32 23, i32 32)
  %227 = add i32 4, %226
  %228 = call i32 @llvm.umin.i32(i32 %227, i32 32)
  %229 = call i32 @llvm.umin.i32(i32 4, i32 31)
  %230 = ashr i32 %.088, %229
  %231 = sub i32 32, %226
  %232 = icmp ult i32 %231, 32
  %233 = shl i32 %230, %231
  %234 = select i1 %232, i32 %233, i32 0
  %235 = call i32 @llvm.umin.i32(i32 %231, i32 31)
  %236 = ashr i32 %234, %235
  %237 = select i1 false, i32 0, i32 %236
  %238 = call i32 @llvm.abs.i32(i32 %237, i1 false)
  %239 = fcmp uge float %177, %217
  br label %L13

L13:                                              ; preds = %L16, %ft42
  %.898 = phi i32 [ %.797, %ft42 ], [ %.999, %L16 ]
  %.087 = phi i32 [ %.279, %ft42 ], [ %.481, %L16 ]
  %.086 = phi i32 [ 0, %ft42 ], [ %291, %L16 ]
  %.084 = phi i32 [ %.074, %ft42 ], [ %.185, %L16 ]
  %.573 = phi float [ %.472, %ft42 ], [ %.7, %L16 ]
  %.1 = phi float [ %.066, %ft42 ], [ %.3, %L16 ]
  %.0 = phi i64 [ %14, %ft42 ], [ %292, %L16 ]
  br i1 %239, label %L14, label %ft43

ft43:                                             ; preds = %L13
  %240 = add i32 %.898, %186
  %241 = and i32 %240, 2047
  %242 = zext i32 %241 to i64
  %243 = mul i64 %242, 4
  %244 = add i64 %14, %243
  %245 = getelementptr i8, ptr %root108, i64 %243
  %246 = getelementptr i8, ptr %245, i64 1
  %247 = load i8, ptr %246, align 1
  %248 = zext i8 %247 to i16
  %249 = and i16 %248, 4
  %250 = icmp eq i16 %249, 0
  %251 = fmul float %.573, 2.750000e+00
  %252 = call float @llvm.floor.f32(float %251)
  %less.253 = fcmp olt float %.067, %.573
  %253 = select i1 %less.253, float %.067, float %.573
  %254 = fadd float %253, %252
  %255 = select i1 %250, float %.1, float %254
  %256 = getelementptr i8, ptr %root, i64 %37
  %257 = getelementptr i8, ptr %256, i64 32
  %258 = load float, ptr %257, align 4
  %259 = fadd float %.573, %255
  %260 = fmul float %258, %259
  %261 = call i32 @llvm.fptosi.sat.i32.f32(float %260)
  br label %L15

L14:                                              ; preds = %L13
  %262 = and i32 %.087, %17
  %263 = call i32 @llvm.umin.i32(i32 3, i32 32)
  %264 = lshr i32 %262, 9
  %265 = select i1 true, i32 %264, i32 0
  %266 = icmp ult i32 %263, 32
  %267 = shl i32 -1, %263
  %268 = select i1 %266, i32 %267, i32 0
  %269 = xor i32 %268, -1
  %270 = and i32 %265, %269
  %271 = getelementptr i8, ptr %root109, i64 %222
  %272 = atomicrmw add ptr %271, i32 %270 syncscope("gw.device") monotonic, align 4
  %273 = icmp sgt i32 %.086, %17
  br i1 %273, label %L15, label %ft44

ft44:                                             ; preds = %L14
  %274 = getelementptr i8, ptr %root108, i64 %106
  %275 = getelementptr i8, ptr %274, i64 8
  %276 = load i32, ptr %275, align 4
  %277 = icmp sle i32 %276, %12
  br i1 %277, label %L15, label %ft45

ft45:                                             ; preds = %ft44
  %278 = or i32 %.087, %225
  %279 = icmp sge i32 %34, %278
  br i1 %279, label %L16, label %ft46

ft46:                                             ; preds = %ft45
  %280 = inttoptr i64 %.0 to ptr
  %281 = load i32, ptr %280, align 4
  %282 = and i32 %281, 15
  %283 = icmp eq i32 %282, 0
  br i1 %283, label %L15, label %ft47

ft47:                                             ; preds = %ft46
  %284 = call i32 @llvm.smin.i32(i32 %34, i32 %.086)
  %285 = lshr i32 %284, 12
  %286 = select i1 true, i32 %285, i32 0
  %287 = sub i32 %286, %282
  %288 = add i32 %287, 1
  br label %L15

L15:                                              ; preds = %ft47, %ft46, %ft44, %L14, %ft43
  %.380 = phi i32 [ %184, %L14 ], [ %184, %ft44 ], [ %.087, %ft46 ], [ %288, %ft47 ], [ %261, %ft43 ]
  %.6 = phi float [ %.573, %L14 ], [ %.573, %ft44 ], [ %.1, %ft46 ], [ %.1, %ft47 ], [ %.573, %ft43 ]
  %.2 = phi float [ %.1, %L14 ], [ %.1, %ft44 ], [ %.1, %ft46 ], [ %.1, %ft47 ], [ %255, %ft43 ]
  %289 = icmp ugt i32 %.086, %238
  %290 = or i1 %215, %289
  br i1 %290, label %L12, label %ft48

ft48:                                             ; preds = %L15
  br label %L16

L16:                                              ; preds = %ft48, %ft45
  %.999 = phi i32 [ %238, %ft48 ], [ %.898, %ft45 ]
  %.185 = phi i32 [ %13, %ft48 ], [ %.084, %ft45 ]
  %.481 = phi i32 [ %.380, %ft48 ], [ %.087, %ft45 ]
  %.7 = phi float [ %.6, %ft48 ], [ %.573, %ft45 ]
  %.3 = phi float [ %.2, %ft48 ], [ %.1, %ft45 ]
  %291 = add i32 %.086, 1
  %292 = add i64 %.0, 4
  %293 = icmp ne i32 %175, %291
  br i1 %293, label %L13, label %ft49

ft49:                                             ; preds = %L16
  br label %L12

L12:                                              ; preds = %ft49, %L15, %L11
  %.582 = phi i32 [ %.279, %L11 ], [ %.380, %L15 ], [ %.481, %ft49 ]
  %.175 = phi i32 [ %.074, %L11 ], [ %12, %L15 ], [ %.185, %ft49 ]
  %.8 = phi float [ %.472, %L11 ], [ %.6, %L15 ], [ %.7, %ft49 ]
  %.4 = phi float [ %.066, %L11 ], [ %.2, %L15 ], [ %.3, %ft49 ]
  %294 = lshr i32 %.088, 4
  %295 = select i1 true, i32 %294, i32 0
  %296 = and i32 %.582, 31
  %297 = add i32 %296, 1
  %298 = icmp eq i32 %297, 0
  %299 = or i1 %298, false
  %300 = select i1 %299, i32 1, i32 %297
  %301 = udiv i32 %12, %300
  %302 = select i1 %298, i32 -1, i32 %301
  %303 = and i32 %302, 2
  %304 = icmp eq i32 %303, 0
  %305 = select i1 %304, i32 %13, i32 %.175
  %306 = and i32 %305, 31
  %307 = add i32 %306, 1
  %308 = icmp eq i32 %307, 0
  %309 = or i1 %308, false
  %310 = select i1 %309, i32 1, i32 %307
  %311 = udiv i32 %295, %310
  %312 = select i1 %308, i32 -1, i32 %311
  %313 = and i32 %312, %13
  %314 = call i32 @llvm.umin.i32(i32 12, i32 32)
  %315 = lshr i32 %313, 4
  %316 = select i1 true, i32 %315, i32 0
  %317 = icmp ult i32 %314, 32
  %318 = shl i32 -1, %314
  %319 = select i1 %317, i32 %318, i32 0
  %320 = xor i32 %319, -1
  %321 = and i32 %316, %320
  %322 = zext i32 %321 to i64
  %323 = mul i64 %322, 4
  %324 = add i64 %15, %323
  %325 = getelementptr i8, ptr %root, i64 %323
  %326 = load float, ptr %325, align 4
  %327 = call i32 @llvm.fptosi.sat.i32.f32(float %326)
  %328 = add i64 %197, 0
  %329 = trunc i64 %328 to i32
  %330 = zext i32 %329 to i64
  %331 = getelementptr i8, ptr %shared, i64 %330
  %332 = add i64 %214, 0
  %333 = trunc i64 %332 to i32
  %334 = zext i32 %333 to i64
  %335 = getelementptr i8, ptr %shared, i64 %334
  %336 = add i32 0, 0
  %337 = add i32 %336, %327
  %338 = fcmp olt float %.8, -2.750000e+00
  %339 = and i1 %338, %203
  br i1 %339, label %L10, label %ft50

ft50:                                             ; preds = %L12
  %340 = zext i32 %.088 to i64
  %341 = mul i64 %340, 2863311531
  %342 = lshr i64 %341, 32
  %343 = trunc i64 %342 to i32
  %344 = lshr i32 %343, 1
  %345 = select i1 true, i32 %344, i32 0
  %346 = icmp eq i32 %201, 0
  %347 = or i1 %346, false
  %348 = select i1 %347, i32 1, i32 %201
  %349 = urem i32 %.088, %348
  %350 = select i1 %346, i32 %.088, i32 %349
  %351 = icmp ule i32 %345, %350
  br i1 %351, label %L17, label %ft51

ft51:                                             ; preds = %ft50
  br label %L10

L17:                                              ; preds = %ft50
  %352 = add i32 %.088, 1
  %353 = icmp eq i32 %352, %12
  br i1 %353, label %L10, label %ft52

ft52:                                             ; preds = %L17
  br label %L11

L10:                                              ; preds = %L17, %ft51, %L12, %L7
  %.10100 = phi i32 [ %.696, %L7 ], [ %337, %L12 ], [ %337, %L17 ], [ %337, %ft51 ]
  %.683 = phi i32 [ %.178, %L7 ], [ %.582, %L12 ], [ %.582, %L17 ], [ %.582, %ft51 ]
  %.276 = phi i32 [ %103, %L7 ], [ %.175, %L12 ], [ 29, %L17 ], [ %.175, %ft51 ]
  %.5 = phi float [ %173, %L7 ], [ %.4, %L12 ], [ %.4, %L17 ], [ %.4, %ft51 ]
  %354 = shl i32 %34, 2
  %355 = select i1 true, i32 %354, i32 0
  %356 = sext i32 %355 to i64
  %357 = mul i64 %356, 4
  %358 = add i64 %95, %357
  %359 = getelementptr i8, ptr %root110, i64 %357
  store i32 %.683, ptr %359, align 4
  %360 = getelementptr i8, ptr %root110, i64 %357
  %361 = getelementptr i8, ptr %360, i64 4
  store i32 %.10100, ptr %361, align 4
  %362 = getelementptr i8, ptr %root110, i64 %357
  %363 = getelementptr i8, ptr %362, i64 8
  store i32 %.276, ptr %363, align 4
  %364 = add i64 %94, %357
  %365 = getelementptr i8, ptr %root111, i64 %357
  store float %.5, ptr %365, align 4
  %366 = getelementptr i8, ptr %root111, i64 %357
  %367 = getelementptr i8, ptr %366, i64 4
  store float %.067, ptr %367, align 4
  %368 = getelementptr i8, ptr %root111, i64 %357
  %369 = getelementptr i8, ptr %368, i64 8
  store float %.067, ptr %369, align 4
  ret void

L6:                                               ; preds = %ft37
  %370 = add i32 %.1106, -1
  br label %L18

L19:                                              ; preds = %L28
  %371 = fdiv float %76, %81
  br label %L20

L20:                                              ; preds = %L30, %ft65, %ft63, %L19
  %.11101 = phi i32 [ %.15, %L19 ], [ %.15, %ft63 ], [ %.15, %L30 ], [ %404, %ft65 ]
  %.9 = phi float [ %371, %L19 ], [ %.13, %ft63 ], [ %40, %L30 ], [ %.13, %ft65 ]
  %372 = add i32 %.0104, -4
  %373 = icmp ult i32 %372, -2
  br i1 %373, label %L18, label %ft53

ft53:                                             ; preds = %L20
  br label %L

L18:                                              ; preds = %L20, %L6
  %.0104 = phi i32 [ %370, %L6 ], [ %372, %L20 ]
  %.12102 = phi i32 [ %.292, %L6 ], [ %.11101, %L20 ]
  %.10 = phi float [ %.270, %L6 ], [ %.9, %L20 ]
  %374 = and i32 %77, %.12102
  %375 = icmp eq i32 %374, 2
  br i1 %375, label %L21, label %ft54

ft54:                                             ; preds = %L18
  %376 = icmp eq i32 %374, 1
  br i1 %376, label %L22, label %ft55

ft55:                                             ; preds = %ft54
  %377 = icmp ne i32 %374, 0
  br i1 %377, label %L23, label %ft56

ft56:                                             ; preds = %ft55
  %378 = fdiv float %76, %81
  br label %L22

L21:                                              ; preds = %L18
  %379 = call i32 @llvm.fptosi.sat.i32.f32(float %.10)
  %380 = xor i32 %379, %12
  %381 = call i32 @llvm.abs.i32(i32 %380, i1 false)
  br label %L22

L23:                                              ; preds = %ft55
  br label %L22

L22:                                              ; preds = %L23, %L21, %ft56, %ft54
  %.13103 = phi i32 [ %381, %L21 ], [ %.12102, %ft54 ], [ %.12102, %L23 ], [ %.12102, %ft56 ]
  %.11 = phi float [ %.10, %L21 ], [ %.10, %ft54 ], [ %40, %L23 ], [ %378, %ft56 ]
  %382 = and i32 %77, %.13103
  %383 = icmp eq i32 %382, 0
  br i1 %383, label %L24, label %ft57

ft57:                                             ; preds = %L22
  %384 = icmp eq i32 %382, 1
  br i1 %384, label %L25, label %ft58

ft58:                                             ; preds = %ft57
  %385 = icmp ne i32 %382, 2
  br i1 %385, label %L26, label %ft59

ft59:                                             ; preds = %ft58
  %386 = call i32 @llvm.fptosi.sat.i32.f32(float %.11)
  %387 = xor i32 %386, %12
  %388 = call i32 @llvm.abs.i32(i32 %387, i1 false)
  br label %L25

L24:                                              ; preds = %L22
  %389 = fdiv float %76, %81
  br label %L25

L26:                                              ; preds = %ft58
  br label %L25

L25:                                              ; preds = %L26, %L24, %ft59, %ft57
  %.14 = phi i32 [ %.13103, %L24 ], [ %.13103, %ft57 ], [ %.13103, %L26 ], [ %388, %ft59 ]
  %.12 = phi float [ %389, %L24 ], [ %.11, %ft57 ], [ %40, %L26 ], [ %.11, %ft59 ]
  %390 = and i32 %77, %.14
  %391 = icmp eq i32 %390, 0
  br i1 %391, label %L27, label %ft60

ft60:                                             ; preds = %L25
  %392 = icmp eq i32 %390, 1
  br i1 %392, label %L28, label %ft61

ft61:                                             ; preds = %ft60
  %393 = icmp ne i32 %390, 2
  br i1 %393, label %L29, label %ft62

ft62:                                             ; preds = %ft61
  %394 = call i32 @llvm.fptosi.sat.i32.f32(float %.12)
  %395 = xor i32 %394, %12
  %396 = call i32 @llvm.abs.i32(i32 %395, i1 false)
  br label %L28

L27:                                              ; preds = %L25
  %397 = fdiv float %76, %81
  br label %L28

L29:                                              ; preds = %ft61
  br label %L28

L28:                                              ; preds = %L29, %L27, %ft62, %ft60
  %.15 = phi i32 [ %.14, %L27 ], [ %.14, %ft60 ], [ %.14, %L29 ], [ %396, %ft62 ]
  %.13 = phi float [ %397, %L27 ], [ %.12, %ft60 ], [ %40, %L29 ], [ %.12, %ft62 ]
  %398 = and i32 %77, %.15
  %399 = icmp eq i32 %398, 0
  br i1 %399, label %L19, label %ft63

ft63:                                             ; preds = %L28
  %400 = icmp eq i32 %398, 1
  br i1 %400, label %L20, label %ft64

ft64:                                             ; preds = %ft63
  %401 = icmp ne i32 %398, 2
  br i1 %401, label %L30, label %ft65

ft65:                                             ; preds = %ft64
  %402 = call i32 @llvm.fptosi.sat.i32.f32(float %.13)
  %403 = xor i32 %402, %12
  %404 = call i32 @llvm.abs.i32(i32 %403, i1 false)
  br label %L20

L30:                                              ; preds = %ft64
  br label %L20
}

attributes #0 = { nounwind willreturn memory(none) }
attributes #1 = { convergent nounwind }
attributes #2 = { nocallback nofree nosync nounwind speculatable willreturn memory(none) }
attributes #3 = { nounwind }

!0 = !{}
