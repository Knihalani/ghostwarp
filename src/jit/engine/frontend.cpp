// frontend.cpp - what programs are made from: PTX texts, fat binaries that contain PTX, device bitcode.
#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/IR/Constants.h>
#include <llvm/IR/Module.h>

#include <algorithm>
#include <cstring>

#include "jit/engine/contain.h"
#include "jit/engine/fatbin.h"
#include "jit/engine/impl.h"

namespace gw::jit {

namespace {

class PtxFrontend final : public Frontend {
 public:
  explicit PtxFrontend(std::shared_ptr<const ptx::Source> s) : source_(std::move(s)) {}
  std::span<const std::string> kernels() const override { return source_->kernels(); }
  std::span<const ptx::GlobalVar> globals() const override { return source_->globals(); }
  Expected<ptx::Lowered> lower(std::string_view kernel, llvm::LLVMContext& ctx, const ptx::LowerOptions& options) const override {
    return ptx::lower(*source_, kernel, ctx, options);
  }
  uint64_t hash() const override { return source_->hash(); }
  uint64_t function_token(std::string_view name) const override { return source_->function_token(name); }
  const ptx::Source* source() const override { return source_.get(); }

 private:
  std::shared_ptr<const ptx::Source> source_;
};

class BitcodeFrontend final : public Frontend {
 public:
  static Expected<std::shared_ptr<const Frontend>> make(std::string_view bitcode) {
    auto f = std::make_shared<BitcodeFrontend>();
    f->bitcode_ = bitcode;
    llvm::LLVMContext ctx;
    std::string problems;
    collect_diagnostics(ctx, &problems);
    auto m = llvm::parseBitcodeFile(llvm::MemoryBufferRef(f->bitcode_, "device code"), ctx);
    if (!m) return Error{GW_ERROR_INVALID_IMAGE, llvm::toString(m.takeError())};
    f->find_kernels(**m);
    if (auto r = f->find_variables(**m); r != GW_OK) return Error{r, std::string(error_detail())};
    return std::shared_ptr<const Frontend>(std::move(f));
  }
  std::span<const std::string> kernels() const override { return kernels_; }
  std::span<const ptx::GlobalVar> globals() const override { return variables_; }
  Expected<ptx::Lowered> lower(std::string_view kernel, llvm::LLVMContext& ctx, const ptx::LowerOptions& options) const override {
    return ptx::lower_bitcode(bitcode_, kernel, ctx, options);
  }
  uint64_t hash() const override { return hash_bytes(bitcode_.data(), bitcode_.size(), 1); }

 private:
  void find_kernels(const llvm::Module& m) {
    auto add = [&](const llvm::Function& f) {
      if (!f.isDeclaration() && std::find(kernels_.begin(), kernels_.end(), f.getName()) == kernels_.end()) kernels_.push_back(f.getName().str());
    };
    for (const llvm::Function& f : m) if (f.getCallingConv() == llvm::CallingConv::PTX_Kernel) add(f);
    if (const llvm::NamedMDNode* notes = m.getNamedMetadata("nvvm.annotations")) {
      for (const llvm::MDNode* n : notes->operands()) {
        if (n->getNumOperands() < 3) continue;
        auto* f = llvm::mdconst::dyn_extract_or_null<llvm::Function>(n->getOperand(0));
        for (unsigned i = 1; f && i + 1 < n->getNumOperands(); i += 2) {
          auto* key = llvm::dyn_cast_or_null<llvm::MDString>(n->getOperand(i));
          if (key && key->getString() == "kernel") add(*f);
        }
      }
    }
  }

