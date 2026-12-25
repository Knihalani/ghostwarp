#include "timetile/row_code.h"

#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/Intrinsics.h>
#include <llvm/IR/Module.h>

#include <array>
#include <cmath>
#include <cstddef>

#include "jit/canonical.h"
#include "timetile/stencil.h"

namespace gw::timetile {
namespace {

using llvm::Value;
using Node = StencilNode;

// ---- linear formulas --------------------------------------------------------------------------------------------------------

// What a node is made of. A formula is linear if its result is Cells: sums of cells times factors.
enum class Kind : uint8_t { Factor /* no cell in it */, Cells, Other };

std::vector<Kind> kinds_of(const Stencil& s) {
  std::vector<Kind> kind;
  for (const Node& n : s.nodes) {
    const auto is = [&](int a, Kind k) { return kind[size_t(n.arg[a])] == k; };
    const auto product = [&] { return (is(0, Kind::Factor) && is(1, Kind::Cells)) || (is(0, Kind::Cells) && is(1, Kind::Factor)); };
    bool factor = n.op != Node::Cell && n.op != Node::Source, cells = false;
    for (int32_t a : n.arg) if (a >= 0) factor &= kind[size_t(a)] == Kind::Factor;
    switch (n.op) {
      case Node::Cell: cells = true; break;
      case Node::Neg: cells = is(0, Kind::Cells); break;
      case Node::Add: case Node::Sub: cells = is(0, Kind::Cells) && is(1, Kind::Cells); break;
      case Node::Mul: cells = product(); break;
      case Node::Fma: cells = product() && is(2, Kind::Cells); break;
      default: break;
    }
    kind.push_back(factor ? Kind::Factor : cells ? Kind::Cells : Kind::Other);
  }
  return kind;
}

bool is_linear(const Stencil& s) {
  // Factors are calculated like in the plain code: only operations that need no help from PTX rules.
  for (const Node& n : s.nodes) if (n.op == Node::Min || n.op == Node::Max || n.op == Node::Select) return false;
  return kinds_of(s).back() == Kind::Cells;
}

// ---- arithmetic -------------------------------------------------------------------------------------------------------------

// Products of a factor k and a value x that is stored multiplied by 2^64. Such values are multiples of the smallest denormal times 2^64, the grid, and as long as
// a result is at least kTiny, the smallest normal number times 2^64, ordinary rounding is right. Sums below that are exact. Products below it have to be rounded to
// the grid, to even, once.
class Lifted {
 public:
  explicit Lifted(llvm::IRBuilder<>& b) : b_(b), type_(llvm::FixedVectorType::get(b.getFloatTy(), kLanes)), tiny_(llvm::ConstantFP::get(type_, 0x1p-62)) {}

  // k * x + c; c may be null.
  Value* multiply_add(Value* k, Value* x, Value* c) {
    Value* r = c ? fma(k, x, c) : b_.CreateFMul(k, x);
    Value* tiny = b_.CreateAnd(b_.CreateFCmpOLT(magnitude(r), tiny_), b_.CreateFCmpONE(r, llvm::Constant::getNullValue(type_)));
    llvm::Function* f = b_.GetInsertBlock()->getParent();
    auto* fix = llvm::BasicBlock::Create(b_.getContext(), "tiny", f);
    auto* join = llvm::BasicBlock::Create(b_.getContext(), "join", f);
    llvm::BasicBlock* from = b_.GetInsertBlock();
    b_.CreateCondBr(b_.CreateICmpNE(b_.CreateBitCast(tiny, b_.getInt16Ty()), b_.getInt16(0)), fix, join);
    b_.SetInsertPoint(fix);
    Value* rounded = with_sign_of(c ? round_sum(k, x, c, r) : round_product(k, x, r), r);
    rounded = b_.CreateSelect(tiny, rounded, r);
    b_.CreateBr(join);
    b_.SetInsertPoint(join);
    auto* result = b_.CreatePHI(type_, 2);
    result->addIncoming(r, from);
    result->addIncoming(rounded, fix);
    return result;
  }

 private:
  Value* fma(Value* x, Value* y, Value* z) { return b_.CreateIntrinsic(llvm::Intrinsic::fma, {type_}, {x, y, z}); }
  Value* magnitude(Value* v) { return b_.CreateUnaryIntrinsic(llvm::Intrinsic::fabs, v); }
  Value* with_sign_of(Value* v, Value* sign) { return b_.CreateBinaryIntrinsic(llvm::Intrinsic::copysign, v, sign); }

