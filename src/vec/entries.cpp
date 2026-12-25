#include "vec/entries.h"

#include <llvm/IR/InstIterator.h>
#include <llvm/IR/IntrinsicsX86.h>
#include <llvm/IR/Module.h>
#include <llvm/Transforms/Scalar/ADCE.h>
#include <llvm/Transforms/Scalar/SimplifyCFG.h>
#include <llvm/Transforms/Utils/Cloning.h>

#include "ghostwarp/fastpath.h"
#include "vec/linear_index.h"

using namespace llvm;

namespace gw::vec {

EntryBuilder::EntryBuilder(Module& m, const PreparedKernel& kernel, const KernelInfo& info, const jit::CompileSpec& spec, std::string prefix, PassRunner& passes)
    : m_(m), kernel_(kernel), info_(info), spec_(spec), prefix_(std::move(prefix)), passes_(passes), b_(m.getContext()), i32_(b_.getInt32Ty()),
      i64_(b_.getInt64Ty()), ptr_(b_.getPtrTy()) {}

Function* EntryBuilder::start(const char* what, Type* result, ArrayRef<Type*> args) {
  auto* f = Function::Create(FunctionType::get(result, args, false), Function::ExternalLinkage, prefix_ + what, m_);
  f->addFnAttr(Attribute::NoUnwind);
  if (spec_.isa >= Isa::Avx512Base) {
    f->addFnAttr("prefer-vector-width", "512");
    f->addFnAttr("min-legal-vector-width", "512");
  }
  b_.SetInsertPoint(BasicBlock::Create(m_.getContext(), "entry", f));
  return f;
}

Value* EntryBuilder::field(Value* base, uint64_t offset, Type* type, const char* name) { return load_invariant(b_, type, base, offset, name); }

Value* EntryBuilder::block_size(int axis) {
  if (spec_.block[axis]) return b_.getInt32(spec_.block[axis]);
  return field(launch_, offsetof(GwLaunch, block) + 4 * axis, i32_, "ntid");
}

CallInst* EntryBuilder::tile(Function* f, Value* context, Value* aux, Value* state, ArrayRef<Value*> pos, ArrayRef<Value*> block, Value* shared, Value* count,
                             Value* rows) {
  Value *null = ConstantPointerNull::get(cast<PointerType>(ptr_)), *zero = b_.getInt32(0);
  SmallVector<Value*, kTileArgs> a(kTileArgs, zero);
  a[kLaunchArg] = launch_;
  a[kWorkerArg] = worker_ ? worker_ : null;
  a[kParamsArg] = params_;
  a[kSharedArg] = shared ? shared : null;
  a[kContextArg] = context ? context : null;
  a[kAuxArg] = aux ? aux : null;
  if (state) a[kStateArg] = state;
  for (size_t i = 0; i < pos.size(); i++) a[kPosXArg + i] = b_.CreateTrunc(pos[i], i32_);
  for (size_t i = 0; i < block.size(); i++) a[kBlockXArg + i] = b_.CreateTrunc(block[i], i32_);
  if (count) a[kCountArg] = b_.CreateTrunc(count, i32_);
  if (rows) a[kRowCountArg] = b_.CreateTrunc(rows, i32_);
  return b_.CreateCall(f, a);
}

// ---- boxes of the grid -----------------------------------------------------------------------------------------------------------------------------------------

// Leaves out what gw.vec.clip excludes: the part of `range` between the bounds, in two pieces if there is a hole.
void EntryBuilder::segments(int axis, Loop range, function_ref<void(Loop)> body) {
  Value* hole = nullptr;
  for (Instruction& i : instructions(*kernel_.f)) {
    if (tile_op(i).op != TileOp::Clip) continue;
    auto& c = cast<CallInst>(i);
    if (cast<ConstantInt>(c.getArgOperand(0))->getZExtValue() != uint64_t(axis)) continue;
    auto arg = [&](unsigned n) { return rebuild_invariant(b_, c.getArgOperand(n), launch_, params_); };
    if (c.arg_size() == 2) { hole = arg(1); continue; }
    range.lo = b_.CreateBinaryIntrinsic(Intrinsic::smax, range.lo, arg(1));
    range.hi = b_.CreateBinaryIntrinsic(Intrinsic::smin, range.hi, arg(2));
  }
  if (!hole) return body(range);
  for_range(b_, b_.getInt32(0), b_.getInt32(2), b_.getInt32(1), "side", [&](Value* side) {
    Value* below = b_.CreateICmpEQ(side, b_.getInt32(0));
    Value* lo = b_.CreateSelect(below, range.lo, b_.CreateBinaryIntrinsic(Intrinsic::smax, range.lo, b_.CreateAdd(hole, b_.getInt64(1))));
    Value* hi = b_.CreateSelect(below, b_.CreateBinaryIntrinsic(Intrinsic::smin, range.hi, hole), range.hi);
    body({lo, hi});
  });
}

// A range of a linear index consists of the rest of a row, whole rows, and the start of a row.
void EntryBuilder::pieces(Loop range[3], function_ref<void(Loop[3])> body) {
  CallInst* rows = nullptr;
  for (Instruction& i : instructions(*kernel_.f)) if (tile_op(i).op == TileOp::Rows) rows = cast<CallInst>(&i);
  if (!kernel_.split_rows) return body(range);
  Value *zero = b_.getInt64(0), *one = b_.getInt64(1);
  Value* width = rebuild_invariant(b_, rows->getArgOperand(0), launch_, params_);
  segments(kLinearAxis, range[0], [&](Loop line) {
    Value* end = b_.CreateBinaryIntrinsic(Intrinsic::smax, line.lo, line.hi);
    Value *first = b_.CreateUDiv(line.lo, width), *skip = b_.CreateURem(line.lo, width);
    Value *last = b_.CreateUDiv(end, width), *rest = b_.CreateURem(end, width);
    Value *starts_inside = b_.CreateICmpNE(skip, zero), *one_row = b_.CreateICmpEQ(first, last);
    Value* first_whole = b_.CreateAdd(first, b_.CreateZExt(starts_inside, i64_));
    // The kernel does not look at the real y, but there may be more than one.
    for_range(b_, range[1].lo, range[1].hi, one, "again", [&](Value*) {
      for_range(b_, zero, b_.getInt64(3), one, "piece", [&](Value* piece) {
        Value *head = b_.CreateICmpEQ(piece, zero), *tail = b_.CreateICmpEQ(piece, b_.getInt64(2));
        auto choose = [&](Value* at_head, Value* whole, Value* at_tail) { return b_.CreateSelect(head, at_head, b_.CreateSelect(tail, at_tail, whole)); };
        Value* has_tail = b_.CreateNot(b_.CreateAnd(one_row, starts_inside));  // else the head is all there is
        Loop box[3];
        box[0] = {choose(skip, zero, zero), choose(b_.CreateSelect(one_row, rest, width), width, b_.CreateSelect(has_tail, rest, zero))};
        box[1] = {choose(first, first_whole, last), choose(first_whole, last, b_.CreateAdd(last, one))};
        box[2] = range[2];
        body(box);
      });
    });
  });
}

void EntryBuilder::grid_loops(const TileSet& tiles, Loop range[3], GridBody body) {
  const TileConfig& t = tiles.config;
  const int v = t.axis, r = t.rows > 1 ? t.row_axis : v == 0 ? 1 : 0, o = 3 - v - r;
  Value *width = b_.getInt64(t.width()), *rows = b_.getInt64(t.rows), *one = b_.getInt64(1);
  segments(v, range[v], [&](Loop lanes) {
    if_then(b_, b_.CreateICmpSLT(lanes.lo, lanes.hi), [&] {
      // Full tiles begin at multiples of a register: arrays usually do too, and accesses that cross cache lines are slow. Threads in front of the first multiple, such
      // as those of a stencil that spares the edge, get a tile of their own unless there are few threads.
      Value* start = lanes.lo;
      if (tiles.full && t.lanes > 1) {
        Value* many = b_.CreateICmpSGT(b_.CreateSub(lanes.hi, lanes.lo), b_.getInt64(8 * t.width()));
        Value* head = b_.CreateAnd(b_.CreateNeg(lanes.lo), t.lanes - 1);
        start = b_.CreateSelect(many, b_.CreateAdd(lanes.lo, head), lanes.lo);
      }
      Value* end = b_.CreateSub(lanes.hi, b_.CreateAnd(b_.CreateSub(lanes.hi, start), t.width() - 1));
      segments(o, range[o], [&](Loop outer) {
        for_range(b_, outer.lo, outer.hi, one, "outer", [&](Value* at_o) {
          segments(r, range[r], [&](Loop middle) {
            for_range(b_, middle.lo, middle.hi, rows, "row", [&](Value* at_r) {
              Value* n = b_.CreateBinaryIntrinsic(Intrinsic::smin, b_.CreateSub(middle.hi, at_r), rows);
              Value* pos[3];
              pos[o] = at_o;
              pos[r] = at_r;
              auto row_of_tiles = [&](bool full, Value* lo, Value* hi) {
                for_range(b_, lo, hi, width, "tile", [&](Value* at) {
                  pos[v] = at;
                  Value* count = full ? width : b_.CreateBinaryIntrinsic(Intrinsic::smin, b_.CreateSub(hi, at), width);
                  body(pos, count, n, full);
                });
              };
              if (!tiles.full) return row_of_tiles(false, lanes.lo, lanes.hi);
              Value* first_masked = t.rows == 1 ? end : b_.CreateSelect(b_.CreateICmpEQ(n, rows), end, start);
              if (start != lanes.lo) row_of_tiles(false, lanes.lo, start);
              row_of_tiles(true, start, first_masked);
              row_of_tiles(false, first_masked, lanes.hi);
            });
          });
        });
      });
    });
  });
}

Function* EntryBuilder::box(const TileSet& tiles) {
  Function* f = start("box", b_.getVoidTy(), {ptr_, ptr_, ptr_});
  launch_ = f->getArg(0), worker_ = f->getArg(1);
  params_ = field(launch_, offsetof(GwLaunch, params), ptr_, "params");
  Loop range[3];
  for (int a = 0; a < 3; a++) {
    auto bound = [&](uint64_t offset) { return b_.CreateZExt(b_.CreateLoad(i32_, b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), f->getArg(2), offset)), i64_); };
    range[a] = {bound(offsetof(GwBox, lo) + 4 * a), bound(offsetof(GwBox, hi) + 4 * a)};
  }
  if (!tiles.suspend.points.empty()) {
    pieces(range, [&](Loop part[3]) { strips(tiles, part); });
  } else {
    // Frame: the context of the one tile that runs, then the cache for atomics.
    Value* frame = tiles.context_bytes || tiles.combine ? field(worker_, offsetof(WorkerCtx, frame), ptr_, "frame") : nullptr;
    Value* cache = tiles.combine ? b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), frame, tiles.context_bytes) : nullptr;
    if (cache) {
      Value* threads = b_.getInt64(1);
      for (Loop& r : range) threads = b_.CreateMul(threads, b_.CreateSub(r.hi, r.lo));
      open_combine_cache(b_, cache, threads);
    }
    pieces(range, [&](Loop part[3]) {
      grid_loops(tiles, part, [&](ArrayRef<Value*> pos, Value* count, Value* rows, bool full) {
        tile(full ? tiles.full : tiles.masked, tiles.context_bytes ? frame : nullptr, cache, nullptr, pos, {}, nullptr, count, rows);
      });
    });
    if (cache) flush_combine_cache(b_, *tiles.combine, cache);
  }
  b_.CreateRetVoid();
  return f;
}

