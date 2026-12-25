#include "timetile/stencil.h"

#include <llvm/ADT/DenseMap.h>
#include <llvm/ADT/MapVector.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/DataLayout.h>
#include <llvm/IR/Instructions.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/Operator.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "base/kernel_ir.h"

namespace gw::timetile {
namespace {

using llvm::CmpInst;
using llvm::Instruction;
using Node = StencilNode;
using Wide = __int128;

constexpr int kMaxSteps = 20000;             // instructions followed
constexpr size_t kMaxNodes = 400;
constexpr int kMaxOffset = 64;               // cells; far more than any engine handles

// What an SSA value is for the symbolic thread.
struct Value {
  enum Kind : uint8_t {
    Unknown,
    Int,                             // c + sum tid[a] * tid.a + sum block[a] * ctaid.a, modulo 2^bits
    Bounded,                         // an integer from c to last that differs from thread to thread: enough to decide comparisons
    Params,                          // pointer into the parameter block, at c
    Real,                            // node a
    Compare,                         // node a <predicate> node b
  } kind = Unknown;
  uint8_t bits = 0;
  uint8_t predicate = 0;
  int32_t a = -1, b = -1;
  int64_t c = 0, last = 0;
  int64_t tid[3] = {0, 0, 0}, block[3] = {0, 0, 0};
  // How often each of the two swapped pointers is contained in c. What a launch does with them has to be the same with the pointers exchanged, so nothing but an
  // address may contain one, and that only once.
  int64_t swapped[2] = {0, 0};

  static Value integer(int64_t c, unsigned bits) {
    Value v;
    v.kind = Int;
    v.bits = uint8_t(bits);
    v.c = c;
    return v;
  }
  static Value real(int32_t node) {
    Value v;
    v.kind = Real;
    v.a = node;
    return v;
  }
  bool integral() const { return kind == Int || kind == Bounded; }
  bool pointer() const { return swapped[0] || swapped[1]; }
  bool constant() const { return kind == Int && !pointer() && !tid[0] && !tid[1] && !tid[2] && !block[0] && !block[1] && !block[2]; }
};

class Thread {
 public:
  Thread(const KernelInfo& info, const GwLaunch& launch, const Box3& inside, Cells in, Cells out, SwappedPointers swapped)
      : info_(info), launch_(launch), inside_(inside), in_(in), out_(out), swapped_(swapped) {}

  // Follows the thread from the entry to its return.
  bool run(const llvm::Function& f) {
    layout_ = &f.getParent()->getDataLayout();
    params_ = f.getArg(0);
    const llvm::BasicBlock *block = &f.getEntryBlock(), *from = nullptr;
    int steps = 0;
    while (block) {
      enter(*block, from);
      const llvm::BasicBlock* next = nullptr;
      for (const Instruction& i : *block) {
        if (++steps > kMaxSteps) return refuse("it is too long");
        if (llvm::isa<llvm::PHINode>(i)) continue;
        if (i.isTerminator()) next = successor(i);
        else values_[&i] = follow(i);
        if (!why_.empty()) return false;
      }
      from = block;
      block = next;
    }
    if (!stored_) return refuse("it stores nothing");
    if (swapped_.any() && (out_start_ < 0 || out_start_ == in_start_)) return refuse("it writes through a mixture of pointers");
    return true;
  }

  Stencil result() const {
    // Keep what the stored value needs, in the same order.
    std::vector<int32_t> place(nodes_.size(), -1);
    std::vector<uint8_t> used(nodes_.size(), 0);
    used[size_t(result_)] = 1;
    for (size_t i = size_t(result_) + 1; i-- > 0;) {
      if (used[i]) for (int32_t a : nodes_[i].arg) if (a >= 0) used[size_t(a)] = 1;
    }
    Stencil s;
    for (size_t i = 0; i <= size_t(result_); i++) {
      if (!used[i]) continue;
      Node n = nodes_[i];
      if (n.op == Node::Source) {
        s.sources.push_back(sources_[n.slot]);  // one node per source
        n.slot = uint32_t(s.sources.size() - 1);
      }
      for (int32_t& a : n.arg) if (a >= 0) a = place[size_t(a)];
      place[i] = int32_t(s.nodes.size());
      s.nodes.push_back(n);
      if (n.op == Node::Cell) s.radius = std::max({s.radius, std::abs(n.dx), std::abs(n.dy)});
    }
    return s;
  }

