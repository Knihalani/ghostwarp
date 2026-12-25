#include "mathlib/widen.h"

#include <llvm/Analysis/VectorUtils.h>
#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/IR/IntrinsicsX86.h>
#include <llvm/IR/MDBuilder.h>
#include <llvm/Support/Error.h>

#include <algorithm>
#include <bit>

#include "mathlib/host_paths.h"

// Embedded by gw_bitcode() in CMakeLists.txt.
extern "C" const unsigned char gw_mathlib_bitcode[];
extern "C" const unsigned long gw_mathlib_bitcode_size;

namespace gw::mathlib {

using namespace llvm;

// ---- Library ------------------------------------------------------------------------------------------------------------------------------------------------------------

Library::Library(LLVMContext& ctx) {
  const StringRef bytes(reinterpret_cast<const char*>(gw_mathlib_bitcode), gw_mathlib_bitcode_size);
  auto m = getLazyBitcodeModule(MemoryBufferRef(bytes, "mathlib"), ctx);
  if (m) module_ = std::move(*m);
  else error_ = "math library: " + toString(m.takeError());
}

Function* Library::find(StringRef name) {
  Function* f = module_ ? module_->getFunction(name) : nullptr;
  if (!f) return nullptr;
  if (llvm::Error e = f->materialize()) {
    error_ = "math library, " + name.str() + ": " + toString(std::move(e));
    return nullptr;
  }
  return f->isDeclaration() ? nullptr : f;
}

// ---- Widener: values and plain instructions ----------------------------------------------------------------------------------------------------------------------------

Widener::Widener(Module& target, Library& library, Isa isa, Shape shape, const AttrBuilder& function_attributes)
    : m_(target), library_(library), isa_(isa), shape_(shape), attributes_(function_attributes) {}

Value* Widener::fail(const Twine& why) {
  if (error_.empty()) error_ = why.str();
  return nullptr;
}

Type* Widener::widened(Type* scalar) const {
  if (shape_.scalar || scalar->isVoidTy() || scalar->isPointerTy()) return scalar;
  return FixedVectorType::get(scalar, shape_.lanes);
}

Value* Widener::operand(const Values& values, Value* v) {
  if (auto it = values.find(v); it != values.end()) return it->second;
  auto* c = dyn_cast<Constant>(v);
  if (!c) return fail("value without a definition");
  return shape_.scalar || c->getType()->isPointerTy() ? c : ConstantVector::getSplat(ElementCount::getFixed(shape_.lanes), c);
}

bool Widener::emit(IRBuilder<>& b, Function& source, ArrayRef<Value*> args, Value* active, SmallVectorImpl<Value*>* results) {
  if (source.size() != 1) return fail(source.getName() + " has branches"), false;
  Values values;
  size_t next = 0;
  for (Argument& a : source.args()) if (!a.getType()->isPointerTy()) values[&a] = args[next++];

  auto get = [&](Value* v) { return operand(values, v); };
  results->clear();
  for (Instruction& i : source.front()) {
    Value* r = nullptr;
    if (auto* x = dyn_cast<BinaryOperator>(&i)) r = b.CreateBinOp(x->getOpcode(), get(x->getOperand(0)), get(x->getOperand(1)));
    else if (isa<UnaryOperator>(i)) r = b.CreateFNeg(get(i.getOperand(0)));
    else if (auto* x = dyn_cast<CastInst>(&i)) r = b.CreateCast(x->getOpcode(), get(x->getOperand(0)), widened(x->getType()));
    else if (auto* x = dyn_cast<CmpInst>(&i)) r = b.CreateCmp(x->getPredicate(), get(x->getOperand(0)), get(x->getOperand(1)));
    else if (auto* x = dyn_cast<SelectInst>(&i)) r = b.CreateSelect(get(x->getCondition()), get(x->getTrueValue()), get(x->getFalseValue()));
    else if (isa<FreezeInst>(i)) r = b.CreateFreeze(get(i.getOperand(0)));
    else if (auto* x = dyn_cast<CallInst>(&i)) r = call(b, *x, values, active);
    else if (auto* x = dyn_cast<StoreInst>(&i)) {  // *result = value, in any order
      auto* p = dyn_cast<Argument>(x->getPointerOperand());
      if (!p) return fail(source.getName() + " stores to memory"), false;
      const size_t k = p->getArgNo() - args.size();
      if (results->size() <= k) results->resize(k + 1);
      r = (*results)[k] = get(x->getValueOperand());
    } else if (auto* x = dyn_cast<ReturnInst>(&i)) {
      if (Value* v = x->getReturnValue()) results->push_back(get(v));
      break;
    } else {
      return fail(source.getName() + ": cannot widen " + i.getOpcodeName()), false;
    }
    if (!r) return false;
    values[&i] = r;
  }
  return error_.empty();
}

Value* Widener::intrinsic(IRBuilder<>& b, CallInst& c, ArrayRef<Value*> wide) {
  const Intrinsic::ID id = c.getIntrinsicID();
  if (id == Intrinsic::is_fpclass || isTriviallyVectorizable(id)) {
    SmallVector<Value*, 4> args(wide.begin(), wide.end());
    SmallVector<Type*, 2> overloads;
    if (isVectorIntrinsicWithOverloadTypeAtArg(id, -1)) overloads.push_back(widened(c.getType()));
    for (unsigned i = 0; i < c.arg_size(); i++) {
      if (id == Intrinsic::is_fpclass ? i == 1 : isVectorIntrinsicWithScalarOpAtArg(id, i)) args[i] = c.getArgOperand(i);
      if (id == Intrinsic::is_fpclass ? i == 0 : isVectorIntrinsicWithOverloadTypeAtArg(id, int(i))) overloads.push_back(args[i]->getType());
    }
    return b.CreateCall(Intrinsic::getDeclaration(&m_, id, overloads), args);
  }
  return fail("cannot widen " + c.getCalledFunction()->getName());
}

// Calls to intrinsics, to operations of ops.h ("gwop_"), and to slow paths ("gwguard_", "gwhost_"; the condition is the last argument).
Value* Widener::call(IRBuilder<>& b, CallInst& c, const Values& values, Value* active) {
  Function* callee = c.getCalledFunction();
  if (!callee) return fail("indirect call");
  StringRef name = callee->getName();
  if (name.consume_front("gwop_table_")) {
    auto* size = cast<ConstantInt>(c.getArgOperand(2));
    return table(b, cast<Constant>(c.getArgOperand(0)), operand(values, c.getArgOperand(1)), uint32_t(size->getZExtValue()), c.getType());
  }
  SmallVector<Value*, 5> args;
  for (Value* a : c.args()) {
    args.push_back(operand(values, a));
    if (!args.back()) return nullptr;
  }
  if (callee->isIntrinsic()) return intrinsic(b, c, args);
  if (name.consume_front("gwop_")) return operation(b, name, args);
  const bool guarded = name.consume_front("gwguard_"), on_host = !guarded && name.consume_front("gwhost_");
  if (!guarded && !on_host) return fail("unknown function " + name);
  Value* rare = args.pop_back_val();
  if (active) rare = b.CreateAnd(rare, active);
  return slow_path(b, c, name, on_host, args, rare);
}

// ---- slow paths -----------------------------------------------------------------------------------------------------------------------------------------------------------

// if (any lane is rare) result = slow(args); the caller selects by lane. Lanes that are not rare hold garbage.
Value* Widener::slow_path(IRBuilder<>& b, CallInst& c, StringRef name, bool on_host, ArrayRef<Value*> args, Value* rare) {
  constexpr size_t kInlineLimit = 8;  // instructions
  Type* type = widened(c.getType());
  Value* any = shape_.scalar ? rare : b.CreateOrReduce(rare);
  LLVMContext& ctx = m_.getContext();
  BasicBlock* before = b.GetInsertBlock();
  BasicBlock* slow = BasicBlock::Create(ctx, "math.slow", before->getParent());
  BasicBlock* after = BasicBlock::Create(ctx, "math.fast", before->getParent());
  b.CreateCondBr(any, slow, after, MDBuilder(ctx).createBranchWeights(1, 100000));

  b.SetInsertPoint(slow);
  Value* result = nullptr;
  if (on_host) {
    result = call_host_loop(b, name, type, args, rare);
  } else {
    Function* source = library_.find(("gwslow_" + name).str());
    if (!source) return fail("no slow path " + name + library_.error());
    SmallVector<Value*, 2> results;
    if (source->size() == 1 && source->front().size() <= kInlineLimit) {
      if (!emit(b, *source, args, rare, &results)) return nullptr;
      result = results[0];
    } else {
      Function* f = slow_function(*source);
      if (!f) return nullptr;
      SmallVector<Value*, 5> all(args.begin(), args.end());
      all.push_back(rare);
      result = b.CreateCall(f, all);
    }
  }
  if (!result) return nullptr;
  BasicBlock* slow_end = b.GetInsertBlock();
  b.CreateBr(after);
  b.SetInsertPoint(after);
  PHINode* phi = b.CreatePHI(type, 2);
  phi->addIncoming(PoisonValue::get(type), before);
  phi->addIncoming(result, slow_end);
  return phi;
}

// The widened form of a slow path as a function of its own, shared by all users of the module: T name(args..., <lanes x i1> active).
Function* Widener::slow_function(Function& source) {
  const std::string name = (source.getName() + (shape_.scalar ? Twine(".scalar") : ".v" + Twine(shape_.lanes))).str();
  if (Function* f = m_.getFunction(name)) return f;
  SmallVector<Type*, 5> params;
  for (Argument& a : source.args()) params.push_back(widened(a.getType()));
  params.push_back(widened(Type::getInt1Ty(m_.getContext())));
  auto* f = Function::Create(FunctionType::get(widened(source.getReturnType()), params, false), GlobalValue::InternalLinkage, name, m_);
  f->addFnAttrs(attributes_);
  f->addFnAttr(Attribute::NoInline);
  f->addFnAttr(Attribute::Cold);
  f->setDoesNotThrow();
  f->setWillReturn();
  f->setDoesNotAccessMemory();
  IRBuilder<> b(BasicBlock::Create(m_.getContext(), "", f));
  SmallVector<Value*, 5> args;
  for (Argument& a : f->args()) args.push_back(&a);
  Value* active = args.pop_back_val();
  SmallVector<Value*, 2> results;
  if (!emit(b, source, args, active, &results)) return nullptr;
  b.CreateRet(results[0]);
  return f;
}

// See HostLoop in host_paths.h.
Value* Widener::call_host_loop(IRBuilder<>& b, StringRef name, Type* result, ArrayRef<Value*> args, Value* rare) {
  LLVMContext& ctx = m_.getContext();
  auto* i64 = b.getInt64Ty();
  BasicBlock& entry = b.GetInsertBlock()->getParent()->getEntryBlock();
  IRBuilder<> at_entry(&entry, entry.begin());
  Value* data = at_entry.CreateAlloca(ArrayType::get(i64, kHostLanes * args.size()), nullptr, "math.lanes");

  auto slot = [&](size_t argument, uint32_t lane) { return b.CreateConstInBoundsGEP1_64(i64, data, argument * kHostLanes + lane); };
  for (size_t k = 0; k < args.size(); k++)
    for (uint32_t l = 0; l < shape_.lanes; l++) b.CreateStore(shape_.scalar ? args[k] : b.CreateExtractElement(args[k], l), slot(k, l));
  Value* mask = shape_.scalar ? rare : b.CreateBitCast(rare, b.getIntNTy(shape_.lanes));
  mask = b.CreateZExt(mask, i64);

  auto* type = FunctionType::get(b.getVoidTy(), {PointerType::get(ctx, 0), i64}, false);
  auto* f = cast<Function>(m_.getOrInsertFunction(("gwhost_" + name).str(), type).getCallee());
  f->setDoesNotThrow();
  f->setWillReturn();
  f->setOnlyAccessesArgMemory();
  b.CreateCall(f, {data, mask});

  if (shape_.scalar) return b.CreateLoad(result, slot(0, 0));
  Value* r = PoisonValue::get(result);
  for (uint32_t l = 0; l < shape_.lanes; l++) r = b.CreateInsertElement(r, b.CreateLoad(cast<VectorType>(result)->getElementType(), slot(0, l)), l);
  return r;
}

// ---- operations of ops.h ----------------------------------------------------------------------------------------------------------------------------------------------------

uint32_t Widener::register_bits(Type* element) const {
  const uint32_t all = uint32_t(shape_.lanes * element->getPrimitiveSizeInBits().getFixedValue());
  return std::clamp(std::bit_ceil(all), 128u, shape_.max_bits);
}
uint32_t Widener::lanes_per_register(Type* element) const { return register_bits(element) / uint32_t(element->getPrimitiveSizeInBits().getFixedValue()); }

Value* Widener::in_pieces(IRBuilder<>& b, ArrayRef<Value*> args, uint32_t lanes, function_ref<Value*(ArrayRef<Value*>)> f) {
  if (shape_.lanes <= lanes) {  // one register, padded if it is not full
    if (shape_.lanes == lanes) return f(args);
    SmallVector<int, 16> pad, unpad;
    for (uint32_t i = 0; i < lanes; i++) pad.push_back(i < shape_.lanes ? int(i) : PoisonMaskElem);
    for (uint32_t i = 0; i < shape_.lanes; i++) unpad.push_back(int(i));
    SmallVector<Value*, 3> padded;
    for (Value* a : args) padded.push_back(b.CreateShuffleVector(a, pad));
    return b.CreateShuffleVector(f(padded), unpad);
  }
  SmallVector<Value*, 4> parts;
  for (uint32_t first = 0; first < shape_.lanes; first += lanes) {
    SmallVector<Value*, 3> piece;
    for (Value* a : args) piece.push_back(b.CreateExtractVector(FixedVectorType::get(a->getType()->getScalarType(), lanes), a, b.getInt64(first)));
    parts.push_back(f(piece));
  }
  return concatenateVectors(b, parts);
}

Value* Widener::operation(IRBuilder<>& b, StringRef name, ArrayRef<Value*> args) {
  if (isa_ >= Isa::Avx512Base && !shape_.scalar) return avx512_operation(b, name, args);
  Function* definition = library_.find(("gwgeneric_" + name).str());
  if (!definition) return fail("no operation " + name + library_.error());
  SmallVector<Value*, 2> results;
  if (!emit(b, *definition, args, nullptr, &results)) return nullptr;
  return results[0];
}

namespace {
// The three widths of an AVX-512 intrinsic, for float and double.
struct Family { Intrinsic::ID f32[3], f64[3]; };
constexpr int width_index(uint32_t bits) { return bits == 512 ? 2 : bits == 256 ? 1 : 0; }
#define GW_FAMILY(name) \
  Family{{Intrinsic::x86_avx512_##name##_ps_128, Intrinsic::x86_avx512_##name##_ps_256, Intrinsic::x86_avx512_##name##_ps_512}, \
         {Intrinsic::x86_avx512_##name##_pd_128, Intrinsic::x86_avx512_##name##_pd_256, Intrinsic::x86_avx512_##name##_pd_512}}
constexpr Family kScalef = GW_FAMILY(mask_scalef), kGetexp = GW_FAMILY(mask_getexp), kGetmant = GW_FAMILY(mask_getmant), kReduce = GW_FAMILY(mask_reduce);
constexpr Family kTwoRegisters = GW_FAMILY(vpermi2var);
constexpr Family kClassify = GW_FAMILY(fpclass), kReciprocal14 = GW_FAMILY(rcp14), kReciprocalRoot14 = GW_FAMILY(rsqrt14);
#undef GW_FAMILY
}  // namespace

Value* Widener::avx512_operation(IRBuilder<>& b, StringRef name, ArrayRef<Value*> args) {
  Type* element = args[0]->getType()->getScalarType();
  const uint32_t lanes = lanes_per_register(element);
  const int w = width_index(register_bits(element));
  auto id = [&](const Family& f) { return element->isFloatTy() ? f.f32[w] : f.f64[w]; };
  // <op>(args..., pass-through, mask [, rounding]): unmasked, current rounding mode.
  auto masked = [&](const Family& f, ArrayRef<Value*> a) {
    SmallVector<Value*, 6> all(a.begin(), a.end());
    all.push_back(Constant::getNullValue(a[0]->getType()));
    all.push_back(ConstantInt::getSigned(b.getIntNTy(std::max(lanes, 8u)), -1));
    if (w == 2) all.push_back(b.getInt32(4));
    return b.CreateCall(Intrinsic::getDeclaration(&m_, id(f)), all);
  };
  auto estimate = [&](const Family& f, Value* x) {
    return b.CreateCall(Intrinsic::getDeclaration(&m_, id(f)), {x, Constant::getNullValue(x->getType()), ConstantInt::getSigned(b.getIntNTy(std::max(lanes, 8u)), -1)});
  };
  constexpr int kInterval75 = 3, kNanIfNegative = 2 << 2;  // vgetmantps: [0.75, 1.5), quiet NaN for x < 0
  auto mantissa = [&](Value* x) { return masked(kGetmant, {x, b.getInt32(kInterval75 | kNanIfNegative)}); };

  if (name.starts_with("scale_by_power")) return in_pieces(b, args, lanes, [&](ArrayRef<Value*> a) { return masked(kScalef, a); });
  if (name.starts_with("mantissa75")) return in_pieces(b, args, lanes, [&](ArrayRef<Value*> a) { return mantissa(a[0]); });
  if (name.starts_with("centred_fraction")) return in_pieces(b, args, lanes, [&](ArrayRef<Value*> a) { return masked(kReduce, {a[0], b.getInt32(0)}); });
  if (name.starts_with("exponent75")) {
    return in_pieces(b, args, lanes, [&](ArrayRef<Value*> a) -> Value* {
      return b.CreateFSub(masked(kGetexp, {a[0]}), masked(kGetexp, {mantissa(a[0])}));  // the second term is 0 or -1
    });
  }
  if (name.starts_with("reciprocal14")) return in_pieces(b, args, lanes, [&](ArrayRef<Value*> a) { return estimate(kReciprocal14, a[0]); });
  if (name.starts_with("reciprocal_root14")) return in_pieces(b, args, lanes, [&](ArrayRef<Value*> a) { return estimate(kReciprocalRoot14, a[0]); });
  if (name.starts_with("is_unusual")) {
    constexpr int kNanZeroInfSubnormal = 0x01 | 0x02 | 0x04 | 0x08 | 0x10 | 0x20 | 0x80;
    return in_pieces(b, args, lanes, [&](ArrayRef<Value*> a) -> Value* {
      return b.CreateCall(Intrinsic::getDeclaration(&m_, id(kClassify)), {a[0], b.getInt32(kNanZeroInfSubnormal)});
    });
  }
  return fail("no AVX-512 form of " + name);
}

// ---- tables --------------------------------------------------------------------------------------------------------------------------------------------------------------------

GlobalVariable* Widener::import_table(GlobalVariable* g) {
  const std::string name = "gw.math." + g->getName().str();
  if (GlobalVariable* have = m_.getGlobalVariable(name, true)) return have;
  auto* copy = new GlobalVariable(m_, g->getValueType(), true, GlobalValue::InternalLinkage, g->getInitializer(), name);
  copy->setUnnamedAddr(GlobalValue::UnnamedAddr::Global);
  copy->setAlignment(Align(64));
  return copy;
}

Value* Widener::table(IRBuilder<>& b, Constant* scalar_table, Value* index, uint32_t entries, Type* element) {
  APInt offset(64, 0);  // of a row in a two-dimensional table
  auto* g = dyn_cast<GlobalVariable>(scalar_table->stripAndAccumulateConstantOffsets(m_.getDataLayout(), offset, true));
  if (!g || !g->hasInitializer()) return fail("table is not a constant array");
  Value* t = import_table(g);
  if (!offset.isZero()) t = b.CreateInBoundsGEP(b.getInt8Ty(), t, b.getInt64(offset.getZExtValue()));
  const uint32_t lanes = shape_.scalar ? 0 : lanes_per_register(element);
  const bool permute_f32 = isa_ == Isa::Avx2 && element->isFloatTy() && lanes == 8;
  const bool permute = isa_ >= Isa::Avx512Base || permute_f32;
  if (shape_.scalar || !permute || entries > 8 * lanes || entries < lanes) return table_from_memory(b, t, entries, index, element);
  return in_pieces(b, {index}, lanes, [&](ArrayRef<Value*> a) { return table_in_registers(b, t, 0, entries, a[0], element); });
}

// Entries [first, first + entries), a multiple of the register length, selected by the low bits of `index`, one register.
Value* Widener::table_in_registers(IRBuilder<>& b, Value* t, uint32_t first, uint32_t entries, Value* index, Type* element) {
  const uint32_t lanes = lanes_per_register(element);
  auto* type = FixedVectorType::get(element, lanes);
  auto load = [&](uint32_t at) { return b.CreateAlignedLoad(type, b.CreateConstInBoundsGEP1_64(element, t, at), Align(register_bits(element) / 8)); };
  if (isa_ >= Isa::Avx512Base) {
    if (entries == lanes) {
      if (lanes == 16) return b.CreateCall(Intrinsic::getDeclaration(&m_, Intrinsic::x86_avx512_permvar_sf_512), {load(first), index});
      if (lanes == 8 && element->isDoubleTy()) return b.CreateCall(Intrinsic::getDeclaration(&m_, Intrinsic::x86_avx512_permvar_df_512), {load(first), index});
    }
    if (entries <= 2 * lanes) {
      const int w = width_index(register_bits(element));
      Value* low = load(first);
      Value* high = entries == lanes ? low : load(first + lanes);
      return b.CreateCall(Intrinsic::getDeclaration(&m_, element->isFloatTy() ? kTwoRegisters.f32[w] : kTwoRegisters.f64[w]), {low, index, high});
    }
  } else if (entries == lanes) {  // AVX2, eight floats
    return b.CreateCall(Intrinsic::getDeclaration(&m_, Intrinsic::x86_avx2_permps), {load(first), index});
  }
  Value* low = table_in_registers(b, t, first, entries / 2, index, element);
  Value* high = table_in_registers(b, t, first + entries / 2, entries / 2, index, element);
  Constant* bit = ConstantInt::get(index->getType(), entries / 2);
  return b.CreateSelect(b.CreateICmpEQ(b.CreateAnd(index, bit), Constant::getNullValue(index->getType())), low, high);
}

Value* Widener::table_from_memory(IRBuilder<>& b, Value* t, uint32_t entries, Value* index, Type* element) {
  Value* masked = b.CreateAnd(index, ConstantInt::get(index->getType(), entries - 1));
  auto entry = [&](Value* i) { return b.CreateLoad(element, b.CreateInBoundsGEP(element, t, b.CreateZExtOrTrunc(i, b.getInt64Ty()))); };
  if (shape_.scalar) return entry(masked);
  Value* r = PoisonValue::get(widened(element));
  for (uint32_t l = 0; l < shape_.lanes; l++) r = b.CreateInsertElement(r, entry(b.CreateExtractElement(masked, l)), l);
  return r;
}

}  // namespace gw::mathlib