// Room for twice as many tiles as threads could fill, with a state each.
uint32_t EntryBuilder::strip_frame_per_thread(const TileSet& tiles) {
  return uint32_t(2 * (tiles.context_bytes + 4 + tiles.config.threads() - 1) / tiles.config.threads());
}

// Stripping pays when what all tiles read in one strip stays in the L2 cache. Suppose that every thread along an axis of the tile reads four bytes of its own per
// iteration, as in a matrix product: then as many threads along an axis may take turns as strips of theirs fit into a quarter of the cache.
void EntryBuilder::strips(const TileSet& tiles, Loop range[3]) {
  constexpr uint64_t kQuarter = 512 * 1024;
  const TileConfig& t = tiles.config;
  const uint64_t threads = std::max<uint64_t>(kQuarter / (4 * spec_.strip), 1);
  auto blocks_along = [&](int axis, int step, function_ref<void(Loop)> body) {
    Value* size = b_.getInt64(alignTo(threads, uint64_t(step)));
    for_range(b_, range[axis].lo, range[axis].hi, size, "cache.block", [&](Value* at) {
      body({at, b_.CreateBinaryIntrinsic(Intrinsic::smin, b_.CreateAdd(at, size), range[axis].hi)});
    });
  };
  const int other = t.rows > 1 ? t.row_axis : t.axis == 0 ? 1 : 0;
  blocks_along(t.axis, t.width(), [&](Loop lanes) {
    blocks_along(other, t.rows, [&](Loop rows) {
      Loop part[3] = {range[0], range[1], range[2]};
      part[t.axis] = lanes, part[other] = rows;
      turns(tiles, part);
    });
  });
}