  const std::string& why() const { return why_; }

 private:
  bool refuse(std::string why) {
    if (why_.empty()) why_ = std::move(why);
    return false;
  }
  Value unknown(std::string why) {
    refuse(std::move(why));
    return {};
  }

  // ---- control flow ----

  void enter(const llvm::BasicBlock& block, const llvm::BasicBlock* from) {
    std::vector<std::pair<const llvm::Value*, Value>> incoming;  // all phis take their values at once
    for (const llvm::PHINode& p : block.phis()) incoming.push_back({&p, get(p.getIncomingValueForBlock(from))});
    for (const auto& [p, v] : incoming) values_[p] = v;
  }

  // Null at the end, and when refused.
  const llvm::BasicBlock* successor(const Instruction& i) {
    if (llvm::isa<llvm::ReturnInst>(i)) return nullptr;
    if (const auto* br = llvm::dyn_cast<llvm::BranchInst>(&i)) {
      if (br->isUnconditional()) return br->getSuccessor(0);
      const Value c = get(br->getCondition());
      if (c.constant()) return br->getSuccessor(c.c & 1 ? 0 : 1);
    } else if (const auto* sw = llvm::dyn_cast<llvm::SwitchInst>(&i)) {
      const Value c = get(sw->getCondition());
      if (c.constant()) {
        for (const auto& k : sw->cases()) if (same_bits(k.getCaseValue()->getSExtValue(), c.c, c.bits)) return k.getCaseSuccessor();
        return sw->getDefaultDest();
      }
    }
    refuse("a branch depends on data or splits the box");
    return nullptr;
  }

  // ---- integers ----

  static bool same_bits(int64_t a, int64_t b, unsigned bits) { return ((uint64_t(a) ^ uint64_t(b)) & mask(bits)) == 0; }
  static uint64_t mask(unsigned bits) { return bits >= 64 ? ~uint64_t(0) : (uint64_t(1) << bits) - 1; }

  struct Interval { Wide lo, hi; };
  // Over all threads of the box, as an ordinary integer.
  Interval range(const Value& v) const {
    Interval r{v.c, v.c};
    auto add = [&](int64_t k, int64_t first, int64_t last) {
      const Wide p = Wide(k) * first, q = Wide(k) * last;
      r.lo += std::min(p, q);
      r.hi += std::max(p, q);
    };
    for (int a = 0; a < 3; a++) {
      const int64_t n = launch_.block[a], first = inside_.lo[a], last = int64_t(inside_.hi[a]) - 1;
      if (Wide(v.block[a]) == Wide(v.tid[a]) * n) {
        add(v.tid[a], first, last);          // a function of the global id
      } else {
        add(v.tid[a], 0, n - 1);
        add(v.block[a], first / n, last / n);
      }
    }
    return r;
  }

  // Adds a multiple of 2^bits so that the value lies in the signed or unsigned range of its type for all threads. False if it wraps inside the box.
  bool fit(Value* v, bool as_signed) const {
    Interval r = range(*v);
    const Wide size = Wide(1) << v->bits, base = as_signed ? -(size / 2) : Wide(0);
    Wide turns = (r.lo - base) / size;
    if (turns * size > r.lo - base) turns--;
    r.lo -= turns * size;
    r.hi -= turns * size;
    if (r.hi >= base + size) return false;
    const Wide c = Wide(v->c) - turns * size;
    if (c != Wide(int64_t(c))) return false;  // unsigned 64-bit numbers above 2^63
    v->c = int64_t(c);
    return true;
  }

