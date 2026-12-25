; 64-bit division by 3 * tid, which thread 0 skips. In a tile that covers a whole block (the barrier asks for one) the divisors are the constants <0, 3, 6, ...>, and
; LLVM replaced `x / select(mask, <0, 3, 6, ...>, 1)` by `x / 1` in all lanes, because of the zero that the mask never picks.
; In a tile whose lanes are different blocks a row has one divisor. The row of thread 0 was computed along with the row of thread 1, and the division trapped.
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
  %slot = shl i32 %gid, 2
  %slot.wide = zext i32 %slot to i64
  %gid.wide = zext i32 %gid to i64
  %x = sub i64 1000000007, %gid.wide
  %negative = mul i64 %x, -5000000029
  call void @gw.barrier(ptr %shared)
  %first = icmp eq i32 %tid, 0
  br i1 %first, label %done, label %divide

divide:
  %tid.wide = zext i32 %tid to i64
  %d = mul nuw nsw i64 %tid.wide, 3
  %ur = urem i64 %negative, %d
  %uq = udiv i64 %negative, %d
  %sr = srem i64 %negative, %d
  %sq = sdiv i64 %negative, %d
  br label %done

done:
  %a = phi i64 [ -1, %entry ], [ %ur, %divide ]
  %b = phi i64 [ -2, %entry ], [ %uq, %divide ]
  %c = phi i64 [ -3, %entry ], [ %sr, %divide ]
  %e = phi i64 [ -4, %entry ], [ %sq, %divide ]
  %a32 = trunc i64 %a to i32
  %b32 = trunc i64 %b to i32
  %c32 = trunc i64 %c to i32
  %e32 = trunc i64 %e to i32
  %p0 = getelementptr i32, ptr %out, i64 %slot.wide
  store i32 %a32, ptr %p0, align 4
  %p1 = getelementptr i32, ptr %p0, i64 1
  store i32 %b32, ptr %p1, align 4
  %p2 = getelementptr i32, ptr %p0, i64 2
  store i32 %c32, ptr %p2, align 4
  %p3 = getelementptr i32, ptr %p0, i64 3
  store i32 %e32, ptr %p3, align 4
  ret void
}

!0 = !{}
