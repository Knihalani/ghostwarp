; A linear index taken apart by the kernel, see linear_index.h. The test puts expressions for WIDTH in place.
;   i = gid.x; w = WIDTH ? WIDTH : 1; x = i % w; y = i / w; if (i == 70 || x == 5) return; if (i >= n * 12) return;
;   s = 0; for (k = 0; k < u; k++) s += in[(y * 3 + k) & 63] * in[(k * w + x) & 4095];
;   out[4 * i] = s; out[4 * i + 1] = x; out[4 * i + 2] = y; out[4 * i + 3] = (unsigned)i / 7
declare i32 @gw.tid.x() #0
declare i32 @gw.ntid.x() #0
declare i32 @gw.ctaid.x() #0

define void @k(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %in.bits = load i64, ptr %params, align 8, !invariant.load !0
  %in = inttoptr i64 %in.bits to ptr
  %out.at = getelementptr i8, ptr %params, i64 16
  %out.bits = load i64, ptr %out.at, align 8, !invariant.load !0
  %out = inttoptr i64 %out.bits to ptr
  %n.at = getelementptr i8, ptr %params, i64 40
  %n = load i32, ptr %n.at, align 4, !invariant.load !0
  %u.at = getelementptr i8, ptr %params, i64 44
  %u = load i32, ptr %u.at, align 4, !invariant.load !0
  %tid = call i32 @gw.tid.x()
  %ntid = call i32 @gw.ntid.x()
  %ctaid = call i32 @gw.ctaid.x()
  %start = mul i32 %ctaid, %ntid
  %i = add i32 %start, %tid
  %wanted = WIDTH
  %none = icmp eq i32 %wanted, 0
  %w = select i1 %none, i32 1, i32 %wanted
  %y = sdiv i32 %i, %w
  %back = mul i32 %y, %w
  %x = sub i32 %i, %back
  %is.70 = icmp eq i32 %i, 70
  %is.5 = icmp eq i32 %x, 5
  %skip = or i1 %is.70, %is.5
  br i1 %skip, label %leave, label %more
more:
  %limit = mul i32 %n, 12
  %over = icmp sge i32 %i, %limit
  br i1 %over, label %leave, label %go
go:
  %i.wide = zext i32 %i to i64
  %to = getelementptr [4 x i32], ptr %out, i64 %i.wide
  %any = icmp sgt i32 %u, 0
  %y3 = mul i32 %y, 3
  br i1 %any, label %loop, label %done
loop:
  %k = phi i32 [ 0, %go ], [ %k.next, %loop ]
  %s = phi i32 [ 0, %go ], [ %s.next, %loop ]
  %a.i = add i32 %y3, %k
  %a.in = and i32 %a.i, 63
  %a.wide = zext i32 %a.in to i64
  %a.at = getelementptr i32, ptr %in, i64 %a.wide
  %a = load i32, ptr %a.at, align 4
  %row = mul i32 %k, %w
  %b.i = add i32 %row, %x
  %b.in = and i32 %b.i, 4095
  %b.wide = zext i32 %b.in to i64
  %b.at = getelementptr i32, ptr %in, i64 %b.wide
  %b = load i32, ptr %b.at, align 4
  %ab = mul i32 %a, %b
  %s.next = add i32 %s, %ab
  %k.next = add nuw nsw i32 %k, 1
  %again = icmp slt i32 %k.next, %u
  br i1 %again, label %loop, label %done
done:
  %sum = phi i32 [ 0, %go ], [ %s.next, %loop ]
  store i32 %sum, ptr %to, align 4
  %to.1 = getelementptr i32, ptr %to, i64 1
  store i32 %x, ptr %to.1, align 4
  %to.2 = getelementptr i32, ptr %to, i64 2
  store i32 %y, ptr %to.2, align 4
  %to.3 = getelementptr i32, ptr %to, i64 3
  %sevenths = udiv i32 %i, 7
  store i32 %sevenths, ptr %to.3, align 4
  br label %leave
leave:
  ret void
}
attributes #0 = { nounwind willreturn memory(none) }
!0 = !{}
