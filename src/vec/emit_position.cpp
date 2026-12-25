// emit_position.cpp - where the threads of a tile are. See emitter.h.
#include "vec/emitter.h"
#include "vec/prepare.h"

using namespace llvm;

namespace gw::vec {

using ir::Intr;

Value* Emitter::dimension(int axis) {
  if (t_.block[axis]) return b_.getInt32(t_.block[axis]);
  return load_launch_constant(b_, {.id = Intr::Ntid, .axis = uint8_t(axis)}, out_->getArg(kLaunchArg));
}

void Emitter::position(const CallInst& c) {
  const ir::IntrInfo what = intrinsic(c);
  const TileOpInfo op = tile_op(c);
  const Shape shape = shapes_.of(&c);
  auto pos = [&](int axis) { return out_->getArg(kPosXArg + axis); };
  auto add = [&](Value* v, int n) { return n ? b_.CreateAdd(v, b_.getInt32(n)) : v; };

  // The thread index along `axis` of lane 0 in a row; the same axis for all lanes unless it is the vector axis.
  auto along = [&](int axis, int row) -> Value* {
    if (t_.whole_block) {  // rows run through the other two axes
      if (axis == t_.axis) return b_.getInt32(0);
      const int u = t_.axis == 0 ? 1 : 0;
      const int nu = std::max(1u, t_.block[u]);
      return b_.getInt32(axis == u ? row % nu : row / nu);
    }
    return axis == t_.row_axis ? add(pos(axis), row) : static_cast<Value*>(pos(axis));
  };
  auto from_list = [&](int axis, int part) {
    Value* p = b_.CreateConstInBoundsGEP1_64(b_.getInt32Ty(), out_->getArg(kAuxArg), (axis * parts_ + part) * lanes_);
    return b_.CreateAlignedLoad(wide(b_.getInt32Ty()), p, Align(4));
  };
  auto splat = [&](Value* v) { return b_.CreateVectorSplat(lanes_, v); };

  if (what.id == Intr::Ntid) return set_scalar(c, [&](int) { return dimension(what.axis); });
  if (what.id == Intr::Nctaid) return set_scalar(c, [&](int) { return load_launch_constant(b_, what, out_->getArg(kLaunchArg)); });
  if (op.op == TileOp::Lane) return set_scalar(c, [&](int r) { return b_.getInt32(r * t_.width()); });

  if (t_.space == Space::List) {
    auto set = [&](function_ref<Value*(int part)> make) {
      if (t_.threads() == 1) set_scalar(c, [&](int) { return b_.CreateExtractElement(make(0), uint64_t(0)); });
      else set_vec(c, [&](int, int p) { return make(p); });
    };
    if (op.op == TileOp::Gid) return set([&](int p) -> Value* { return from_list(op.axis, p); });
    if (what.id == Intr::Tid) return set([&](int p) { return b_.CreateURem(from_list(what.axis, p), splat(dimension(what.axis))); });
    if (what.id == Intr::Ctaid) return set([&](int p) { return b_.CreateUDiv(from_list(what.axis, p), splat(dimension(what.axis))); });
    refuse("position in a list of threads");
  }
  if (what.id == Intr::Ctaid) {
    if (t_.space == Space::Grid) refuse("internal error: block index in a grid tile");
    return set_scalar(c, [&](int) { return out_->getArg(kBlockXArg + what.axis); });
  }
  if (op.op == TileOp::Gid) {
    // In a block: from the block index.
    return set_scalar(c, [&](int r) {
      Value* v = along(op.axis, r);
      if (t_.space == Space::Grid) return v;
      return b_.CreateAdd(v, b_.CreateMul(out_->getArg(kBlockXArg + op.axis), dimension(op.axis)));
    });
  }
  if (t_.space == Space::Linear) {
    if (op.op == TileOp::Thread) return set_scalar(c, [&](int) { return pos(0); });
    return set_vec(c, [&](int, int p) {
      Value* t = b_.CreateAdd(splat(pos(0)), lane_numbers(b_.getInt32Ty(), p, 1));
      if (what.axis == 0) return b_.CreateURem(t, splat(dimension(0)));
      Value* y = b_.CreateUDiv(t, splat(dimension(0)));
      return what.axis == 1 ? b_.CreateURem(y, splat(dimension(1))) : b_.CreateUDiv(y, splat(dimension(1)));
    });
  }
  if (what.id == Intr::Tid) return set_scalar(c, [&](int r) { return along(what.axis, r); });
  if (op.op != TileOp::Thread) refuse("position " + callee_name(c).str());
  // tid.x + ntid.x * (tid.y + ntid.y * tid.z)
  auto first = [&](int r) {
    return b_.CreateAdd(along(0, r), b_.CreateMul(dimension(0), b_.CreateAdd(along(1, r), b_.CreateMul(dimension(1), along(2, r)))));
  };
  if (!shape.varying()) return set_scalar(c, first);
  Value* per_lane = t_.axis == 0 ? static_cast<Value*>(b_.getInt32(1)) : t_.axis == 1 ? dimension(0) : b_.CreateMul(dimension(0), dimension(1));
  set_vec(c, [&](int r, int p) { return b_.CreateAdd(splat(first(r)), b_.CreateMul(lane_numbers(b_.getInt32Ty(), p, 1), splat(per_lane))); });
}

Value* Emitter::own_thread() {
  auto at = [&](Value* v) { return b_.CreateZExt(v, b_.getInt64Ty()); };
  Value* y = b_.CreateAdd(at(out_->getArg(kPosYArg)), b_.CreateMul(at(dimension(1)), at(out_->getArg(kPosZArg))));
  return b_.CreateAdd(at(out_->getArg(kPosXArg)), b_.CreateMul(at(dimension(0)), y));
}

// Linear index of a thread in the launch: for error messages only.
Value* Emitter::linear_thread(int row, Value* lane) {
  Type* i64 = b_.getInt64Ty();
  auto wide64 = [&](Value* v) { return b_.CreateZExt(v, i64); };
  auto grid = [&](int axis) { return wide64(load_launch_constant(b_, {.id = Intr::Nctaid, .axis = uint8_t(axis)}, out_->getArg(kLaunchArg))); };
  auto arg = [&](unsigned a) { return wide64(out_->getArg(a)); };
  // x + nx * (y + ny * z)
  auto linear = [&](Value* const at[3], Value* nx, Value* ny) { return b_.CreateAdd(at[0], b_.CreateMul(nx, b_.CreateAdd(at[1], b_.CreateMul(ny, at[2])))); };
  Value* n[3] = {wide64(dimension(0)), wide64(dimension(1)), wide64(dimension(2))};
  Value *block[3], *tid[3];
  for (int a = 0; a < 3; a++) {
    if (t_.space == Space::Grid || t_.space == Space::List) {
      Value* gid;
      if (t_.space == Space::List) {
        gid = wide64(b_.CreateLoad(b_.getInt32Ty(), b_.CreateGEP(b_.getInt32Ty(), out_->getArg(kAuxArg), b_.CreateAdd(lane, b_.getInt32(uint32_t(a * t_.width()))))));
      } else {
        gid = arg(kPosXArg + a);
        if (a == t_.axis) gid = b_.CreateAdd(gid, wide64(lane));
        else if (a == t_.row_axis) gid = b_.CreateAdd(gid, b_.getInt64(uint64_t(row)));
      }
      block[a] = b_.CreateUDiv(gid, n[a]), tid[a] = b_.CreateURem(gid, n[a]);
      continue;
    }
    block[a] = arg(kBlockXArg + a);
    if (t_.space == Space::Linear) continue;
    const int u = t_.axis == 0 ? 1 : 0, nu = int(std::max(1u, t_.block[u]));
    if (t_.whole_block) tid[a] = b_.getInt64(uint64_t(a == t_.axis ? 0 : a == u ? row % nu : row / nu));
    else tid[a] = b_.CreateAdd(arg(kPosXArg + a), b_.getInt64(uint64_t(a == t_.row_axis && a != t_.axis ? row : 0)));
    if (a == t_.axis) tid[a] = b_.CreateAdd(tid[a], wide64(lane));
  }
  Value* in_block = t_.space == Space::Linear ? b_.CreateAdd(arg(kPosXArg), wide64(lane)) : linear(tid, n[0], n[1]);
  return b_.CreateAdd(in_block, b_.CreateMul(linear(block, grid(0), grid(1)), b_.CreateMul(n[0], b_.CreateMul(n[1], n[2]))));
}

}  // namespace gw::vec