// All tiles of the box run to the end of the strip, then all run through the next one. Narrow boxes have more tiles than strip_frame_per_thread()
// accounts for. There one tile after the other runs to its end, which needs one context only.
void EntryBuilder::turns(const TileSet& tiles, Loop range[3]) {
  const TileConfig& t = tiles.config;
  Value *count = b_.getInt64(1), *threads = b_.getInt64(1);
  for (int a = 0; a < 3; a++) {
    const int step = a == t.axis ? t.width() : a == t.row_axis ? t.rows : 1;
    Value* extent = b_.CreateBinaryIntrinsic(Intrinsic::smax, b_.CreateSub(range[a].hi, range[a].lo), b_.getInt64(0));
    threads = b_.CreateMul(threads, extent);
    // One more for a hole, see segments(), and one on each side of it in front of the first multiple of a register, see grid_loops().
    const int more = step == 1 ? 0 : a == t.axis ? 3 : 1;
    count = b_.CreateMul(count, b_.CreateAdd(b_.CreateUDiv(b_.CreateAdd(extent, b_.getInt64(step - 1)), b_.getInt64(step)), b_.getInt64(more)));
  }
  Value* needed = b_.CreateMul(count, b_.getInt64(tiles.context_bytes + 4));
  Value* fits = b_.CreateICmpULE(b_.CreateAdd(needed, b_.getInt64(64)), b_.CreateMul(threads, b_.getInt64(strip_frame_per_thread(tiles))));
  Block k{};
  k.frame.states = field(worker_, offsetof(WorkerCtx, frame), ptr_, "frame");
  if_else(b_, fits, [&] {
    Value* states = b_.CreateAnd(b_.CreateAdd(b_.CreateMul(count, b_.getInt64(4)), b_.getInt64(63)), b_.getInt64(~63ull));
    k.frame.contexts = b_.CreateGEP(b_.getInt8Ty(), k.frame.states, states);
    AllocaInst* number = entry_alloca(b_, i32_, "number");
    rounds(tiles, k, [&](RoundBody body) {
      b_.CreateStore(b_.getInt32(0), number);
      grid_loops(tiles, range, [&](ArrayRef<Value*> pos, Value* lanes, Value* rows, bool full) {
        Value* n = b_.CreateLoad(i32_, number);
        b_.CreateStore(b_.CreateAdd(n, b_.getInt32(1)), number);
        body(n, pos, lanes, rows, full);
      });
    });
  }, [&] {
    AllocaInst* state = entry_alloca(b_, i32_, "state");
    grid_loops(tiles, range, [&](ArrayRef<Value*> pos, Value* lanes, Value* rows, bool full) {
      b_.CreateStore(b_.getInt32(0), state);
      do_while(b_, "strip", [&] {
        Value* s = tile(full ? tiles.full : tiles.masked, k.frame.states, nullptr, b_.CreateLoad(i32_, state), pos, {}, nullptr, lanes, rows);
        b_.CreateStore(s, state);
        return b_.CreateICmpNE(s, b_.getInt32(0));
      });
    });
  });
}

// A range of blocks in linear order is at most five boxes: the rest of a row, rows, planes, rows, and the start of a row.
Function* EntryBuilder::blocks_of_boxes(Function* box) {
  Function* f = start("blocks", b_.getVoidTy(), {ptr_, ptr_, i64_, i64_});
  launch_ = f->getArg(0), worker_ = f->getArg(1);
  Value *grid[2], *block[3];
  for (int a = 0; a < 2; a++) grid[a] = b_.CreateZExt(field(launch_, offsetof(GwLaunch, grid) + 4 * a, i32_, "nctaid"), i64_);
  for (int a = 0; a < 3; a++) block[a] = block_size(a);
  Value* plane = b_.CreateMul(grid[0], grid[1]);
  AllocaInst* bounds = entry_alloca(b_, ArrayType::get(i32_, 6), "bounds", 8);
  AllocaInst* at = entry_alloca(b_, i64_, "at");
  Value *one = b_.getInt64(1), *end = f->getArg(3);
  b_.CreateStore(f->getArg(2), at);
  if_then(b_, b_.CreateICmpULT(f->getArg(2), end), [&] {
    do_while(b_, "part", [&] {
      Value* b = b_.CreateLoad(i64_, at);
      Value* left = b_.CreateSub(end, b);
      Value *x = b_.CreateURem(b, grid[0]), *row = b_.CreateUDiv(b, grid[0]);
      Value *y = b_.CreateURem(row, grid[1]), *z = b_.CreateUDiv(row, grid[1]);
      Value* rows = b_.CreateAnd(b_.CreateICmpEQ(x, b_.getInt64(0)), b_.CreateICmpUGE(left, grid[0]));
      Value* planes = b_.CreateAnd(rows, b_.CreateAnd(b_.CreateICmpEQ(y, b_.getInt64(0)), b_.CreateICmpUGE(left, plane)));
      Value* n[3];
      n[0] = b_.CreateBinaryIntrinsic(Intrinsic::umin, left, b_.CreateSub(grid[0], x));
      n[1] = b_.CreateSelect(rows, b_.CreateBinaryIntrinsic(Intrinsic::umin, b_.CreateUDiv(left, grid[0]), b_.CreateSub(grid[1], y)), one);
      n[2] = b_.CreateSelect(planes, b_.CreateUDiv(left, plane), one);
      Value* first[3] = {x, y, z};
      for (int a = 0; a < 3; a++) {
        Value* lo = b_.CreateMul(b_.CreateTrunc(first[a], i32_), block[a]);
        b_.CreateStore(lo, b_.CreateConstInBoundsGEP1_64(i32_, bounds, a));
        b_.CreateStore(b_.CreateAdd(lo, b_.CreateMul(b_.CreateTrunc(n[a], i32_), block[a])), b_.CreateConstInBoundsGEP1_64(i32_, bounds, 3 + a));
      }
      b_.CreateCall(box, {launch_, worker_, bounds});
      Value* next = b_.CreateAdd(b, b_.CreateMul(n[0], b_.CreateMul(n[1], n[2])));
      b_.CreateStore(next, at);
      return b_.CreateICmpULT(next, end);
    });
  });
  b_.CreateRetVoid();
  return f;
}

// ---- the inline entry -------------------------------------------------------------------------------------------------------------------------------------------

namespace {

bool computable(const analysis::Expr& e) {
  using E = analysis::Expr;
  if (e.kind == E::Unknown || e.kind == E::Loop) return false;
  return all_of(e.s, computable);
}

// Evaluates a cost expression. Sums and products in floating point: they may be large, and precision does not matter.
struct CostExpr {
  Builder& b;
  function_ref<Value*(int)> symbol;  // i64