  // a + k * b
  Value combine(Value a, const Value& b, int64_t k) {
    bool overflow = false;
    auto add = [&](int64_t* x, int64_t y) {
      int64_t t;
      overflow |= __builtin_mul_overflow(y, k, &t) || __builtin_add_overflow(*x, t, x);
    };
    add(&a.c, b.c);
    for (int i = 0; i < 3; i++) add(&a.tid[i], b.tid[i]), add(&a.block[i], b.block[i]);
    for (int i = 0; i < 2; i++) add(&a.swapped[i], b.swapped[i]);
    return overflow ? unknown("an integer is too large") : a;
  }

  static bool fold(unsigned opcode, uint64_t x, uint64_t y, unsigned bits, uint64_t* r) {
    const int64_t sx = int64_t(x << (64 - bits)) >> (64 - bits), sy = int64_t(y << (64 - bits)) >> (64 - bits);
    const bool shift = opcode == Instruction::Shl || opcode == Instruction::LShr || opcode == Instruction::AShr;
    const bool divide = opcode == Instruction::UDiv || opcode == Instruction::URem || opcode == Instruction::SDiv || opcode == Instruction::SRem;
    if ((shift && y >= bits) || (divide && y == 0) || (divide && sy == -1)) return false;
    switch (opcode) {
      case Instruction::And: *r = x & y; return true;
      case Instruction::Or: *r = x | y; return true;
      case Instruction::Xor: *r = x ^ y; return true;
      case Instruction::Shl: *r = x << y; return true;
      case Instruction::LShr: *r = x >> y; return true;
      case Instruction::AShr: *r = uint64_t(sx >> y); return true;
      case Instruction::UDiv: *r = x / y; return true;
      case Instruction::URem: *r = x % y; return true;
      case Instruction::SDiv: *r = uint64_t(sx / sy); return true;
      case Instruction::SRem: *r = uint64_t(sx % sy); return true;
      default: return false;
    }
  }

  Value integer_op(const llvm::BinaryOperator& i, const Value& x, const Value& y) {
    const unsigned bits = x.bits, op = i.getOpcode();
    if (op == Instruction::Xor && x.kind == Value::Compare && y.constant() && (y.c & 1)) {
      Value v = x;
      v.predicate = uint8_t(CmpInst::getInversePredicate(CmpInst::Predicate(x.predicate)));
      return v;
    }
    if (x.kind != Value::Int || y.kind != Value::Int) return unknown("integer arithmetic on data");
    const auto* disjoint = llvm::dyn_cast<llvm::PossiblyDisjointInst>(&i);
    if (op == Instruction::Add || (disjoint && disjoint->isDisjoint())) return combine(x, y, 1);
    if (op == Instruction::Sub) return combine(x, y, -1);
    if (op == Instruction::Mul && y.constant()) return combine(Value::integer(0, bits), x, y.c);
    if (op == Instruction::Mul && x.constant()) return combine(Value::integer(0, bits), y, x.c);
    if (op == Instruction::Shl && y.constant() && uint64_t(y.c) < std::min(bits, 63u)) return combine(Value::integer(0, bits), x, int64_t(1) << y.c);
    uint64_t r;
    if (x.constant() && y.constant() && fold(op, uint64_t(x.c) & mask(bits), uint64_t(y.c) & mask(bits), bits, &r)) return Value::integer(int64_t(r & mask(bits)), bits);
    return unknown(std::string("cannot follow integer ") + i.getOpcodeName());
  }

  // The numbers that v can be, read as signed or unsigned. False if it wraps around inside the box.
  bool bounds(Value v, bool as_signed, Interval* r) const {
    if (v.kind == Value::Int) {
      if (!fit(&v, as_signed)) return false;
      *r = range(v);
      return true;
    }
    if (v.kind != Value::Bounded) return false;
    *r = {v.c, v.last};
    const Wide size = Wide(1) << v.bits, first = as_signed ? -(size / 2) : Wide(0);
    return r->lo >= first && r->hi < first + size;
  }

