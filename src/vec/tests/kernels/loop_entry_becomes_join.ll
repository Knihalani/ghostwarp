; The down-sweep of a scan. One thread does something extra right before a loop with barriers, and the loop starts with a value that all threads share. After the
; kernel had been split at its barriers, the entry of the loop was merged with the join behind that extra step. The value then no longer looked shared, although its
; place in the context was that of a shared value, and the kernel was refused with "no scalar for ...".
declare i32 @gw.tid.x()
declare i32 @gw.ntid.x()
declare i32 @gw.ctaid.x()
declare void @gw.barrier(ptr)

define void @k(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %out.at = getelementptr i8, ptr %params, i64 16
  %out.bits = load i64, ptr %out.at, align 8, !invariant.load !0
  %out = inttoptr i64 %out.bits to ptr
  %tid = call i32 @gw.tid.x()
  %n = call i32 @gw.ntid.x()
  %block = call i32 @gw.ctaid.x()
  %row = mul i32 %block, %n
  %gid = add i32 %row, %tid
  %tid.wide = zext i32 %tid to i64
  %mine = getelementptr i32, ptr %shared, i64 %tid.wide
  store i32 %gid, ptr %mine, align 4
  br label %up

up:
  %m = phi i32 [ %n, %entry ], [ %m.next, %up ]
  %d = phi i32 [ 1, %entry ], [ %d.next, %up ]
  call void @gw.barrier(ptr %shared)
  %d.next = shl i32 %d, 1
  %m.next = lshr i32 %m, 1
  %last = icmp ult i32 %m, 2
  br i1 %last, label %between, label %up

between:
  %is.first = icmp eq i32 %tid, 0
  br i1 %is.first, label %extra, label %down.entry

extra:
  store i32 77, ptr %mine, align 4
  br label %down.entry

down.entry:
  br label %down

down:
  %e = phi i32 [ %d.next, %down.entry ], [ %half, %down ]
  %half = lshr i32 %e, 1
  call void @gw.barrier(ptr %shared)
  %there = add i32 %tid, %half
  %there.in = urem i32 %there, %n
  %there.wide = zext i32 %there.in to i64
  %other = getelementptr i32, ptr %shared, i64 %there.wide
  %v = load i32, ptr %other, align 4
  call void @gw.barrier(ptr %shared)
  %old = load i32, ptr %mine, align 4
  %old3 = mul i32 %old, 3
  %sum = add i32 %old3, %v
  store i32 %sum, ptr %mine, align 4
  %more = icmp ugt i32 %half, 1
  br i1 %more, label %down, label %done

done:
  call void @gw.barrier(ptr %shared)
  %result = load i32, ptr %mine, align 4
  %gid.wide = zext i32 %gid to i64
  %to = getelementptr i32, ptr %out, i64 %gid.wide
  store i32 %result, ptr %to, align 4
  ret void
}

!0 = !{}
