; Some threads return, the others meet at barriers in a loop that all of them leave together. The code once forgot that threads were missing, because nobody was
; missing inside the loop, and woke up those that had returned.
declare i32 @gw.tid.x()
declare i32 @gw.ntid.x()
declare i32 @gw.ctaid.x()
declare void @gw.barrier(ptr)

define void @k(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %out.at = getelementptr i8, ptr %params, i64 16
  %out.bits = load i64, ptr %out.at, align 8, !invariant.load !0
  %out = inttoptr i64 %out.bits to ptr
  %u.at = getelementptr i8, ptr %params, i64 44
  %u = load i32, ptr %u.at, align 4, !invariant.load !0
  %tid = call i32 @gw.tid.x()
  %n = call i32 @gw.ntid.x()
  %block = call i32 @gw.ctaid.x()
  %row = mul i32 %block, %n
  %gid = add i32 %row, %tid
  %tid.wide = zext i32 %tid to i64
  %mine = getelementptr i32, ptr %shared, i64 %tid.wide
  store i32 %gid, ptr %mine, align 4
  %fifth = urem i32 %tid, 5
  %leaves = icmp eq i32 %fifth, 2
  br i1 %leaves, label %leave, label %stay

stay:
  %next.tid = add i32 %tid, 1
  %neighbour = urem i32 %next.tid, %n
  %neighbour.wide = zext i32 %neighbour to i64
  %other = getelementptr i32, ptr %shared, i64 %neighbour.wide
  br label %loop

loop:
  %k = phi i32 [ 0, %stay ], [ %k.next, %loop ]
  %s = phi i32 [ %gid, %stay ], [ %s.next, %loop ]
  store i32 %s, ptr %mine, align 4
  call void @gw.barrier(ptr %shared)
  %v = load i32, ptr %other, align 4
  %v3 = mul i32 %v, 3
  %sum = add i32 %v3, %s
  %s.next = add i32 %sum, %k
  call void @gw.barrier(ptr %shared)
  %k.next = add i32 %k, 1
  %more = icmp ult i32 %k.next, %u
  br i1 %more, label %loop, label %done

done:
  %gid.wide = zext i32 %gid to i64
  %to = getelementptr i32, ptr %out, i64 %gid.wide
  store i32 %s.next, ptr %to, align 4
  br label %leave

leave:
  ret void
}

!0 = !{}
