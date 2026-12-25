// expand.cpp - expand_arithmetic_intrinsics(): gw.* arithmetic as x86 code. See jit/canonical.h.
//
// Every operation has two forms, one for functions compiled with AVX-512 (the "target-features" attribute names avx512dq and avx512vl) and one that
// needs AVX, FMA and F16C only. Both compute the same bits for every input, except which NaN a NaN is. Calls may be scalar or carry the suffix ".v<N>" for N lanes.
//
// Facts used below, measured on an Emerald Rapids CPU with DAZ and FTZ on and off:
//   vrangeps 4 / 5    min and max with -0 < +0, the operand that is not a quiet NaN wins, denormal operands are flushed under DAZ
//   vminps a, b       b if either is a NaN or both are zero; the operand it returns is flushed under DAZ
#include <llvm/ADT/StringExtras.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InlineAsm.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/IntrinsicsX86.h>
#include <llvm/IR/PatternMatch.h>

#include "jit/canon/canon.h"
#include "jit/canonical.h"
#include "mathlib/mathlib.h"

namespace gw::jit {
using namespace llvm;
using gw::ir::Intr;
using gw::ir::IntrInfo;
using gw::ir::Op;
using gw::ir::Round;

namespace {

unsigned lanes_of(Type* t) { auto* v = dyn_cast<FixedVectorType>(t); return v ? v->getNumElements() : 1; }
Type* with_lanes(Type* element, unsigned n) { return FixedVectorType::get(element->getScalarType(), n); }

// Results of arithmetic are never signalling NaNs. Values from memory may be.
bool may_be_signalling(const Value* v, int depth = 0) {
  if (auto* c = dyn_cast<ConstantFP>(v)) return c->getValueAPF().isSignaling();
  if (auto* c = dyn_cast<ConstantDataVector>(v)) {
    for (unsigned i = 0; i < c->getNumElements(); i++) if (c->getElementAsAPFloat(i).isSignaling()) return true;
    return false;
  }
  if (isa<ConstantAggregateZero, UndefValue>(v)) return false;
  const auto* i = dyn_cast<Instruction>(v);
  if (!i || depth > 6) return true;
  switch (i->getOpcode()) {
    case Instruction::FAdd: case Instruction::FSub: case Instruction::FMul: case Instruction::FDiv: case Instruction::FRem:
    case Instruction::FPExt: case Instruction::FPTrunc: case Instruction::SIToFP: case Instruction::UIToFP: return false;
    case Instruction::FNeg: return may_be_signalling(i->getOperand(0), depth + 1);
    case Instruction::Select: return may_be_signalling(i->getOperand(1), depth + 1) || may_be_signalling(i->getOperand(2), depth + 1);
    case Instruction::ShuffleVector: case Instruction::InsertElement:
      return may_be_signalling(i->getOperand(0), depth + 1) || may_be_signalling(i->getOperand(1), depth + 1);
    case Instruction::Call: {
      auto* call = cast<CallInst>(i);
      const Function* f = call->getCalledFunction();
      if (!f) return true;
      if (f->getName().starts_with("gw.") || f->getName().starts_with("__gw_") || f->getName().starts_with("__nv_")) return false;
      const Intrinsic::ID id = f->getIntrinsicID();
      return !(id == Intrinsic::fma || id == Intrinsic::sqrt || id == Intrinsic::x86_avx512_mask_range_ps_128 || id == Intrinsic::x86_avx512_mask_range_ps_256 ||
               id == Intrinsic::x86_avx512_mask_range_ps_512 || id == Intrinsic::x86_avx512_mask_range_pd_128 || id == Intrinsic::x86_avx512_mask_range_pd_256 ||
               id == Intrinsic::x86_avx512_mask_range_pd_512);
    }
    default: return true;
  }
}

class Expander {
 public:
  Expander(CallInst* call, bool avx512) : b_(call), call_(call), avx512_(avx512) {}

  Value* expand(const IntrInfo& info) {
    switch (info.id) {
      case Intr::FMin: case Intr::FMax: return min_max(call_->getArgOperand(0), call_->getArgOperand(1), info.id == Intr::FMax);
      case Intr::Rnd: return directed(info);
      case Intr::RndCvt: return convert(call_->getArgOperand(0), info);
      case Intr::Approx: return approx();
      case Intr::IsShared: case Intr::IsLocal: case Intr::IsGlobal: return address_space(info.id);
      default: return nullptr;
    }
  }