  // The numbers that a - b can be.
  bool difference(Value a, Value b, bool as_signed, Interval* r) const {
    if (a.kind == Value::Int && b.kind == Value::Int && fit(&a, as_signed) && fit(&b, as_signed)) {
      Value d = Value::integer(0, 64);       // cannot overflow as an ordinary integer unless coefficients are huge
      bool overflow = __builtin_sub_overflow(a.c, b.c, &d.c);
      for (int k = 0; k < 3; k++) overflow |= __builtin_sub_overflow(a.tid[k], b.tid[k], &d.tid[k]) || __builtin_sub_overflow(a.block[k], b.block[k], &d.block[k]);
      if (overflow) return false;
      *r = range(d);
      return true;
    }
    Interval x, y;
    if (!bounds(a, as_signed, &x) || !bounds(b, as_signed, &y)) return false;
    *r = {x.lo - y.hi, x.hi - y.lo};
    return true;
  }

  // Is a <p> b? 0 or 1, or -1 if threads disagree or it cannot be seen.
  int decide(CmpInst::Predicate p, const Value& a, const Value& b) const {
    if (a.pointer() || b.pointer()) return -1;  // may be different for the other launches
    Interval r;
    if (!difference(a, b, !CmpInst::isUnsigned(p), &r)) return -1;
    const auto answer = [](bool always, bool never) { return always ? 1 : never ? 0 : -1; };
    switch (p) {
      case CmpInst::ICMP_EQ: return answer(r.lo == 0 && r.hi == 0, r.lo > 0 || r.hi < 0);
      case CmpInst::ICMP_NE: return answer(r.lo > 0 || r.hi < 0, r.lo == 0 && r.hi == 0);
      case CmpInst::ICMP_SLT: case CmpInst::ICMP_ULT: return answer(r.hi < 0, r.lo >= 0);
      case CmpInst::ICMP_SLE: case CmpInst::ICMP_ULE: return answer(r.hi <= 0, r.lo > 0);
      case CmpInst::ICMP_SGT: case CmpInst::ICMP_UGT: return answer(r.lo > 0, r.hi <= 0);
      case CmpInst::ICMP_SGE: case CmpInst::ICMP_UGE: return answer(r.lo >= 0, r.hi < 0);
      default: return -1;
    }
  }

  // ---- values ----

  int32_t node(const Node& n) {
    const auto old = std::find(nodes_.begin(), nodes_.end(), n);
    if (old != nodes_.end()) return int32_t(old - nodes_.begin());
    if (nodes_.size() == kMaxNodes) refuse("its formula is too long");
    nodes_.push_back(n);
    return int32_t(nodes_.size() - 1);
  }
  Value formula(Node::Op op, std::initializer_list<Value> args, uint8_t predicate = 0) {
    Node n;
    n.op = op;
    n.predicate = predicate;
    int k = 0;
    for (const Value& a : args) {
      if (a.kind != Value::Real) return unknown("floating-point arithmetic on something else");
      n.arg[k++] = a.a;
    }
    return Value::real(node(n));
  }

  Value get(const llvm::Value* v) {
    if (const auto* c = llvm::dyn_cast<llvm::ConstantInt>(v)) {
      const unsigned bits = c->getBitWidth();
      if (bits > 64) return unknown("a wide integer");
      return Value::integer(bits == 1 ? int64_t(c->getZExtValue()) : c->getSExtValue(), bits);
    }
    if (const auto* c = llvm::dyn_cast<llvm::ConstantFP>(v)) {
      if (!c->getType()->isFloatTy()) return unknown("arithmetic that is not fp32");
      Node n;
      n.op = Node::Constant;
      n.bits = uint32_t(c->getValueAPF().bitcastToAPInt().getZExtValue());
      return Value::real(node(n));
    }
    if (llvm::isa<llvm::ConstantPointerNull>(v)) return Value::integer(0, 64);
    if (const auto* c = llvm::dyn_cast<llvm::ConstantExpr>(v); c && c->getOpcode() == Instruction::IntToPtr) return get(c->getOperand(0));
    if (v == params_) {
      Value p;
      p.kind = Value::Params;
      return p;
    }
    const auto known = values_.find(v);
    if (known == values_.end() || known->second.kind == Value::Unknown) return unknown("it uses a value that cannot be followed");
    return known->second;
  }

