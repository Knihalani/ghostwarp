; if (tid & 1) barrier; else { barrier; out[...] = 1; }   The two halves of the block can never meet.
declare i32 @gw.tid.x() #0
declare void @gw.barrier(ptr) #1

define void @k(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %out.at = getelementptr i8, ptr %params, i64 16
  %out = load i64, ptr %out.at, align 8, !invariant.load !0
  %root = inttoptr i64 %out to ptr
  %tid = call i32 @gw.tid.x()
  %bit = and i32 %tid, 1
  %odd = icmp ne i32 %bit, 0
  br i1 %odd, label %left, label %right
left:
  call void @gw.barrier(ptr %shared)
  br label %done
right:
  call void @gw.barrier(ptr %shared)
  %wide = zext i32 %tid to i64
  %offset = shl i64 %wide, 2
  %cell = getelementptr i8, ptr %root, i64 %offset
  store i32 1, ptr %cell, align 4
  br label %done
done:
  ret void
}
attributes #0 = { nounwind willreturn memory(none) }
attributes #1 = { convergent nounwind }
!0 = !{}