 private:
  using Chunk = function_ref<Value*(ArrayRef<Value*>)>;

  // Runs fn on pieces that fit a register: at most `most` lanes, and never fewer than `least`, where missing lanes are zero (one for the last argument if
  // `pad_one`: a divisor).
  Value* in_chunks(ArrayRef<Value*> args, unsigned least, unsigned most, Chunk fn, bool pad_one = false) {
    const unsigned n = lanes_of(args[0]->getType());
    const bool scalar = !args[0]->getType()->isVectorTy();
    SmallVector<Value*, 4> results;
    SmallVector<unsigned, 4> used;
    for (unsigned at = 0; at < n;) {
      unsigned take = std::min<unsigned>(most, llvm::bit_floor(n - at));
      const unsigned width = std::max(take, least);
      if (width > take) take = std::min(n - at, width);
      SmallVector<Value*, 3> piece;
      for (size_t a = 0; a < args.size(); a++) {
        Type* e = args[a]->getType()->getScalarType();
        Constant* pad = pad_one && a + 1 == args.size() ? ConstantFP::get(e, 1.0) : Constant::getNullValue(e);
        Value* padding = ConstantVector::getSplat(ElementCount::getFixed(width), pad);
        if (scalar) { piece.push_back(b_.CreateInsertElement(padding, args[a], uint64_t(0))); continue; }
        SmallVector<int, 64> mask;
        for (unsigned k = 0; k < width; k++) mask.push_back(k < take ? int(at + k) : int(n));
        Value* other = ConstantVector::getSplat(ElementCount::getFixed(n), pad);
        piece.push_back(b_.CreateShuffleVector(args[a], other, mask));
      }
      results.push_back(fn(piece));
      used.push_back(take);
      at += take;
    }
    if (scalar) return b_.CreateExtractElement(results[0], uint64_t(0));
    // Join, two at a time.
    Value* all = PoisonValue::get(with_lanes(results[0]->getType(), n));
    unsigned at = 0;
    for (size_t r = 0; r < results.size(); r++) {
      if (used[r] == n && lanes_of(results[r]->getType()) == n) return results[r];
      SmallVector<int, 64> widen, blend;
      for (unsigned k = 0; k < n; k++) {
        const bool mine = k >= at && k < at + used[r];
        widen.push_back(mine ? int(k - at) : -1);
        blend.push_back(mine ? int(n + k) : int(k));
      }
      all = b_.CreateShuffleVector(all, b_.CreateShuffleVector(results[r], widen), blend);
      at += used[r];
    }
    return all;
  }

  Value* call(Intrinsic::ID id, ArrayRef<Value*> args, ArrayRef<Type*> types = {}) { return b_.CreateIntrinsic(id, types, args); }
  Value* mask_all(unsigned n) { return Constant::getAllOnesValue(b_.getIntNTy(n < 8 ? 8 : n)); }
  Value* i32(uint32_t v) { return b_.getInt32(v); }