  // With T = +-kTiny, of the sign of the result, k x + T lies in [kTiny, 2 kTiny], where the spacing of floats is the grid. T is subtracted without error.
  Value* round_product(Value* k, Value* x, Value* r) {
    Value* t = with_sign_of(tiny_, r);
    return b_.CreateFSub(fma(k, x, t), t);
  }

  // The same with c, if c + T is exact. Two cases need more care; p + rest = k x exactly:
  //   |p| >= kTiny: p and c nearly cancel. p + c and p + c + T are exact, and adding `rest` rounds once.
  //   |c| >= kTiny > |p|: c has the sign of the result and is less than 2 kTiny. With -2 T in the place of T the addend is exact again.
  Value* round_sum(Value* k, Value* x, Value* c, Value* r) {
    Value* t = with_sign_of(tiny_, r);
    Value* p = b_.CreateFMul(k, x);
    Value* rest = fma(k, x, b_.CreateFNeg(p));
    Value* cancelling = b_.CreateFSub(b_.CreateFAdd(b_.CreateFAdd(b_.CreateFAdd(p, c), t), rest), t);
    Value* u = b_.CreateSelect(b_.CreateFCmpOGE(magnitude(c), tiny_), b_.CreateFMul(t, llvm::ConstantFP::get(type_, -2.0)), t);
    Value* other = b_.CreateFSub(fma(k, x, b_.CreateFAdd(c, u)), u);
    return b_.CreateSelect(b_.CreateFCmpOGE(magnitude(p), tiny_), cancelling, other);
  }

  llvm::IRBuilder<>& b_;
  llvm::Type* type_;
  llvm::Constant* tiny_;
};

// ---- row functions ----------------------------------------------------------------------------------------------------------

Value* load(llvm::IRBuilder<>& b, Value* row, Value* vector) {
  auto* type = llvm::FixedVectorType::get(b.getFloatTy(), kLanes);
  return b.CreateAlignedLoad(type, b.CreateGEP(type, row, vector), llvm::Align(64));
}

// One phase of one row function: the cells its formula reads, with those that stay in registers from column to column.
class Phase {
 public:
  Phase(const Stencil& s, bool lifted) : s_(s), radius_(s.radius), lifted_(lifted), kinds_(kinds_of(s)) {
    for (const Node& n : s.nodes) {
      if (n.op != Node::Cell) continue;
      Line& l = lines_[size_t(n.dy + radius_)];
      if (!l.used) l.lo = l.hi = n.dx;
      l.used = true;
      l.lo = std::min<int>(l.lo, n.dx);
      l.hi = std::max<int>(l.hi, n.dx);
    }
  }

  // `first`: the vector of its rows that belongs to column 0.
  void in_entry(llvm::IRBuilder<>& b, std::array<Value*, 2 * kMaxRadius + 1> rows, int first) {
    first_ = first;
    for (int d = 0; d <= 2 * radius_; d++) {
      Line& l = lines_[size_t(d)];
      l.row = rows[size_t(d)];
      if (!l.used) continue;
      // The value for dx in this column is the one for dx + 1 in the column before.
      for (int dx = l.lo; dx < l.hi; dx++) l.initial.push_back(load(b, l.row, b.getInt64(first + dx)));
    }
  }

  // The last row is being computed in the same sweep: its cell at +R is the value handed to in_loop().
  void take_last_row_from_register() {
    Line& l = lines_[size_t(2 * radius_)];
    from_register_ = l.used;
    if (l.used) l.hi = radius_;
  }

  void phis(llvm::IRBuilder<>& b, llvm::BasicBlock* entry) {
    for (Line& l : lines_) {
      for (Value* v : l.initial) {
        auto* p = b.CreatePHI(v->getType(), 2);
        p->addIncoming(v, entry);
        l.carried.push_back(p);
      }
    }
  }

