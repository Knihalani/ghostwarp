#include "ptx/flush.h"

#include <llvm/Analysis/InstructionSimplify.h>
#include <llvm/Analysis/ValueTracking.h>
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/IntrinsicInst.h>
#include <llvm/IR/Module.h>
#include <llvm/IR/PatternMatch.h>
#include <llvm/Transforms/Utils/Local.h>

#include "base/kernel_ir.h"

namespace gw::ptx {
namespace {

enum class Sensitivity { None, Flushes, Keeps };

// What an instruction says about subnormal fp32 numbers. None: MXCSR does not matter for it.
Sensitivity sensitivity(const Inst& i) {
  const bool f32 = i.type == Type::F32 || i.type == Type::F32x2 || i.type2 == Type::F32;
  const bool bf16 = i.type == Type::BF16 || i.type == Type::BF16x2;  // computed in f32, but never .ftz
  if (!f32 && !bf16) return Sensitivity::None;
  switch (i.op) {
    case Op::Add: case Op::Sub: case Op::Mul: case Op::Mad: case Op::Fma: case Op::Div: case Op::Rcp: case Op::Sqrt: case Op::Rsqrt:
    case Op::Sin: case Op::Cos: case Op::Lg2: case Op::Ex2: case Op::Tanh: case Op::Min: case Op::Max: case Op::Set: case Op::Setp: case Op::Slct:
      break;
    case Op::Cvt:
      // A conversion from an integer never gives a subnormal, one to an integer rounds it away unless it rounds up or down.
      if (bf16) return Sensitivity::None;  // done with integers
      if (!is_float(i.type) || !is_float(i.type2)) {
        const Rounding r = i.integer_rounding();
        if (r != Rounding::Down && r != Rounding::Up) return Sensitivity::None;
      }
      break;
    default: return Sensitivity::None;
  }
  return i.has(Mod::Ftz) ? Sensitivity::Flushes : Sensitivity::Keeps;
}

bool is_flush(const llvm::Value* v) {
  const auto* call = llvm::dyn_cast<llvm::CallInst>(v);
  return call && call->getCalledFunction() && call->getCalledFunction()->getName() == kFlush;
}

// LLVM turns x + 0 and x * 1 into x, subnormal or not.
bool is_identity(const llvm::Value* v) {
  const auto* c = llvm::dyn_cast<llvm::ConstantFP>(v);
  return c && (c->isZero() || c->isExactlyValue(1.0) || c->isExactlyValue(-1.0));
}

// With FTZ and DAZ set, does this user treat a subnormal operand as zero?
bool hardware_flushes_operand(const llvm::User* user) {
  if (const auto* call = llvm::dyn_cast<llvm::CallInst>(user)) {
    const llvm::Function* f = call->getCalledFunction();
    if (!f) return false;
    if (f->getIntrinsicID() == llvm::Intrinsic::fma || f->getIntrinsicID() == llvm::Intrinsic::sqrt) return true;
    const ir::Intr id = ir::parse(f->getName()).id;
    return id == ir::Intr::Rnd || id == ir::Intr::Approx;
  }
  const auto* inst = llvm::dyn_cast<llvm::Instruction>(user);
  if (!inst) return false;
  switch (inst->getOpcode()) {
    case llvm::Instruction::FAdd: case llvm::Instruction::FSub: case llvm::Instruction::FMul: case llvm::Instruction::FDiv:
      return !llvm::any_of(inst->operands(), is_identity);
    case llvm::Instruction::FCmp: case llvm::Instruction::FPExt: case llvm::Instruction::FPTrunc: return true;
    default: return false;
  }
}

// Can the result of this value be a subnormal number at all? mxcsr: FTZ is set, so arithmetic never produces one.
bool never_subnormal(const llvm::Value* v, bool mxcsr) {
  using namespace llvm::PatternMatch;
  if (is_flush(v)) return true;
  if (const auto* c = llvm::dyn_cast<llvm::ConstantFP>(v)) return !c->getValueAPF().isDenormal();
  if (llvm::isa<llvm::SIToFPInst, llvm::UIToFPInst>(v)) return true;
  llvm::Value *a, *b;
  if (match(v, m_FNeg(m_Value(a))) || match(v, m_FAbs(m_Value(a)))) return never_subnormal(a, mxcsr);
  if (match(v, m_Select(m_Value(), m_Value(a), m_Value(b)))) return never_subnormal(a, mxcsr) && never_subnormal(b, mxcsr);
  if (!mxcsr) return false;
  if (const auto* inst = llvm::dyn_cast<llvm::Instruction>(v)) {
    switch (inst->getOpcode()) {
      case llvm::Instruction::FAdd: case llvm::Instruction::FSub: case llvm::Instruction::FMul: case llvm::Instruction::FDiv:
      case llvm::Instruction::FPTrunc: return true;
      case llvm::Instruction::Call: return hardware_flushes_operand(inst);
      default: break;
    }
  }
  return false;
}

llvm::Value* expand(llvm::CallInst* call) {
  llvm::IRBuilder<> b(call);
  llvm::Value* const v = call->getArgOperand(0);
  llvm::Type* const t = v->getType();
  // Correct with and without DAZ: a subnormal number is below the smallest normal one either way.
  llvm::Value* const magnitude = b.CreateUnaryIntrinsic(llvm::Intrinsic::fabs, v);
  llvm::Value* const tiny = b.CreateFCmpOLT(magnitude, llvm::ConstantFP::get(t, 0x1p-126));
  llvm::Value* const zero = b.CreateBinaryIntrinsic(llvm::Intrinsic::copysign, llvm::ConstantFP::get(t, 0.0), v);
  return b.CreateSelect(tiny, zero, v);
}

}  // namespace

FtzMode choose_ftz_mode(const KernelView& view) {
  bool flushes = false, keeps = computes_with(view, Type::F64);
  for (const Function* f : view.functions) {
    for (const Inst& i : f->code) {
      const Sensitivity s = sensitivity(i);
      flushes |= s == Sensitivity::Flushes;
      keeps |= s == Sensitivity::Keeps;
    }
  }
  return !flushes ? FtzMode::Ieee : keeps ? FtzMode::Mixed : FtzMode::Mxcsr;
}

void resolve_flushes(llvm::Function& f, FtzMode mode) {
  const bool mxcsr = mode == FtzMode::Mxcsr;
  std::vector<llvm::CallInst*> flushes;
  for (llvm::Instruction& i : llvm::instructions(f)) {
    if (is_flush(&i)) flushes.push_back(llvm::cast<llvm::CallInst>(&i));
  }
  // Decide on all of them before changing any: a flushed operand makes the next flush redundant.
  std::vector<bool> redundant;
  for (llvm::CallInst* call : flushes) {
    const bool by_hardware = mxcsr && llvm::all_of(call->users(), hardware_flushes_operand);
    redundant.push_back(by_hardware || never_subnormal(call->getArgOperand(0), mxcsr));
  }
  for (size_t i = 0; i < flushes.size(); i++) {
    llvm::Value* const replacement = redundant[i] ? flushes[i]->getArgOperand(0) : expand(flushes[i]);
    flushes[i]->replaceAllUsesWith(replacement);
    flushes[i]->eraseFromParent();
  }
  if (llvm::Function* placeholder = f.getParent()->getFunction(kFlush); placeholder && placeholder->use_empty()) {
    placeholder->eraseFromParent();
  }
}

void remove_undefined_operands(llvm::Function& f) {
  for (llvm::Instruction& i : llvm::instructions(f)) {
    if (llvm::isa<llvm::PHINode>(i)) continue;
    for (llvm::Use& u : i.operands()) {
      const auto* undef = llvm::dyn_cast<llvm::UndefValue>(u.get());
      if (undef && !undef->getType()->isAggregateType()) u.set(llvm::Constant::getNullValue(undef->getType()));
    }
  }
}

void tidy(llvm::Function& f) {
  const llvm::SimplifyQuery query(f.getParent()->getDataLayout());
  for (llvm::Instruction& i : llvm::instructions(f)) {
    if (llvm::Value* const v = llvm::simplifyInstruction(&i, query)) i.replaceAllUsesWith(v);
  }
  llvm::SmallVector<llvm::WeakTrackingVH, 32> dead;
  for (llvm::Instruction& i : llvm::instructions(f)) if (llvm::isInstructionTriviallyDead(&i)) dead.push_back(&i);
  llvm::RecursivelyDeleteTriviallyDeadInstructionsPermissive(dead);
}

void mark_parameter_loads(llvm::Function& f) {
  if (f.hasInternalLinkage()) return;
  llvm::MDNode* const nothing = llvm::MDNode::get(f.getContext(), {});
  for (llvm::Instruction& i : llvm::instructions(f)) {
    auto* const load = llvm::dyn_cast<llvm::LoadInst>(&i);
    if (load && llvm::getUnderlyingObject(load->getPointerOperand()) == f.getArg(0)) {
      load->setMetadata(llvm::LLVMContext::MD_invariant_load, nothing);
    }
  }
}

}  // namespace gw::ptx