  // --- min and max
  Value* min_max(Value* x, Value* y, bool max) {
    Type* e = x->getType()->getScalarType();
    if (e->isHalfTy() || e->isBFloatTy()) {  // every such number is a normal float, so nothing is rounded
      Type* wide = x->getType()->getWithNewType(b_.getFloatTy());
      return b_.CreateFPTrunc(min_max(b_.CreateFPExt(x, wide), b_.CreateFPExt(y, wide), max), x->getType());
    }
    const bool f64 = e->isDoubleTy();
    if (avx512_) {
      x = quiet(x);
      y = quiet(y);
      return in_chunks({x, y}, f64 ? 2 : 4, f64 ? 8 : 16, [&](ArrayRef<Value*> v) { return range(v[0], v[1], max, f64); });
    }
    return in_chunks({x, y}, f64 ? 2 : 4, f64 ? 4 : 8, [&](ArrayRef<Value*> v) { return min_max_avx(v[0], v[1], max, f64); });
  }
  Value* range(Value* x, Value* y, bool max, bool f64) {
    const unsigned n = lanes_of(x->getType());
    const bool full = n == (f64 ? 8 : 16);
    static constexpr Intrinsic::ID kIds[2][3] = {
        {Intrinsic::x86_avx512_mask_range_ps_128, Intrinsic::x86_avx512_mask_range_ps_256, Intrinsic::x86_avx512_mask_range_ps_512},
        {Intrinsic::x86_avx512_mask_range_pd_128, Intrinsic::x86_avx512_mask_range_pd_256, Intrinsic::x86_avx512_mask_range_pd_512}};
    SmallVector<Value*, 6> args{x, y, i32(max ? 5 : 4), PoisonValue::get(x->getType()), mask_all(n)};
    if (full) args.push_back(i32(4));  // current rounding mode, irrelevant
    return call(kIds[f64][full ? 2 : n * (f64 ? 2 : 1) == 8 ? 1 : 0], args);
  }
  // Signalling NaNs become quiet ones; vrange would return them.
  Value* quiet(Value* x) {
    if (!may_be_signalling(x)) return x;
    const bool f64 = x->getType()->getScalarType()->isDoubleTy();
    return in_chunks({x}, f64 ? 2 : 4, f64 ? 8 : 16, [&](ArrayRef<Value*> v) {
      const unsigned n = lanes_of(v[0]->getType());
      const bool full = n == (f64 ? 8 : 16);
      static constexpr Intrinsic::ID kIds[2][3] = {
          {Intrinsic::x86_avx512_mask_fixupimm_ps_128, Intrinsic::x86_avx512_mask_fixupimm_ps_256, Intrinsic::x86_avx512_mask_fixupimm_ps_512},
          {Intrinsic::x86_avx512_mask_fixupimm_pd_128, Intrinsic::x86_avx512_mask_fixupimm_pd_256, Intrinsic::x86_avx512_mask_fixupimm_pd_512}};
      // The table has 4 bits per class of input. Class 1 is "signalling NaN", response 2 "quiet it", response 0 "keep the destination".
      Value* table = ConstantInt::get(with_lanes(f64 ? b_.getInt64Ty() : b_.getInt32Ty(), n), 0x20);
      SmallVector<Value*, 6> args{v[0], v[0], table, i32(0), mask_all(n)};
      if (full) args.push_back(i32(4));
      return call(kIds[f64][full ? 2 : n * (f64 ? 2 : 1) == 8 ? 1 : 0], args);
    });
  }
  Value* min_max_avx(Value* x, Value* y, bool max, bool f64) {
    const unsigned n = lanes_of(x->getType());
    const bool wide = n * (f64 ? 2 : 1) == 8;
    static constexpr Intrinsic::ID kIds[2][2][2] = {{{Intrinsic::x86_sse_min_ps, Intrinsic::x86_avx_min_ps_256}, {Intrinsic::x86_sse2_min_pd, Intrinsic::x86_avx_min_pd_256}},
                                                    {{Intrinsic::x86_sse_max_ps, Intrinsic::x86_avx_max_ps_256}, {Intrinsic::x86_sse2_max_pd, Intrinsic::x86_avx_max_pd_256}}};
    const Intrinsic::ID id = kIds[max][f64][wide];
    // The second operand wins between zeros, so the one that must win between -0 and +0 goes there: for min the negative one, for max the positive one.
    Type* bits = with_lanes(b_.getIntNTy(f64 ? 64 : 32), n);
    Value* negative = b_.CreateICmpSLT(b_.CreateBitCast(x, bits), Constant::getNullValue(bits));
    Value* first = max ? b_.CreateSelect(negative, x, y) : b_.CreateSelect(negative, y, x);
    Value* second = max ? b_.CreateSelect(negative, y, x) : b_.CreateSelect(negative, x, y);
    Value* r = call(id, {first, second});
    // The second operand also wins if it is a NaN, which it must not. min(first, first) is `first`, flushed if the mode says so.
    return b_.CreateSelect(b_.CreateFCmpUNO(second, second), call(id, {first, first}), r);
  }

  // --- directed rounding
  static unsigned rounding_control(Round r) { return r == Round::Down ? 1 : r == Round::Up ? 2 : r == Round::Zero ? 3 : 0; }
  Value* embedded(Round r) { return i32(rounding_control(r) | 8); }  // _MM_FROUND_NO_EXC