  // The value of the formula in column i. `sources`: the thread's own cells of the source arrays.
  Value* in_loop(llvm::IRBuilder<>& b, Value* i, const std::vector<Value*>& uniforms, const std::vector<Value*>& sources, Value* newest) {
    for (int d = 0; d <= 2 * radius_; d++) {
      Line& l = lines_[size_t(d)];
      if (!l.used) continue;
      l.now.assign(l.carried.begin(), l.carried.end());
      const bool last = from_register_ && d == 2 * radius_;
      l.now.push_back(last ? newest : load(b, l.row, b.CreateAdd(i, b.getInt64(first_ + l.hi))));
    }
    return evaluate(b, uniforms, sources);
  }

  // latch: the block that jumps back to the start of the loop.
  void close(llvm::BasicBlock* latch) {
    for (Line& l : lines_) for (size_t k = 0; k < l.carried.size(); k++) l.carried[k]->addIncoming(l.now[k + 1], latch);
  }

 private:
  struct Line {
    bool used = false;
    int lo = 0, hi = 0;                      // dx
    Value* row = nullptr;
    std::vector<Value*> initial, now;        // for dx = lo .. hi - 1, and lo .. hi
    std::vector<llvm::PHINode*> carried;
  };

  Value* evaluate(llvm::IRBuilder<>& b, const std::vector<Value*>& uniforms, const std::vector<Value*>& sources) {
    auto* type = llvm::FixedVectorType::get(b.getFloatTy(), kLanes);
    llvm::Module* m = b.GetInsertBlock()->getModule();
    std::vector<Value*> v(s_.nodes.size());
    for (size_t k = 0; k < v.size(); k++) {
      const Node& n = s_.nodes[k];
      const auto arg = [&](int a) { return v[size_t(n.arg[a])]; };
      if (lifted_ && kinds_[k] == Kind::Cells && (n.op == Node::Mul || n.op == Node::Fma)) {
        const bool swapped = kinds_[size_t(n.arg[0])] == Kind::Cells;
        v[k] = Lifted(b).multiply_add(arg(swapped ? 1 : 0), arg(swapped ? 0 : 1), n.op == Node::Fma ? arg(2) : nullptr);
        continue;
      }
      const auto ptx = [&](const char* name) { return b.CreateCall(m->getOrInsertFunction(name, type, type, type), {arg(0), arg(1)}); };
      switch (n.op) {
        case Node::Cell: {
          const Line& l = lines_[size_t(n.dy + radius_)];
          v[k] = l.now[size_t(n.dx - l.lo)];
          break;
        }
        case Node::Source: v[k] = sources[n.slot]; break;
        case Node::Uniform: v[k] = uniforms[k]; break;
        case Node::Constant: v[k] = b.CreateVectorSplat(kLanes, llvm::ConstantFP::get(b.getContext(), llvm::APFloat(llvm::APFloat::IEEEsingle(), llvm::APInt(32, n.bits)))); break;
        case Node::Add: v[k] = b.CreateFAdd(arg(0), arg(1)); break;
        case Node::Sub: v[k] = b.CreateFSub(arg(0), arg(1)); break;
        case Node::Mul: v[k] = b.CreateFMul(arg(0), arg(1)); break;
        case Node::Div: v[k] = b.CreateFDiv(arg(0), arg(1)); break;
        case Node::Neg: v[k] = b.CreateFNeg(arg(0)); break;
        case Node::Fma: v[k] = b.CreateIntrinsic(llvm::Intrinsic::fma, {type}, {arg(0), arg(1), arg(2)}); break;
        case Node::Abs: v[k] = b.CreateUnaryIntrinsic(llvm::Intrinsic::fabs, arg(0)); break;
        case Node::Sqrt: v[k] = b.CreateUnaryIntrinsic(llvm::Intrinsic::sqrt, arg(0)); break;
        case Node::Min: v[k] = ptx("gw.fmin.f32.v16"); break;
        case Node::Max: v[k] = ptx("gw.fmax.f32.v16"); break;
        case Node::Select: v[k] = b.CreateSelect(b.CreateFCmp(llvm::CmpInst::Predicate(n.predicate), arg(0), arg(1)), arg(2), arg(3)); break;
      }
    }
    return v.back();
  }