  bool deep() const { return inside_.hi[2] - inside_.lo[2] > 1; }
  bool flat() const { return inside_.hi[1] - inside_.lo[1] <= 1; }

  // Does an address move along with the thread, by a float along x and by any distance along y?
  bool follows_thread(const Value& address) {
    if (address.kind != Value::Int || address.bits != 64) return refuse("an address that cannot be followed");
    for (int a = 0; a < 3; a++) {
      if (Wide(address.block[a]) != Wide(address.tid[a]) * launch_.block[a]) return refuse("an address depends on more than the global id");
    }
    return address.tid[0] == 4 && !(deep() && address.tid[2]) ? true : refuse("an address walks through memory in another way");
  }

  // Which of the swapped pointers an address starts from; -1 if neither.
  static int start_of(const Value& address) {
    if (address.swapped[0] == 1 && address.swapped[1] == 0) return 0;
    return address.swapped[0] == 0 && address.swapped[1] == 1 ? 1 : -1;
  }

  // Is an address, by a wide margin, inside the array?
  bool near(const Value& address, Cells cells) const {
    const int64_t x = inside_.lo[0], y = inside_.lo[1], z = inside_.lo[2];
    const int64_t first = address.c + address.tid[0] * x + address.tid[1] * y + address.tid[2] * z, own = cells.origin + 4 * x + cells.pitch * y;
    return std::abs(first - own) <= (kMaxOffset + 1) * std::max<int64_t>(cells.pitch, 4);
  }

  // The cell that an address belongs to, relative to the thread's own.
  bool locate(const Value& address, Cells cells, int* dx, int* dy) {
    const bool deep = this->deep(), flat = this->flat();
    if (!flat && address.tid[1] != cells.pitch) return refuse("an address walks through memory in another way");
    int64_t distance = address.c - cells.origin;
    // Axes along which there is only one thread may have any stride.
    if (flat) distance += (address.tid[1] - cells.pitch) * int64_t(inside_.lo[1]);
    if (!deep) distance += address.tid[2] * int64_t(inside_.lo[2]);
    const int64_t half = distance >= 0 ? cells.pitch / 2 : -(cells.pitch / 2), rows = (distance + half) / cells.pitch, rest = distance - rows * cells.pitch;
    if (rest % 4 || std::abs(rows) > kMaxOffset || std::abs(rest / 4) > kMaxOffset) return refuse("it reads something else than cells near its own");
    *dx = int(rest / 4);
    *dy = int(rows);
    return true;
  }

  Value load(const llvm::LoadInst& i) {
    const Value p = get(i.getPointerOperand());
    if (!i.isSimple()) return unknown("a volatile or atomic load");
    const llvm::Type* type = i.getType();
    if (p.kind == Value::Params) {
      const uint32_t bytes = uint32_t(layout_->getTypeStoreSize(i.getType()).getFixedValue());
      for (uint32_t s = 0; s < info_.slots.size(); s++) {
        const Slot& slot = info_.slots[s];
        if (slot.source != Slot::Param || slot.offset != uint64_t(p.c) || slot.size != bytes) continue;
        if (type->isFloatTy()) {
          Node n;
          n.op = Node::Uniform;
          n.slot = s;
          return Value::real(node(n));
        }
        if (slot.kind == ParamKind::Float || !(type->isIntegerTy() || type->isPointerTy())) break;
        uint64_t v = 0;
        std::memcpy(&v, static_cast<const char*>(launch_.params) + slot.offset, bytes);
        Value r = Value::integer(sign_extend(v, bytes), bytes * 8);
        for (int k = 0; k < 2; k++) r.swapped[k] = slot.offset == swapped_.offset[k];
        return r;
      }
      return unknown("a parameter that cannot be followed");
    }
    if (!type->isFloatTy()) return unknown("it reads data that is not fp32");
    if (!follows_thread(p)) return {};
    int dx, dy;
    if (swapped_.any()) {
      if (!p.pointer()) return source(p);
      if (start_of(p) < 0 || (in_start_ >= 0 && start_of(p) != in_start_)) return unknown("it reads through a mixture of pointers");
      in_start_ = start_of(p);
    } else if (!near(p, in_)) {
      return source(p);
    }
    if (!locate(p, in_, &dx, &dy)) return {};
    Node n;
    n.op = Node::Cell;
    n.dx = int16_t(dx);
    n.dy = int16_t(dy);
    return Value::real(node(n));
  }