  Value* directed(const IntrInfo& info) {
    const bool f64 = info.ty == Ty::F64;
    if (!f64 && info.ty != Ty::F32) return nullptr;
    SmallVector<Value*, 3> args(call_->args());
    const bool divide = info.op == Op::Div;
    if (avx512_) {
      return in_chunks(args, f64 ? 8 : 16, f64 ? 8 : 16, [&](ArrayRef<Value*> v) -> Value* {
        SmallVector<Value*, 4> a(v);
        a.push_back(embedded(info.round));
        switch (info.op) {
          case Op::Add: return call(f64 ? Intrinsic::x86_avx512_add_pd_512 : Intrinsic::x86_avx512_add_ps_512, a);
          case Op::Sub: return call(f64 ? Intrinsic::x86_avx512_sub_pd_512 : Intrinsic::x86_avx512_sub_ps_512, a);
          case Op::Mul: return call(f64 ? Intrinsic::x86_avx512_mul_pd_512 : Intrinsic::x86_avx512_mul_ps_512, a);
          case Op::Div: return call(f64 ? Intrinsic::x86_avx512_div_pd_512 : Intrinsic::x86_avx512_div_ps_512, a);
          case Op::Fma: return call(f64 ? Intrinsic::x86_avx512_vfmadd_pd_512 : Intrinsic::x86_avx512_vfmadd_ps_512, a);
          default: return call(f64 ? Intrinsic::x86_avx512_sqrt_pd_512 : Intrinsic::x86_avx512_sqrt_ps_512, a);
        }
      }, divide);
    }
    const std::string suffix = f64 ? "pd " : "ps ";
    return in_chunks(args, f64 ? 4 : 8, f64 ? 4 : 8, [&](ArrayRef<Value*> v) -> Value* {
      switch (info.op) {
        case Op::Add: return in_mode(info.round, "vadd" + suffix + "$2, $1, $0", "=x,x,x", v, v[0]->getType());
        case Op::Sub: return in_mode(info.round, "vsub" + suffix + "$2, $1, $0", "=x,x,x", v, v[0]->getType());
        case Op::Mul: return in_mode(info.round, "vmul" + suffix + "$2, $1, $0", "=x,x,x", v, v[0]->getType());
        case Op::Div: return in_mode(info.round, "vdiv" + suffix + "$2, $1, $0", "=x,x,x", v, v[0]->getType());
        case Op::Fma: return in_mode(info.round, "vfmadd213" + suffix + "$3, $2, $0", "=x,0,x,x", v, v[0]->getType());
        default: return in_mode(info.round, "vsqrt" + suffix + "$1, $0", "=x,x", v, v[0]->getType());
      }
    }, divide);
  }

  // One instruction under another rounding mode. The mode register is switched inside a single piece of assembly, so that LLVM cannot move anything in between.
  Value* in_mode(Round r, const std::string& instruction, const std::string& constraints, ArrayRef<Value*> args, Type* result) {
    IRBuilder<> top(&*call_->getFunction()->getEntryBlock().getFirstInsertionPt());
    Value* old_mode = top.CreateAlloca(top.getInt32Ty());
    Value* new_mode = top.CreateAlloca(top.getInt32Ty());
    call(Intrinsic::x86_sse_stmxcsr, {old_mode});
    Value* m = b_.CreateLoad(b_.getInt32Ty(), old_mode);
    b_.CreateStore(b_.CreateOr(b_.CreateAnd(m, i32(~0x6000u)), i32(rounding_control(r) << 13)), new_mode);
    SmallVector<Value*, 5> operands(args);
    operands.push_back(new_mode);
    operands.push_back(old_mode);
    SmallVector<Type*, 5> types;
    for (Value* v : operands) types.push_back(v->getType());
    const size_t n = args.size() + 1;  // operand number of the first memory operand
    const std::string text = "vldmxcsr $" + std::to_string(n) + "\n\t" + instruction + "\n\tvldmxcsr $" + std::to_string(n + 1);
    auto* code = InlineAsm::get(FunctionType::get(result, types, false), text, constraints + ",*m,*m", /*hasSideEffects=*/false);
    CallInst* c = b_.CreateCall(code, operands);
    for (size_t k = args.size(); k < operands.size(); k++) c->addParamAttr(unsigned(k), Attribute::get(c->getContext(), Attribute::ElementType, b_.getInt32Ty()));
    return c;
  }