  const Stencil& s_;
  const int radius_;
  const bool lifted_;
  const std::vector<Kind> kinds_;
  int first_ = 0;
  bool from_register_ = false;
  std::array<Line, 2 * kMaxRadius + 1> lines_;
};

void add_row_function(llvm::Module& m, const Stencil& s, const char* name, bool with_a, bool with_b, bool lifted) {
  llvm::LLVMContext& ctx = m.getContext();
  const int R = s.radius;
  auto* pointer = llvm::PointerType::getUnqual(ctx);
  auto* f = llvm::Function::Create(llvm::FunctionType::get(llvm::Type::getVoidTy(ctx), {pointer}, false), llvm::GlobalValue::ExternalLinkage, name, m);
  f->addFnAttr(llvm::Attribute::NoUnwind);
  f->addFnAttr("min-legal-vector-width", "512");
  f->addFnAttr("prefer-vector-width", "512");
  auto* entry = llvm::BasicBlock::Create(ctx, "entry", f);
  auto* loop = llvm::BasicBlock::Create(ctx, "loop", f);
  auto* done = llvm::BasicBlock::Create(ctx, "done", f);
  llvm::IRBuilder<> b(entry);
  auto* vector = llvm::FixedVectorType::get(b.getFloatTy(), kLanes);
  const auto field = [&](size_t offset, llvm::Type* type) { return b.CreateLoad(type, b.CreateConstGEP1_64(b.getInt8Ty(), f->getArg(0), offset)); };

  std::array<Value*, 2 * kMaxRadius + 1> even{}, odd{};
  for (size_t d = 0; d <= size_t(2 * R); d++) {
    even[d] = field(offsetof(RowArgs, even) + d * sizeof(float*), pointer);
    odd[d] = field(offsetof(RowArgs, odd) + d * sizeof(float*), pointer);
  }
  Value* next = field(offsetof(RowArgs, next), pointer);
  Value* in = field(offsetof(RowArgs, in), pointer);
  Value* out = field(offsetof(RowArgs, out), pointer);
  Value* uniform = field(offsetof(RowArgs, uniforms), pointer);
  Value* columns = field(offsetof(RowArgs, columns), b.getInt64Ty());
  std::vector<Value*> uniforms(s.nodes.size(), nullptr);
  for (size_t k = 0; k < s.nodes.size(); k++) {
    if (s.nodes[k].op != Node::Uniform) continue;
    uniforms[k] = b.CreateVectorSplat(kLanes, b.CreateLoad(b.getFloatTy(), b.CreateConstGEP1_64(b.getFloatTy(), uniform, s.nodes[k].slot)));
  }
  struct SourceRow { Value *a, *b, *next, *in; };
  std::vector<SourceRow> source_rows;
  for (size_t k = 0; k < s.sources.size(); k++) {
    const size_t at = offsetof(RowArgs, source) + k * sizeof(RowArgs::Source);
    source_rows.push_back({field(at + offsetof(RowArgs::Source, a), pointer), field(at + offsetof(RowArgs::Source, b), pointer), field(at + offsetof(RowArgs::Source, next), pointer),
                           field(at + offsetof(RowArgs::Source, in), pointer)});
  }
  Phase a(s, lifted), second(s, lifted);
  if (with_a) a.in_entry(b, even, 2 * R);
  if (with_a && with_b) second.take_last_row_from_register();
  if (with_b) second.in_entry(b, odd, R);
  b.CreateBr(loop);

  b.SetInsertPoint(loop);
  auto* i = b.CreatePHI(b.getInt64Ty(), 2, "i");
  i->addIncoming(b.getInt64(0), entry);
  if (with_a) a.phis(b, entry);
  if (with_b) second.phis(b, entry);
  // Every lane moves on by one, a cell enters lane 0.
  const auto pass_on = [&](Value* v, Value* cells, Value* row) {
    Value* entering = b.CreateAlignedLoad(b.getFloatTy(), b.CreateGEP(b.getFloatTy(), cells, i), llvm::Align(4));
    std::array<int, kLanes> forward;
    for (int l = 0; l < kLanes; l++) forward[size_t(l)] = l + 1;
    Value* moved = b.CreateShuffleVector(v, b.CreateInsertElement(llvm::PoisonValue::get(vector), entering, uint64_t(0)), forward);
    b.CreateAlignedStore(moved, b.CreateGEP(vector, row, b.CreateAdd(i, b.getInt64(3 * R))), llvm::Align(64));
  };
  Value* newest = nullptr;
  std::vector<Value*> sources(source_rows.size());
  if (with_a) {
    for (size_t k = 0; k < sources.size(); k++) sources[k] = load(b, source_rows[k].a, b.CreateAdd(i, b.getInt64(2 * R)));
    newest = a.in_loop(b, i, uniforms, sources, nullptr);
    b.CreateAlignedStore(newest, b.CreateGEP(vector, odd[size_t(2 * R)], b.CreateAdd(i, b.getInt64(2 * R))), llvm::Align(64));
  }
  if (with_b) {
    for (size_t k = 0; k < sources.size(); k++) {
      sources[k] = load(b, source_rows[k].b, b.CreateAdd(i, b.getInt64(R)));
      pass_on(sources[k], source_rows[k].in, source_rows[k].next);
    }
    Value* v = second.in_loop(b, i, uniforms, sources, newest);
    b.CreateAlignedStore(b.CreateExtractElement(v, uint64_t(0)), b.CreateGEP(b.getFloatTy(), out, i), llvm::Align(4));
    pass_on(v, in, next);
  }
  Value* following = b.CreateAdd(i, b.getInt64(1));
  llvm::BasicBlock* latch = b.GetInsertBlock();
  i->addIncoming(following, latch);
  if (with_a) a.close(latch);
  if (with_b) second.close(latch);
  b.CreateCondBr(b.CreateICmpSLT(following, columns), loop, done);
  b.SetInsertPoint(done);
  b.CreateRetVoid();
}

}  // namespace

int add_row_code(llvm::Module& m, const Stencil& s) {
  const int n = is_linear(s) ? 6 : 3;
  for (int k = 0; k < n; k++) add_row_function(m, s, kRowNames[k], k % 3 != 1, k % 3 != 0, k >= 3);
  jit::expand_arithmetic_intrinsics(m);
  return n;
}

bool can_lift(const Stencil& s, const float* uniforms) {
  if (!is_linear(s)) return false;
  const std::vector<Kind> kind = kinds_of(s);
  constexpr int kSide = 2 * kMaxRadius + 1;
  using Coefficients = std::array<double, kSide * kSide>;
  std::vector<double> factor(s.nodes.size(), 0);
  std::vector<Coefficients> cells(s.nodes.size(), Coefficients{});
  double sum = 0;
  for (size_t k = 0; k < s.nodes.size(); k++) {
    const Node& n = s.nodes[k];
    const auto f = [&](int a) { return float(factor[size_t(n.arg[a])]); };
    if (kind[k] == Kind::Factor) {
      switch (n.op) {
        case Node::Uniform: factor[k] = uniforms[n.slot]; break;
        case Node::Constant: factor[k] = llvm::APFloat(llvm::APFloat::IEEEsingle(), llvm::APInt(32, n.bits)).convertToFloat(); break;
        case Node::Add: factor[k] = f(0) + f(1); break;
        case Node::Sub: factor[k] = f(0) - f(1); break;
        case Node::Mul: factor[k] = f(0) * f(1); break;
        case Node::Div: factor[k] = f(0) / f(1); break;
        case Node::Neg: factor[k] = -f(0); break;
        case Node::Fma: factor[k] = double(f(0)) * double(f(1)) + double(f(2)); break;
        case Node::Abs: factor[k] = std::fabs(f(0)); break;
        case Node::Sqrt: factor[k] = std::sqrt(f(0)); break;
        default: return false;
      }
      continue;
    }
    Coefficients& c = cells[k];
    const auto add = [&](int a, double times) { for (size_t i = 0; i < c.size(); i++) c[i] += times * cells[size_t(n.arg[a])][i]; };
    switch (n.op) {
      case Node::Cell: c[size_t((n.dy + kMaxRadius) * kSide + n.dx + kMaxRadius)] = 1; break;
      case Node::Neg: add(0, -1); break;
      case Node::Add: add(0, 1), add(1, 1); break;
      case Node::Sub: add(0, 1), add(1, -1); break;
      case Node::Mul: case Node::Fma: {
        const int value = kind[size_t(n.arg[0])] == Kind::Cells ? 0 : 1;
        const double times = factor[size_t(n.arg[1 - value])];
        if (!(std::fabs(times) >= 0x1p-40 && std::fabs(times) <= 0x1p40)) return false;
        add(value, times);
        if (n.op == Node::Fma) add(2, 1);
        break;
      }
      default: return false;
    }
    sum = 0;
    for (double x : c) sum += std::fabs(x);
    if (!(sum <= 1024)) return false;
  }
  return sum <= 1 + 1e-6;
}

}  // namespace gw::timetile