  Value* number(const analysis::Expr& e) {
    using E = analysis::Expr;
    Type* f64 = b.getDoubleTy();
    switch (e.kind) {
      case E::Const: return ConstantFP::get(f64, double(e.c));
      case E::Add: case E::Mul: {
        Value* v = number(e.s[0]);
        for (size_t i = 1; i < e.s.size(); i++) v = e.kind == E::Add ? b.CreateFAdd(v, number(e.s[i])) : b.CreateFMul(v, number(e.s[i]));
        return v;
      }
      default: return b.CreateSIToFP(integer(e), f64);
    }
  }
  Value* integer(const analysis::Expr& e) {
    using E = analysis::Expr;
    auto fold = [&](auto combine) {
      Value* v = integer(e.s[0]);
      for (size_t i = 1; i < e.s.size(); i++) v = combine(v, integer(e.s[i]));
      return v;
    };
    auto intrinsic = [&](Intrinsic::ID id) { return fold([&](Value* x, Value* y) { return b.CreateBinaryIntrinsic(id, x, y); }); };
    // Division by zero cannot be meant, but must not trap.
    auto divisor = [&](Value* y) { return b.CreateSelect(b.CreateICmpSGT(y, b.getInt64(0)), y, b.getInt64(1)); };
    Type *i64 = b.getInt64Ty(), *narrow = b.getIntNTy(e.bits ? e.bits : 64);
    switch (e.kind) {
      case E::Const: return b.getInt64(uint64_t(e.c));
      case E::Sym: return symbol(int(e.c));
      case E::Add: return fold([&](Value* x, Value* y) { return b.CreateAdd(x, y); });
      case E::Mul: return fold([&](Value* x, Value* y) { return b.CreateMul(x, y); });
      case E::SExt: return b.CreateSExt(b.CreateTrunc(integer(e.s[0]), narrow), i64);
      case E::ZExt: case E::Trunc: return b.CreateZExt(b.CreateTrunc(integer(e.s[0]), narrow), i64);
      case E::SMax: return intrinsic(Intrinsic::smax);
      case E::SMin: return intrinsic(Intrinsic::smin);
      case E::UMax: return intrinsic(Intrinsic::umax);
      case E::UMin: return intrinsic(Intrinsic::umin);
      case E::UDiv: return fold([&](Value* x, Value* y) { return b.CreateUDiv(x, divisor(y)); });
      case E::SDiv: return fold([&](Value* x, Value* y) { return b.CreateSDiv(x, divisor(y)); });
      case E::Loop: case E::Unknown: break;
    }
    refuse("internal error: cost expression");
  }
};

}  // namespace

Function* EntryBuilder::inlined(const TileSet& tiles, const analysis::KernelSummary& summary) {
  if (tiles.context_bytes || tiles.combine || !info_.globals.empty() || !computable(summary.cost)) return nullptr;
  for (const jit::Guard& g : kernel_.guards) {
    if (g.kind == jit::Guard::NoAlias || g.kind == jit::Guard::OrderFree) return nullptr;  // cannot be checked here
  }
  Function* f = start("inline", i32_, {ptr_, ptr_});
  Value *args = f->getArg(0), *plan = f->getArg(1), *worker = worker_;
  worker_ = nullptr;
  LLVMContext& ctx = m_.getContext();
  Type* i8 = b_.getInt8Ty();

  // A launch record and a parameter block of our own.
  AllocaInst* launch = entry_alloca(b_, ArrayType::get(i8, sizeof(GwLaunch)), "launch", 64);
  AllocaInst* params = entry_alloca(b_, ArrayType::get(i8, std::max(64u, info_.param_bytes)), "params", 64);
  launch_ = launch, params_ = params;
  auto at = [&](Value* base, uint64_t offset) { return b_.CreateConstInBoundsGEP1_64(i8, base, offset); };
  for (size_t p = 0; p < info_.params.size(); p++) {
    const ParamInfo& i = info_.params[p];
    b_.CreateMemCpy(at(params, i.offset), Align(1), b_.CreateLoad(ptr_, b_.CreateConstInBoundsGEP1_64(ptr_, args, p)), Align(1), i.size);
  }
  constexpr uint64_t kGrid[3] = {8, 12, 24}, kBlock[3] = {16, 20, 28};  // in gwFastPlan
  static_assert(offsetof(gwFastPlan, grid_xy) == 8 && offsetof(gwFastPlan, block_xy) == 16 && offsetof(gwFastPlan, grid_z) == 24 && offsetof(gwFastPlan, block_z) == 28);
  Value *grid[3], *block[3], *extent[3], *threads = ConstantFP::get(b_.getDoubleTy(), 1);
  for (int a = 0; a < 3; a++) {
    grid[a] = b_.CreateLoad(i32_, at(plan, kGrid[a]));
    block[a] = b_.CreateLoad(i32_, at(plan, kBlock[a]));
    b_.CreateStore(grid[a], at(launch, offsetof(GwLaunch, grid) + 4 * a));
    b_.CreateStore(block[a], at(launch, offsetof(GwLaunch, block) + 4 * a));
    extent[a] = b_.CreateMul(b_.CreateZExt(grid[a], i64_), b_.CreateZExt(block[a], i64_));
    threads = b_.CreateFMul(threads, b_.CreateUIToFP(extent[a], b_.getDoubleTy()));
  }
  b_.CreateStore(b_.getInt32(info_.static_shared), at(launch, offsetof(GwLaunch, shared_bytes)));
  b_.CreateStore(b_.getInt32((info_.static_shared + 15) & ~15u), at(launch, offsetof(GwLaunch, dynamic_shared)));
  b_.CreateStore(b_.getInt32(0), at(launch, offsetof(GwLaunch, flags)));
  b_.CreateStore(b_.getInt64(0), at(launch, offsetof(GwLaunch, grid_id)));

  auto slot = [&](int n) -> Value* {  // zero-extended
    const Slot& s = info_.slots[n];
    return b_.CreateZExt(b_.CreateLoad(b_.getIntNTy(8 * s.size), at(params, s.offset)), i64_);
  };
  // Everything that has to hold before the first side effect.
  Value* fits = b_.getTrue();
  auto need = [&](Value* v) { fits = b_.CreateAnd(fits, v); };
  for (int a = 0; a < 3; a++) {
    if (spec_.grid[a]) need(b_.CreateICmpEQ(grid[a], b_.getInt32(spec_.grid[a])));
    if (spec_.block[a]) need(b_.CreateICmpEQ(block[a], b_.getInt32(spec_.block[a])));
  }
  for (const jit::Guard& g : kernel_.guards) {
    switch (g.kind) {
      case jit::Guard::SlotEquals: need(b_.CreateICmpEQ(slot(g.a), b_.getInt64(g.value))); break;
      case jit::Guard::SlotAligned: need(b_.CreateICmpEQ(b_.CreateURem(slot(g.a), b_.getInt64(g.value)), b_.getInt64(0))); break;
      case jit::Guard::GridAtMost: need(b_.CreateICmpULE(extent[g.a], b_.getInt64(g.value))); break;
      case jit::Guard::SlotInRange: {
        Value* v = b_.CreateSExt(b_.CreateTrunc(slot(g.a), b_.getIntNTy(8 * info_.slots[g.a].size)), i64_);
        need(b_.CreateAnd(b_.CreateICmpSGE(v, b_.getInt64(g.value)), b_.CreateICmpSLE(v, b_.getInt64(g.value2))));
        break;
      }
      default: break;
    }
  }
  const int slots = int(info_.slots.size());
  auto symbol = [&](int n) -> Value* {
    if (n < slots) return slot(n);
    const int k = n - slots;
    if (k >= analysis::kNtid && k < analysis::kNtid + 3) return b_.CreateZExt(block[k - analysis::kNtid], i64_);
    if (k >= analysis::kNctaid && k < analysis::kNctaid + 3) return b_.CreateZExt(grid[k - analysis::kNctaid], i64_);
    if (k == analysis::kDynShared) return b_.getInt64((info_.static_shared + 15) & ~15u);
    // A cost that depends on the position: count the last thread, whose loops are as long as any for costs that grow.
    if (k >= analysis::kGid && k < analysis::kGid + 3) return b_.CreateSub(extent[k - analysis::kGid], b_.getInt64(1));
    if (k >= analysis::kTid && k < analysis::kTid + 3) return b_.CreateSub(b_.CreateZExt(block[k - analysis::kTid], i64_), b_.getInt64(1));
    return b_.CreateSub(b_.CreateZExt(grid[k - analysis::kCtaid], i64_), b_.getInt64(1));
  };
  Value* cost = b_.CreateFMul(threads, CostExpr{b_, symbol}.number(summary.cost));
  need(b_.CreateFCmpOLE(cost, ConstantFP::get(b_.getDoubleTy(), spec_.inline_budget)));

  auto *run = BasicBlock::Create(ctx, "run", f), *decline = BasicBlock::Create(ctx, "decline", f);
  b_.CreateCondBr(fits, run, decline);
  b_.SetInsertPoint(decline);
  b_.CreateRet(b_.getInt32(0));
  b_.SetInsertPoint(run);

  // The caller's MXCSR belongs to the user: keep the exception flags out of it, too.
  AllocaInst *theirs = entry_alloca(b_, i32_, "mxcsr"), *ours = entry_alloca(b_, i32_, "mode");
  const uint32_t mode = info_.mxcsr(spec_.contract);
  auto load_mode = [&](AllocaInst* from) { b_.CreateIntrinsic(Intrinsic::x86_sse_ldmxcsr, {}, {from}); };
  Value* differs = nullptr;
  if (kernel_.has_fp) {
    b_.CreateIntrinsic(Intrinsic::x86_sse_stmxcsr, {}, {theirs});
    b_.CreateStore(b_.getInt32(mode), ours);
    differs = b_.CreateICmpNE(b_.CreateAnd(b_.CreateLoad(i32_, theirs), b_.getInt32(0xFFC0)), b_.getInt32(mode));
    if_then(b_, differs, [&] { load_mode(ours); });
  }
  Loop range[3];
  for (int a = 0; a < 3; a++) range[a] = {b_.getInt64(0), extent[a]};
  pieces(range, [&](Loop part[3]) {
    grid_loops(tiles, part, [&](ArrayRef<Value*> pos, Value* count, Value* rows, bool full) {
      tile(full ? tiles.full : tiles.masked, nullptr, nullptr, nullptr, pos, {}, nullptr, count, rows);
    });
  });
  if (kernel_.has_fp) if_then(b_, differs, [&] { load_mode(theirs); });
  b_.CreateRet(b_.getInt32(1));
  worker_ = worker;
  return f;
}