  Value* convert(Value* x, const IntrInfo& info) {
    Type* to = call_->getType();
    if (is_float(info.src)) {
      if (info.ty == Ty::F32 && info.src == Ty::F64) return f64_to_f32(x, info.round);
      if (info.ty == Ty::F16 && info.src == Ty::F32) return f32_to_f16(x, info.round);
      // Rounding twice in the same direction is rounding once.
      if (info.ty == Ty::F16 && info.src == Ty::F64) return f32_to_f16(f64_to_f32(x, info.round), info.round);
      return size_of(info.ty) > size_of(info.src) ? b_.CreateFPExt(x, to) : nullptr;
    }
    auto plain = [&](Type* t) { return info.is_signed ? b_.CreateSIToFP(x, t) : b_.CreateUIToFP(x, t); };
    if (info.ty == Ty::F16) {
      IntrInfo first = info;
      first.ty = Ty::F32;
      return f32_to_f16(int_to_float(x, first, x->getType()->getWithNewType(b_.getFloatTy())), info.round);
    }
    if (size_of(info.src) <= 2 || (size_of(info.src) == 4 && info.ty == Ty::F64)) return plain(to);  // exact
    return int_to_float(x, info, to);
  }
  Value* f64_to_f32(Value* x, Round r) {
    if (avx512_) {
      return in_chunks({x}, 8, 8, [&](ArrayRef<Value*> v) {
        return call(Intrinsic::x86_avx512_mask_cvtpd2ps_512, {v[0], PoisonValue::get(with_lanes(b_.getFloatTy(), 8)), mask_all(8), embedded(r)});
      });
    }
    return in_chunks({x}, 4, 4, [&](ArrayRef<Value*> v) { return in_mode(r, "vcvtpd2psy $1, $0", "=x,x", v, with_lanes(b_.getFloatTy(), 4)); });
  }
  Value* f32_to_f16(Value* x, Round r) {  // the rounding mode is an operand of the instruction on every CPU
    Value* bits = in_chunks({x}, 8, 8, [&](ArrayRef<Value*> v) { return call(Intrinsic::x86_vcvtps2ph_256, {v[0], i32(rounding_control(r))}); });
    return b_.CreateBitCast(bits, x->getType()->getWithNewType(b_.getHalfTy()));
  }
  // 32- and 64-bit integers to f32 and f64, inexact.
  Value* int_to_float(Value* x, const IntrInfo& info, Type* to) {
    const bool src64 = size_of(info.src) == 8, f64 = info.ty == Ty::F64;
    if (size_of(info.src) <= 2) return info.is_signed ? b_.CreateSIToFP(x, to) : b_.CreateUIToFP(x, to);
    if (avx512_) {
      const unsigned n = src64 ? 8 : 16;
      return in_chunks({x}, n, n, [&](ArrayRef<Value*> v) {
        Type* result = with_lanes(to, n);
        return call(info.is_signed ? Intrinsic::x86_avx512_sitofp_round : Intrinsic::x86_avx512_uitofp_round, {v[0], embedded(info.round)}, {result, v[0]->getType()});
      });
    }
    auto one = [&](Value* v) -> Value* {
      Type* i64 = b_.getInt64Ty();
      Type* result = with_lanes(to, f64 ? 2 : 4);
      const std::string text = std::string("vxorps $0, $0, $0\n\tvcvtsi2s") + (f64 ? "d" : "s") + "q $1, $0, $0";
      auto signed64 = [&](Value* s) { return b_.CreateExtractElement(in_mode(info.round, text, "=&x,r", {s}, result), uint64_t(0)); };
      if (!src64) return signed64(info.is_signed ? b_.CreateSExt(v, i64) : b_.CreateZExt(v, i64));
      if (info.is_signed) return signed64(v);
      // Above 2^63: halve, keeping the lost bit as a sticky one, and double the result, which is exact.
      Value* big = b_.CreateICmpSLT(v, b_.getInt64(0));
      Value* half = b_.CreateOr(b_.CreateLShr(v, 1), b_.CreateAnd(v, 1));
      Value* r = signed64(b_.CreateSelect(big, half, v));
      return b_.CreateSelect(big, b_.CreateFAdd(r, r), r);
    };
    if (!x->getType()->isVectorTy()) return one(x);
    Value* all = PoisonValue::get(to);
    for (unsigned k = 0; k < lanes_of(x->getType()); k++) all = b_.CreateInsertElement(all, one(b_.CreateExtractElement(x, k)), k);
    return all;
  }