  // A cell of an array that is the same in all launches.
  Value source(const Value& address) {
    Cells c{address.c, address.tid[1]};
    if (!deep()) c.origin += address.tid[2] * int64_t(inside_.lo[2]);
    if (flat()) c.origin += address.tid[1] * int64_t(inside_.lo[1]), c.pitch = 0;
    if (c.pitch < 0 || c.pitch % 4) return unknown("an address walks through memory in another way");
    Node n;
    n.op = Node::Source;
    n.slot = uint32_t(std::find(sources_.begin(), sources_.end(), c) - sources_.begin());
    if (n.slot == sources_.size()) sources_.push_back(c);
    if (sources_.size() > kMaxSources) return unknown("it reads too many arrays");
    return Value::real(node(n));
  }

  void store(const llvm::StoreInst& i) {
    const Value p = get(i.getPointerOperand()), v = get(i.getValueOperand());
    if (!why_.empty()) return;
    int dx, dy;
    if (!i.isSimple() || v.kind != Value::Real) refuse("it stores data that is not fp32");
    else if (stored_) refuse("it stores twice");
    else if (follows_thread(p) && locate(p, out_, &dx, &dy) && (dx || dy)) refuse("it stores to another cell");
    out_start_ = start_of(p);
    stored_ = true;
    result_ = v.a;
  }

  Value address(const llvm::GEPOperator& g) {
    const unsigned bits = 64;
    llvm::MapVector<llvm::Value*, llvm::APInt> variable;
    llvm::APInt constant(bits, 0);
    if (!g.collectOffset(*layout_, bits, variable, constant)) return unknown("an address that cannot be followed");
    Value p = get(g.getPointerOperand());
    if (p.kind != Value::Int && p.kind != Value::Params) return unknown("an address made of data");
    p = combine(p, Value::integer(constant.getSExtValue(), bits), 1);
    for (const auto& [index, scale] : variable) {
      Value v = get(index);
      if (p.kind != Value::Int || v.kind != Value::Int) return unknown("an address that cannot be followed");
      if (v.bits < bits && !fit(&v, true)) return unknown("an index wraps around");
      p = combine(p, v, scale.getSExtValue());
    }
    return p;
  }