// ---- lists of threads ------------------------------------------------------------------------------------------------------------------------------------------

Function* EntryBuilder::threads(const TileSet& tiles) {
  Function* f = start("threads", b_.getVoidTy(), {ptr_, ptr_, ptr_, i64_});
  launch_ = f->getArg(0), worker_ = f->getArg(1);
  params_ = field(launch_, offsetof(GwLaunch, params), ptr_, "params");
  const int width = tiles.config.width();
  AllocaInst* ids = entry_alloca(b_, ArrayType::get(i32_, 3 * width), "ids", 64);
  Value* context = tiles.context_bytes ? field(worker_, offsetof(WorkerCtx, frame), ptr_, "frame") : nullptr;
  Value *block[3], *grid[2];
  for (int a = 0; a < 3; a++) block[a] = b_.CreateZExt(block_size(a), i64_);
  for (int a = 0; a < 2; a++) grid[a] = b_.CreateZExt(field(launch_, offsetof(GwLaunch, grid) + 4 * a, i32_, "nctaid"), i64_);
  Value* per_block = b_.CreateMul(block[0], b_.CreateMul(block[1], block[2]));
  Value *zero = b_.getInt64(0), *one = b_.getInt64(1), *n = f->getArg(3);
  for_range(b_, zero, n, b_.getInt64(width), "tile", [&](Value* at) {
    Value* count = b_.CreateBinaryIntrinsic(Intrinsic::umin, b_.CreateSub(n, at), b_.getInt64(width));
    for_range(b_, zero, count, one, "thread", [&](Value* k) {
      Value* linear = b_.CreateLoad(i64_, b_.CreateGEP(i64_, f->getArg(2), b_.CreateAdd(at, k)));
      Value *b = b_.CreateUDiv(linear, per_block), *t = b_.CreateURem(linear, per_block);
      Value *t_row = b_.CreateUDiv(t, block[0]), *b_row = b_.CreateUDiv(b, grid[0]);
      Value* id[3] = {b_.CreateAdd(b_.CreateURem(t, block[0]), b_.CreateMul(b_.CreateURem(b, grid[0]), block[0])),
                      b_.CreateAdd(b_.CreateURem(t_row, block[1]), b_.CreateMul(b_.CreateURem(b_row, grid[1]), block[1])),
                      b_.CreateAdd(b_.CreateUDiv(t_row, block[1]), b_.CreateMul(b_.CreateUDiv(b_row, grid[1]), block[2]))};
      for (int a = 0; a < 3; a++) {
        b_.CreateStore(b_.CreateTrunc(id[a], i32_), b_.CreateGEP(i32_, ids, b_.CreateAdd(k, b_.getInt64(a * width))));
      }
    });
    tile(tiles.masked, context, ids, nullptr, {}, {}, nullptr, count, one);
  });
  b_.CreateRetVoid();
  return f;
}

// ---- one block after the other ------------------------------------------------------------------------------------------------------------------------------------

static int tiles_along(const TileConfig& t, int axis) {
  const int step = axis == t.axis ? t.width() : axis == t.row_axis ? t.rows : 1;
  return (int(t.block[axis]) + step - 1) / step;
}
static bool known(const Dim3& d) { return d.x && d.y && d.z; }
static int constant_tile_count(const TileConfig& t) {
  if (t.whole_block) return 1;
  if (t.space == Space::Linear) return (int(t.block.x * t.block.y * t.block.z) + t.width() - 1) / t.width();
  return tiles_along(t, 0) * tiles_along(t, 1) * tiles_along(t, 2);
}

