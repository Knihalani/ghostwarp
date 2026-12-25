; if (gx == 13 && gy == 3) trap;   out[4 * linear index in the launch] is not touched
declare i32 @gw.tid.x() #0
declare i32 @gw.tid.y() #0
declare i32 @gw.ntid.x() #0
declare i32 @gw.ntid.y() #0
declare i32 @gw.ctaid.x() #0
declare i32 @gw.ctaid.y() #0
declare void @gw.trap() #1

define void @k(ptr noalias readonly %params, ptr noalias %shared) {
entry:
  %tid.x = call i32 @gw.tid.x()
  %tid.y = call i32 @gw.tid.y()
  %ntid.x = call i32 @gw.ntid.x()
  %ntid.y = call i32 @gw.ntid.y()
  %ctaid.x = call i32 @gw.ctaid.x()
  %ctaid.y = call i32 @gw.ctaid.y()
  %start.x = mul i32 %ctaid.x, %ntid.x
  %start.y = mul i32 %ctaid.y, %ntid.y
  %gx = add i32 %start.x, %tid.x
  %gy = add i32 %start.y, %tid.y
  %here.x = icmp eq i32 %gx, 13
  %here.y = icmp eq i32 %gy, 3
  %here = and i1 %here.x, %here.y
  br i1 %here, label %bad, label %good
bad:
  call void @gw.trap()
  unreachable
good:
  ret void
}
attributes #0 = { nounwind willreturn memory(none) }
attributes #1 = { nounwind }