  Value call(const llvm::CallInst& i) {
    const llvm::Function* f = i.getCalledFunction();
    if (!f) return unknown("a call through a pointer");
    auto arg = [&](unsigned k) { return get(i.getArgOperand(k)); };
    auto pick = [&](bool as_signed, bool smaller) {
      const Value a = arg(0), b = arg(1);
      if (!a.integral() || !b.integral() || a.pointer() || b.pointer()) return unknown("integer arithmetic on data");
      const int le = decide(as_signed ? CmpInst::ICMP_SLE : CmpInst::ICMP_ULE, a, b), ge = decide(as_signed ? CmpInst::ICMP_SGE : CmpInst::ICMP_UGE, a, b);
      if (le == 1 || ge == 1) return (le == 1) == smaller ? a : b;
      // LLVM writes x > 1 && y > 1 as min(x, y) > 1. The bounds of the minimum answer that.
      Interval x, y;
      if (!bounds(a, as_signed, &x) || !bounds(b, as_signed, &y)) return unknown("a clamp of something that wraps around");
      const Wide lo = smaller ? std::min(x.lo, y.lo) : std::max(x.lo, y.lo), hi = smaller ? std::min(x.hi, y.hi) : std::max(x.hi, y.hi);
      if (lo != Wide(int64_t(lo)) || hi != Wide(int64_t(hi))) return unknown("a clamp of huge numbers");
      Value v = Value::integer(int64_t(lo), a.bits);
      v.kind = Value::Bounded;
      v.last = int64_t(hi);
      return v;
    };
    switch (f->getIntrinsicID()) {
      case llvm::Intrinsic::not_intrinsic: break;
      case llvm::Intrinsic::fma: return formula(Node::Fma, {arg(0), arg(1), arg(2)});
      case llvm::Intrinsic::fabs: return formula(Node::Abs, {arg(0)});
      case llvm::Intrinsic::sqrt: return formula(Node::Sqrt, {arg(0)});
      case llvm::Intrinsic::smin: return pick(true, true);
      case llvm::Intrinsic::smax: return pick(true, false);
      case llvm::Intrinsic::umin: return pick(false, true);
      case llvm::Intrinsic::umax: return pick(false, false);
      default: return unknown("it calls " + f->getName().str());
    }
    const ir::IntrInfo in = ir::parse(std::string_view(f->getName().data(), f->getName().size()));
    const int axis = in.axis;
    Value v = Value::integer(0, 32);
    switch (in.id) {
      case ir::Intr::Tid: v.tid[axis] = 1; return v;
      case ir::Intr::Ctaid: v.block[axis] = 1; return v;
      case ir::Intr::Ntid: v.c = launch_.block[axis]; return v;
      case ir::Intr::Nctaid: v.c = launch_.grid[axis]; return v;
      case ir::Intr::FMin: if (in.ty == Ty::F32) return formula(Node::Min, {arg(0), arg(1)}); break;
      case ir::Intr::FMax: if (in.ty == Ty::F32) return formula(Node::Max, {arg(0), arg(1)}); break;
      default: break;
    }
    return unknown("it calls " + f->getName().str());
  }

  Value cast(const llvm::CastInst& i) {
    Value v = get(i.getOperand(0));
    const llvm::Type* type = i.getType();
    const unsigned bits = type->isPointerTy() ? 64 : type->isIntegerTy() ? type->getIntegerBitWidth() : 0;
    if (v.kind != Value::Int || !bits || bits > 64) return unknown(std::string("cannot follow ") + i.getOpcodeName());
    switch (i.getOpcode()) {
      case Instruction::SExt: if (!fit(&v, true)) return unknown("an index wraps around"); break;
      case Instruction::ZExt: if (!fit(&v, false)) return unknown("an index wraps around"); break;
      case Instruction::Trunc: break;
      case Instruction::PtrToInt: case Instruction::IntToPtr: if (v.bits != 64 || bits != 64) return unknown("a pointer of another size"); break;
      default: return unknown(std::string("cannot follow ") + i.getOpcodeName());
    }
    v.bits = uint8_t(bits);
    return v;
  }

  Value select(const llvm::SelectInst& i) {
    const Value c = get(i.getCondition());
    if (c.constant()) return get(c.c & 1 ? i.getTrueValue() : i.getFalseValue());
    if (c.kind != Value::Compare) return unknown("a choice that depends on the thread");
    return formula(Node::Select, {Value::real(c.a), Value::real(c.b), get(i.getTrueValue()), get(i.getFalseValue())}, c.predicate);
  }