  // --- approximate functions belong to mathlib, which defines the scalar ones when it links. Vectors are declared here, 16 (or 8) lanes at a time.
  Value* approx() {
    Type* t = call_->getType();
    if (!t->isVectorTy()) return nullptr;
    StringRef name = call_->getCalledFunction()->getName();
    name = name.take_front(name.rfind(".v"));
    const bool f64 = t->getScalarType()->isDoubleTy();
    Module& m = *call_->getModule();
    if (!mathlib::declare_vector(m, {name.data(), name.size()}, f64 ? 8 : 16)) {
      Value* all = PoisonValue::get(t);
      FunctionCallee scalar = m.getOrInsertFunction(name, FunctionType::get(t->getScalarType(), {t->getScalarType()}, false));
      for (unsigned k = 0; k < lanes_of(t); k++) all = b_.CreateInsertElement(all, b_.CreateCall(scalar, {b_.CreateExtractElement(call_->getArgOperand(0), k)}), k);
      return all;
    }
    return in_chunks({call_->getArgOperand(0)}, f64 ? 2 : 4, f64 ? 8 : 16, [&](ArrayRef<Value*> v) -> Value* {
      const unsigned n = lanes_of(v[0]->getType());
      Function* f = mathlib::declare_vector(m, {name.data(), name.size()}, n);
      return b_.CreateCall(f, {v[0], Constant::getAllOnesValue(with_lanes(b_.getInt1Ty(), n))});
    });
  }

  // --- address classification, in the scalar kernel only: there %shared is the second argument and the allocas are the thread's private memory. A back end that
  // still has such calls after vectorising must know where it keeps the two.
  Value* address_space(Intr id) {
    Function& f = *call_->getFunction();
    const bool kernel = f.arg_size() == 2 && f.getArg(0)->getType()->isPointerTy() && f.getArg(1)->getType()->isPointerTy() && f.getReturnType()->isVoidTy();
    if (!kernel || call_->getType()->isVectorTy()) return nullptr;
    Value* p = call_->getArgOperand(0);
    Type* i64 = b_.getInt64Ty();
    auto inside = [&](Value* base, Value* size) { return b_.CreateICmpULT(b_.CreateSub(p, b_.CreatePtrToInt(base, i64)), size); };
    auto shared = [&]() -> Value* {
      FunctionCallee size = f.getParent()->getOrInsertFunction("gw.sharedsize", FunctionType::get(i64, false));
      return inside(f.getArg(1), b_.CreateCall(size));
    };
    auto local = [&]() -> Value* {
      Value* any = b_.getFalse();
      for (Instruction& i : f.getEntryBlock()) {
        auto* a = dyn_cast<AllocaInst>(&i);
        const auto size = a ? a->getAllocationSize(f.getParent()->getDataLayout()) : std::nullopt;
        if (size) any = b_.CreateOr(any, inside(a, b_.getInt64(size->getFixedValue())));
      }
      return any;
    };
    if (id == Intr::IsShared) return shared();
    if (id == Intr::IsLocal) return local();
    return b_.CreateNot(b_.CreateOr(shared(), local()));
  }

  IRBuilder<> b_;
  CallInst* call_;
  bool avx512_;
};

// "gw.fmin.f32.v16" -> "gw.fmin.f32"
StringRef without_lanes(StringRef name) {
  const size_t dot = name.rfind(".v");
  if (dot == StringRef::npos) return name;
  const StringRef digits = name.drop_front(dot + 2);
  return !digits.empty() && all_of(digits, isDigit) ? name.take_front(dot) : name;
}

}  // namespace

void expand_arithmetic_intrinsics(Module& m) {
  SmallVector<Function*, 16> callees;
  for (Function& f : m) if (f.isDeclaration() && f.getName().starts_with("gw.")) callees.push_back(&f);
  for (Function* callee : callees) {
    const StringRef name = without_lanes(callee->getName());
    const IntrInfo info = ir::parse({name.data(), name.size()});
    if (info.id < Intr::FMin || info.id > Intr::IsGlobal) continue;
    for (User* u : make_early_inc_range(callee->users())) {
      auto* call = dyn_cast<CallInst>(u);
      if (!call || call->getCalledFunction() != callee) continue;
      const StringRef features = call->getFunction()->getFnAttribute("target-features").getValueAsString();
      const bool avx512 = features.contains("+avx512dq") && features.contains("+avx512vl");
      Value* v = Expander(call, avx512).expand(info);
      if (!v) continue;
      v->takeName(call);
      call->replaceAllUsesWith(v);
      call->eraseFromParent();
    }
    if (callee->use_empty()) callee->eraseFromParent();
  }
}

}  // namespace gw::jit