// Warp operations of one-thread tiles exchange their operands through the header.
static bool has_point(const TileSet& tiles, SuspendPoint::Kind kind) {
  return any_of(tiles.suspend.points, [&](const SuspendPoint& p) { return p.kind == kind; });
}
static uint64_t header_bytes(const TileSet& tiles) { return has_point(tiles, SuspendPoint::Warp) ? kFullHeader : kShortHeader; }

void EntryBuilder::frame_size(const TileSet& tiles, uint32_t* fixed, uint32_t* per_block_thread) {
  *fixed = uint32_t(header_bytes(tiles)), *per_block_thread = 0;
  const bool waits = !tiles.suspend.points.empty();
  if (!waits) {
    *fixed += uint32_t(tiles.context_bytes);  // one tile after the other
  } else if (known(tiles.config.block) || tiles.config.whole_block) {
    const uint64_t n = constant_tile_count(tiles.config);
    *fixed += uint32_t(alignTo(4 * n, 64) + n * tiles.context_bytes);
  } else {
    *fixed += 64;
    *per_block_thread = uint32_t(4 + tiles.context_bytes);  // never more tiles than threads
  }
}

Value* EntryBuilder::tile_count(const TileSet& tiles) {
  const TileConfig& t = tiles.config;
  if (known(t.block) || t.whole_block) return b_.getInt32(constant_tile_count(t));
  Value* all = b_.getInt32(1);
  for (int a = 0; a < 3; a++) all = b_.CreateMul(all, block_size(a));
  return all;  // an upper bound
}

void EntryBuilder::block_loops(const TileSet& tiles, TileBody body) {
  const TileConfig& t = tiles.config;
  Value *zero = b_.getInt32(0), *one = b_.getInt32(1), *width = b_.getInt32(t.width());
  auto rest = [&](Value* n, Value* at, Value* step) { return b_.CreateBinaryIntrinsic(Intrinsic::smin, b_.CreateSub(n, at), step); };
  if (t.whole_block && t.space == Space::Linear) {
    body(zero, {zero, zero, zero}, b_.getInt32(t.block.x * t.block.y * t.block.z), one);
    return;
  }
  if (t.whole_block) {
    const int u = t.axis == 0 ? 1 : 0;
    body(zero, {zero, zero, zero}, b_.getInt32(t.block[t.axis]), b_.getInt32(t.block[u] * t.block[3 - t.axis - u]));
    return;
  }
  AllocaInst* number = entry_alloca(b_, i32_, "number");
  b_.CreateStore(zero, number);
  auto next = [&] {
    Value* n = b_.CreateLoad(i32_, number);
    b_.CreateStore(b_.CreateAdd(n, one), number);
    return n;
  };
  if (t.space == Space::Linear) {
    Value* n = b_.CreateMul(block_size(0), b_.CreateMul(block_size(1), block_size(2)));
    for_range(b_, zero, n, width, "warp", [&](Value* at) { body(next(), {at, zero, zero}, rest(n, at, width), one); });
    return;
  }
  // Threads in ascending order as far as the shape of the tile allows.
  const int v = t.axis, r = t.rows > 1 ? t.row_axis : v == 0 ? 1 : 0, o = 3 - v - r;
  Value* rows = b_.getInt32(t.rows);
  Value* pos[3];
  for_range(b_, zero, block_size(o), one, "outer", [&](Value* at_o) {
    for_range(b_, zero, block_size(r), rows, "row", [&](Value* at_r) {
      for_range(b_, zero, block_size(v), width, "tile", [&](Value* at) {
        pos[o] = at_o, pos[r] = at_r, pos[v] = at;
        body(next(), pos, rest(block_size(v), at, width), rest(block_size(r), at_r, rows));
      });
    });
  });
}

// The tile function for one state only.
Function* EntryBuilder::specialise(Function* f, int state) {
  if (!f) return nullptr;
  ValueToValueMapTy map;
  Function* c = CloneFunction(f, map);
  c->setName(f->getName() + "." + Twine(state));
  c->getArg(kStateArg)->replaceAllUsesWith(b_.getInt32(state));
  passes_.run(*c, [](FunctionPassManager& p) { p.addPass(SimplifyCFGPass()); p.addPass(ADCEPass()); });
  return c;
}

void EntryBuilder::fail() {
  auto trap = m_.getOrInsertFunction("gw_rt_trap", FunctionType::get(b_.getVoidTy(), {ptr_, ptr_, i32_, i64_}, false));
  b_.CreateCall(trap, {launch_, worker_, b_.getInt32(GW_ERROR_LAUNCH_FAILURE), b_.getInt64(0)});
}

// The masked function unless the tile is full; both exist unless one of them can do everything.
static Value* is_full(Builder& b, const TileConfig& t, Value* count, Value* rows) {
  Value* full = b.CreateICmpEQ(count, b.getInt32(t.width()));
  return t.rows == 1 ? full : b.CreateAnd(full, b.CreateICmpEQ(rows, b.getInt32(t.rows)));
}

void EntryBuilder::run_block(const TileSet& tiles, const Block& k) {
  if (has_point(tiles, SuspendPoint::Warp) || has_point(tiles, SuspendPoint::Yield)) return run_single_threads(tiles, k);
  if (!tiles.suspend.points.empty()) {
    for (uint64_t at : {offsetof(BlockHeader, yes), offsetof(BlockHeader, arrived)}) {
      b_.CreateStore(b_.getInt32(0), b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), k.frame.header, at));
    }
    return rounds(tiles, k, [&](RoundBody body) {
      block_loops(tiles, [&](Value* number, ArrayRef<Value*> pos, Value* count, Value* rows) { body(number, pos, count, rows, false); });
    });
  }
  block_loops(tiles, [&](Value*, ArrayRef<Value*> pos, Value* count, Value* rows) {
    auto run = [&](Function* f) { tile(f, k.frame.contexts, k.frame.header, nullptr, pos, k.index, k.shared, count, rows); };
    if (!tiles.full || !tiles.masked) return run(tiles.full ? tiles.full : tiles.masked);
    if_else(b_, is_full(b_, tiles.config, count, rows), [&] { run(tiles.full); }, [&] { run(tiles.masked); });
  });
}

// Hands out the reduction of the barrier that opens, and starts the next one.
void EntryBuilder::open_barrier(const Block& k) {
  auto at = [&](uint64_t offset) { return b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), k.frame.header, offset); };
  for (auto [from, to] : {std::pair(offsetof(BlockHeader, yes), offsetof(BlockHeader, last_yes)),
                          std::pair(offsetof(BlockHeader, arrived), offsetof(BlockHeader, last_arrived))}) {
    b_.CreateStore(b_.CreateLoad(i32_, at(from)), at(to));
    b_.CreateStore(b_.getInt32(0), at(from));
  }
}