  Value follow(const Instruction& i) {
    // Relaxed operations may be computed in several ways; which one the other code of this kernel uses is unknown here.
    if (const auto* fp = llvm::dyn_cast<llvm::FPMathOperator>(&i); fp && fp->getFastMathFlags().any()) return unknown("relaxed floating-point operations");
    if (const auto* x = llvm::dyn_cast<llvm::LoadInst>(&i)) return load(*x);
    if (const auto* x = llvm::dyn_cast<llvm::StoreInst>(&i)) return store(*x), Value{};
    if (const auto* x = llvm::dyn_cast<llvm::GEPOperator>(&i)) return address(*x);
    if (const auto* x = llvm::dyn_cast<llvm::CallInst>(&i)) return call(*x);
    if (const auto* x = llvm::dyn_cast<llvm::CastInst>(&i)) return cast(*x);
    if (const auto* x = llvm::dyn_cast<llvm::SelectInst>(&i)) return select(*x);
    if (llvm::isa<llvm::FreezeInst>(i)) return get(i.getOperand(0));
    if (const auto* x = llvm::dyn_cast<llvm::ICmpInst>(&i)) {
      const Value a = get(x->getOperand(0)), b = get(x->getOperand(1));
      if (!a.integral() || !b.integral()) return unknown("it compares integers made of data");
      const int r = decide(x->getPredicate(), a, b);
      return r < 0 ? unknown("a comparison splits the box") : Value::integer(r, 1);
    }
    if (const auto* x = llvm::dyn_cast<llvm::FCmpInst>(&i)) {
      const Value a = get(x->getOperand(0)), b = get(x->getOperand(1));
      if (a.kind != Value::Real || b.kind != Value::Real) return unknown("a comparison that is not fp32");
      Value v;
      v.kind = Value::Compare;
      v.predicate = uint8_t(x->getPredicate());
      v.a = a.a;
      v.b = b.a;
      return v;
    }
    if (i.getOpcode() == Instruction::FNeg) return formula(Node::Neg, {get(i.getOperand(0))});
    const auto* op = llvm::dyn_cast<llvm::BinaryOperator>(&i);
    if (!op) return unknown(std::string("cannot follow ") + i.getOpcodeName());
    const Value a = get(op->getOperand(0)), b = get(op->getOperand(1));
    if (!why_.empty()) return {};
    switch (op->getOpcode()) {
      case Instruction::FAdd: return formula(Node::Add, {a, b});
      case Instruction::FSub: return formula(Node::Sub, {a, b});
      case Instruction::FMul: return formula(Node::Mul, {a, b});
      case Instruction::FDiv: return formula(Node::Div, {a, b});
      default: return integer_op(*op, a, b);
    }
  }

  const KernelInfo& info_;
  const GwLaunch& launch_;
  const Box3 inside_;
  const Cells in_, out_;
  const SwappedPointers swapped_;
  const llvm::DataLayout* layout_ = nullptr;
  const llvm::Value* params_ = nullptr;
  llvm::DenseMap<const llvm::Value*, Value> values_;
  std::vector<Node> nodes_;
  std::vector<Cells> sources_;
  int in_start_ = -1, out_start_ = -1;       // which of the swapped pointers cells are read and written through
  bool stored_ = false;
  int32_t result_ = -1;
  std::string why_;
};

}  // namespace

std::string Stencil::key() const {
  std::string k;
  for (const StencilNode& n : nodes) {
    k += std::to_string(int(n.op)) + "." + std::to_string(n.predicate) + "." + std::to_string(n.dx) + "." + std::to_string(n.dy) + "." + std::to_string(n.slot) + "." + std::to_string(n.bits);
    for (int32_t a : n.arg) if (a >= 0) k += "," + std::to_string(a);
    k += ";";
  }
  return k;
}

Expected<Stencil> read_stencil(const llvm::Function& f, const KernelInfo& info, const GwLaunch& launch, const Box3& inside, Cells in, Cells out, SwappedPointers swapped) {
  if (inside.empty() || in.pitch < 4 || out.pitch < 4) return unsupported("stencil: no cells");
  Thread t(info, launch, inside, in, out, swapped);
  if (!t.run(f)) return unsupported("stencil: " + t.why());
  return t.result();
}

}  // namespace gw::timetile