  // NVPTX address spaces: 1 global, 4 constant.
  gwResult find_variables(const llvm::Module& m) {
    const llvm::DataLayout& dl = m.getDataLayout();
    for (const llvm::GlobalVariable& g : m.globals()) {
      const unsigned space = g.getAddressSpace();
      if (space != 1 && space != 4 && space != 0) continue;
      if (g.getName().starts_with("llvm.")) continue;
      ptx::GlobalVar v;
      v.name = g.getName().str();
      v.size = dl.getTypeAllocSize(g.getValueType());
      v.align = uint32_t(g.getAlign().valueOrOne().value());
      v.is_const = space == 4;
      v.is_extern = g.isDeclaration();
      v.is_managed = false;
      if (g.hasInitializer() && !g.getInitializer()->isNullValue() && !llvm::isa<llvm::UndefValue>(g.getInitializer())) {
        v.init.assign(v.size, 0);
        if (!write(*g.getInitializer(), dl, 0, &v)) return set_error(unsupported("initial value of variable " + v.name));
      }
      variables_.push_back(std::move(v));
    }
    return GW_OK;
  }
  static bool write(const llvm::Constant& c, const llvm::DataLayout& dl, uint64_t at, ptx::GlobalVar* v) {
    if (c.isNullValue() || llvm::isa<llvm::UndefValue>(c)) return true;
    auto put = [&](const llvm::APInt& bits) {
      const uint64_t bytes = (bits.getBitWidth() + 7) / 8;
      if (at + bytes > v->init.size()) return false;
      std::memcpy(&v->init[at], bits.getRawData(), bytes);
      return true;
    };
    if (auto* i = llvm::dyn_cast<llvm::ConstantInt>(&c)) return put(i->getValue());
    if (auto* f = llvm::dyn_cast<llvm::ConstantFP>(&c)) return put(f->getValueAPF().bitcastToAPInt());
    if (auto* s = llvm::dyn_cast<llvm::ConstantStruct>(&c)) {
      const llvm::StructLayout* layout = dl.getStructLayout(s->getType());
      for (unsigned i = 0; i < s->getNumOperands(); i++) if (!write(*s->getOperand(i), dl, at + layout->getElementOffset(i), v)) return false;
      return true;
    }
    if (llvm::isa<llvm::ConstantDataSequential, llvm::ConstantArray, llvm::ConstantVector>(c)) {
      llvm::Type* t = c.getType();
      const uint64_t n = t->isArrayTy() ? t->getArrayNumElements() : llvm::cast<llvm::FixedVectorType>(t)->getNumElements();
      const uint64_t stride = dl.getTypeAllocSize(t->isArrayTy() ? t->getArrayElementType() : t->getScalarType());
      for (uint64_t i = 0; i < n; i++) if (!write(*c.getAggregateElement(unsigned(i)), dl, at + i * stride, v)) return false;
      return true;
    }
    // Address of another variable, possibly with an offset.
    llvm::APInt offset(64, 0);
    const llvm::Constant* base = &c;
    if (auto* e = llvm::dyn_cast<llvm::ConstantExpr>(base); e && e->getOpcode() == llvm::Instruction::PtrToInt) base = e->getOperand(0);
    if (!base->getType()->isPointerTy() || dl.getTypeStoreSize(c.getType()) != 8) return false;
    const llvm::Value* root = base;
    while (true) {
      llvm::APInt step(dl.getIndexTypeSizeInBits(root->getType()), 0);
      const llvm::Value* next = root->stripAndAccumulateConstantOffsets(dl, step, true);
      offset += step.sextOrTrunc(64);
      if (auto* e = llvm::dyn_cast<llvm::ConstantExpr>(next); e && e->getOpcode() == llvm::Instruction::AddrSpaceCast) { root = e->getOperand(0); continue; }
      root = next;
      break;
    }
    auto* target = llvm::dyn_cast<llvm::GlobalVariable>(root);
    if (!target) return false;  // functions have no token here
    v->relocs.push_back({at, target->getName().str(), offset.getSExtValue(), false});
    return true;
  }

  std::string bitcode_;
  std::vector<std::string> kernels_;
  std::vector<ptx::GlobalVar> variables_;
};

bool is_bitcode(std::string_view s) { return s.size() >= 4 && (s.starts_with("BC\xC0\xDE") || s.starts_with("\xDE\xC0\x17\x0B")); }

}  // namespace

Expected<std::shared_ptr<const Frontend>> make_frontend(std::span<const std::string_view> images) {
  if (images.empty()) return Error{GW_ERROR_INVALID_VALUE, "no image"};
  if (is_bitcode(images[0])) {
    if (images.size() > 1) return unsupported("several bitcode modules in one program");
    return contained<std::shared_ptr<const Frontend>>("device bitcode", [bitcode = std::string(images[0])] { return BitcodeFrontend::make(bitcode); });
  }
  std::vector<std::string> unpacked;  // PTX from fat binaries
  std::vector<std::string_view> texts;
  for (std::string_view image : images) {
    if (is_fatbin(image)) {
      Expected<std::vector<std::string>> inside = ptx_in_fatbin(image);
      if (!inside.ok()) return inside.error();
      for (std::string& s : *inside) unpacked.push_back(std::move(s));
      continue;
    }
    while (!image.empty() && image.back() == '\0') image.remove_suffix(1);
    texts.push_back(image);
  }
  for (const std::string& s : unpacked) texts.push_back(s);
  Expected<std::shared_ptr<const ptx::Source>> source = ptx::Source::parse(texts);
  if (!source.ok()) return source.error();
  return std::shared_ptr<const Frontend>(std::make_shared<PtxFrontend>(std::move(*source)));
}

}  // namespace gw::jit