// Every tile that has not finished runs to its next barrier or the end of its strip. When all have come there, the next round begins. Threads that have returned do
// not count.
void EntryBuilder::rounds(const TileSet& tiles, const Block& k, function_ref<void(RoundBody)> each) {
  const auto& points = tiles.suspend.points;
  const bool in_block = tiles.config.space != Space::Grid;
  // All tiles are in the same state unless copies of one barrier exist. One loop over the tiles per state, with code for that state only.
  AllocaInst* waiting = entry_alloca(b_, i32_, "waiting");  // state of the tiles that wait; -1 if they wait at different barriers
  auto round = [&](int state) {
    Function *full = specialise(tiles.full, state), *masked = specialise(tiles.masked, state);
    b_.CreateStore(b_.getInt32(0), waiting);
    each([&](Value* number, ArrayRef<Value*> pos, Value* count, Value* rows, bool known_full) {
      Value* slot = b_.CreateGEP(i32_, k.frame.states, b_.CreateZExt(number, i64_));
      Value* context = b_.CreateGEP(b_.getInt8Ty(), k.frame.contexts, b_.CreateMul(b_.CreateZExt(number, i64_), b_.getInt64(tiles.context_bytes)));
      auto run = [&](Function* f) {
        Value* s = tile(f, context, k.frame.header, b_.getInt32(state), pos, in_block ? ArrayRef<Value*>(k.index) : ArrayRef<Value*>(), k.shared, count,
                        rows);
        b_.CreateStore(s, slot);
        Value *seen = b_.CreateLoad(i32_, waiting), *none = b_.getInt32(0);
        Value* fits = b_.CreateOr(b_.CreateICmpEQ(s, none), b_.CreateOr(b_.CreateICmpEQ(seen, none), b_.CreateICmpEQ(seen, s)));
        b_.CreateStore(b_.CreateSelect(fits, b_.CreateOr(seen, s), b_.getInt32(-1)), waiting);
      };
      auto any = [&] {
        if (!in_block) return run(known_full ? full : masked);
        if (!full || !masked) return run(full ? full : masked);
        if_else(b_, is_full(b_, tiles.config, count, rows), [&] { run(full); }, [&] { run(masked); });
      };
      if (state == 0) any();
      else if_then(b_, b_.CreateICmpNE(b_.CreateLoad(i32_, slot), b_.getInt32(0)), any);
    });
  };
  round(0);
  Function* f = b_.GetInsertBlock()->getParent();
  LLVMContext& ctx = m_.getContext();
  auto *next = BasicBlock::Create(ctx, "next", f), *done = BasicBlock::Create(ctx, "block.end", f), *stuck = BasicBlock::Create(ctx, "stuck", f);
  b_.CreateBr(next);
  b_.SetInsertPoint(next);
  Value* state = b_.CreateLoad(i32_, waiting);
  if (in_block) open_barrier(k);
  SwitchInst* choose = b_.CreateSwitch(state, stuck, unsigned(points.size() + 1));
  choose->addCase(b_.getInt32(0), done);
  for (size_t p = 1; p <= points.size(); p++) {
    auto* bb = BasicBlock::Create(ctx, "state", f);
    choose->addCase(b_.getInt32(uint32_t(p)), bb);
    b_.SetInsertPoint(bb);
    round(int(p));
    b_.CreateBr(next);
  }
  b_.SetInsertPoint(stuck);
  fail();
  b_.CreateBr(done);
  b_.SetInsertPoint(done);
}

// Tiles of one thread that also wait inside a warp, or for each other in loops. States differ from thread to thread.
//
//   repeat:  warp by warp:  run the threads that may go on: all at the start; later those in loops, and those at the barrier that has just been opened
//                           while threads wait at warp operations, those at the first such place in the program go on together
//            if some threads are still in loops: gw_rt_spin
//            else if threads wait at a barrier: open it
//
// Warps come one after the other because their threads exchange operands through the one header.
void EntryBuilder::run_single_threads(const TileSet& tiles, const Block& k) {
  const auto& points = tiles.suspend.points;
  Value *zero = b_.getInt32(0), *one = b_.getInt32(1), *nowhere = b_.getInt32(~0u);
  Value* threads = b_.CreateMul(block_size(0), b_.CreateMul(block_size(1), block_size(2)));
  auto header = [&](uint64_t offset) { return b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), k.frame.header, offset); };
  auto state_of = [&](Value* t) { return b_.CreateGEP(i32_, k.frame.states, b_.CreateZExt(t, i64_)); };
  auto run = [&](Value* t) {
    Value* row = b_.CreateUDiv(t, block_size(0));
    Value* pos[3] = {b_.CreateURem(t, block_size(0)), b_.CreateURem(row, block_size(1)), b_.CreateUDiv(row, block_size(1))};
    Value* context = b_.CreateGEP(b_.getInt8Ty(), k.frame.contexts, b_.CreateMul(b_.CreateZExt(t, i64_), b_.getInt64(tiles.context_bytes)));
    b_.CreateStore(tile(tiles.full, context, k.frame.header, b_.CreateLoad(i32_, state_of(t)), pos, k.index, k.shared, one, one), state_of(t));
  };
  auto each_thread = [&](Value* first, Value* end, function_ref<void(Value*, Value*)> body) {
    for_range(b_, first, end, one, "thread", [&](Value* t) { body(t, b_.CreateLoad(i32_, state_of(t))); });
  };
  // Is the state one of a kind?
  auto is = [&](Value* state, SuspendPoint::Kind kind) {
    Value* v = b_.getFalse();
    for (size_t p = 0; p < points.size(); p++) if (points[p].kind == kind) v = b_.CreateOr(v, b_.CreateICmpEQ(state, b_.getInt32(uint32_t(p + 1))));
    return v;
  };

  AllocaInst *open = entry_alloca(b_, i32_, "open");  // state that may go on; 0 at the start, `nowhere` if only loops do
  AllocaInst *looping = entry_alloca(b_, i32_, "looping"), *barrier = entry_alloca(b_, i32_, "barrier"), *group = entry_alloca(b_, i32_, "group"),
             *members = entry_alloca(b_, i32_, "members"), *started = entry_alloca(b_, i32_, "started");
  for (uint64_t at : {offsetof(BlockHeader, yes), offsetof(BlockHeader, arrived), offsetof(BlockHeader, next_yes_bits)}) b_.CreateStore(zero, header(at));
  each_thread(zero, threads, [&](Value* t, Value*) { b_.CreateStore(zero, state_of(t)); });
  b_.CreateStore(zero, open);
  b_.CreateStore(zero, started);

  // The threads at the first warp operation of the program that somebody waits at take part in it together. False if nobody waits.
  auto run_group = [&](Value* first, Value* end) -> Value* {
    b_.CreateStore(nowhere, group);
    each_thread(first, end, [&](Value*, Value* s) {
      Value* old = b_.CreateLoad(i32_, group);
      b_.CreateStore(b_.CreateSelect(is(s, SuspendPoint::Warp), b_.CreateBinaryIntrinsic(Intrinsic::umin, old, s), old), group);
    });
    Value* chosen = b_.CreateLoad(i32_, group);
    Value* found = b_.CreateICmpNE(chosen, nowhere);
    if_then(b_, found, [&] {
      b_.CreateStore(zero, members);
      each_thread(first, end, [&](Value* t, Value* s) {
        Value* bit = b_.CreateShl(one, b_.CreateSub(t, first));
        b_.CreateStore(b_.CreateOr(b_.CreateLoad(i32_, members), b_.CreateSelect(b_.CreateICmpEQ(s, chosen), bit, zero)), members);
      });
      Value* who = b_.CreateLoad(i32_, members);
      b_.CreateStore(who, header(offsetof(BlockHeader, members)));
      b_.CreateStore(b_.CreateLoad(i32_, header(offsetof(BlockHeader, next_yes_bits))), header(offsetof(BlockHeader, yes_bits)));
      b_.CreateMemCpy(header(offsetof(BlockHeader, given)), Align(8), header(offsetof(BlockHeader, next_given)), Align(8), sizeof(BlockHeader::given));
      each_thread(first, end, [&](Value* t, Value*) {
        if_then(b_, b_.CreateICmpNE(b_.CreateAnd(who, b_.CreateShl(one, b_.CreateSub(t, first))), zero), [&] { run(t); });
      });
    });
    return found;
  };

  do_while(b_, "round", [&] {
    Value *may_go = b_.CreateLoad(i32_, open), *first_round = b_.CreateICmpEQ(b_.CreateLoad(i32_, started), zero);
    b_.CreateStore(one, started);
    for_range(b_, zero, threads, b_.getInt32(32), "warp", [&](Value* first) {
      Value* end = b_.CreateBinaryIntrinsic(Intrinsic::umin, b_.CreateAdd(first, b_.getInt32(32)), threads);
      each_thread(first, end, [&](Value* t, Value* s) {
        Value* released = b_.CreateAnd(b_.CreateICmpNE(s, zero), b_.CreateICmpEQ(s, may_go));
        if_then(b_, b_.CreateOr(first_round, b_.CreateOr(released, is(s, SuspendPoint::Yield))), [&] { run(t); });
      });
      if (has_point(tiles, SuspendPoint::Warp)) do_while(b_, "groups", [&] { return run_group(first, end); });
    });
    // Everyone has returned, loops, or waits at a barrier: at the same one, or nobody can ever go on.
    b_.CreateStore(zero, looping);
    b_.CreateStore(zero, barrier);
    each_thread(zero, threads, [&](Value*, Value* s) {
      Value* loops = is(s, SuspendPoint::Yield);
      b_.CreateStore(b_.CreateOr(b_.CreateLoad(i32_, looping), b_.CreateZExt(loops, i32_)), looping);
      Value* seen = b_.CreateLoad(i32_, barrier);
      Value* no_news = b_.CreateOr(loops, b_.CreateOr(b_.CreateICmpEQ(s, zero), b_.CreateICmpEQ(s, seen)));
      Value* now = b_.CreateSelect(b_.CreateICmpEQ(seen, zero), s, nowhere);
      b_.CreateStore(b_.CreateSelect(no_news, seen, now), barrier);
    });
    Value *loops = b_.CreateICmpNE(b_.CreateLoad(i32_, looping), zero), *at = b_.CreateLoad(i32_, barrier);
    Value* stuck = b_.CreateAnd(b_.CreateNot(loops), b_.CreateICmpEQ(at, nowhere));
    if_then(b_, loops, [&] {
      auto spin = m_.getOrInsertFunction("gw_rt_spin", FunctionType::get(b_.getVoidTy(), {ptr_, ptr_}, false));
      b_.CreateCall(spin, {launch_, worker_});
    });
    if (has_point(tiles, SuspendPoint::Barrier)) {
      if_then(b_, stuck, [&] { fail(); });
      if_then(b_, b_.CreateNot(loops), [&] { open_barrier(k); });
    }
    b_.CreateStore(b_.CreateSelect(loops, nowhere, at), open);
    return b_.CreateAnd(b_.CreateNot(stuck), b_.CreateOr(loops, b_.CreateICmpNE(at, zero)));
  });
}

Function* EntryBuilder::blocks(const TileSet& tiles, bool log) {
  Function* f = start(log ? "log_blocks" : "blocks", b_.getVoidTy(), {ptr_, ptr_, i64_, i64_});
  launch_ = f->getArg(0), worker_ = f->getArg(1);
  params_ = field(launch_, offsetof(GwLaunch, params), ptr_, "params");
  Block k;
  k.shared = field(worker_, offsetof(WorkerCtx, shared), ptr_, "shared");
  k.frame.header = field(worker_, offsetof(WorkerCtx, frame), ptr_, "frame");
  k.frame.states = b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), k.frame.header, header_bytes(tiles));
  if (tiles.suspend.points.empty()) {
    k.frame.contexts = k.frame.states;
  } else {
    Value* bytes = b_.CreateAnd(b_.CreateAdd(b_.CreateMul(b_.CreateZExt(tile_count(tiles), i64_), b_.getInt64(4)), b_.getInt64(63)), b_.getInt64(~63ull));
    k.frame.contexts = b_.CreateGEP(b_.getInt8Ty(), k.frame.states, bytes);
  }
  Value* grid[2];
  for (int a = 0; a < 2; a++) grid[a] = b_.CreateZExt(field(launch_, offsetof(GwLaunch, grid) + 4 * a, i32_, "nctaid"), i64_);
  for_range(b_, f->getArg(2), f->getArg(3), b_.getInt64(1), "block", [&](Value* b) {
    Value* row = b_.CreateUDiv(b, grid[0]);
    k.index[0] = b_.CreateURem(b, grid[0]);
    k.index[1] = b_.CreateURem(row, grid[1]);
    k.index[2] = b_.CreateUDiv(row, grid[1]);
    if (log) {
      b_.CreateStore(b_.CreateTrunc(b_.CreateSub(b, f->getArg(2)), i32_),
                     b_.CreateConstInBoundsGEP1_64(b_.getInt8Ty(), k.frame.header, offsetof(BlockHeader, relative_block)));
    }
    run_block(tiles, k);
  });
  b_.CreateRetVoid();
  return f;
}

}  // namespace gw::vec
