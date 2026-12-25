// kernel_data.cpp - canonical kernels as plain bytes.
#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/Bitcode/BitcodeWriter.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/raw_ostream.h>

#include "jit/canonical.h"
#include "jit/engine/impl.h"

namespace gw::jit {

namespace {

std::string to_bitcode(const llvm::Module& m) {
  llvm::SmallVector<char, 0> text;
  llvm::raw_svector_ostream os(text);
  llvm::WriteBitcodeToFile(m, os);
  return {text.data(), text.size()};
}

// Names of values say nothing about the meaning and would make equal kernels look different.
void drop_value_names(llvm::Module& m) {
  for (llvm::Function& f : m) {
    for (llvm::Argument& a : f.args()) a.setName("");
    for (llvm::BasicBlock& b : f) {
      b.setName("");
      for (llvm::Instruction& i : b) i.setName("");
    }
  }
  m.setModuleIdentifier("kernel");
  m.setSourceFileName("kernel");
}

// What the back ends read from KernelInfo and cannot see in the IR.
uint64_t hash_layout(const KernelInfo& k, uint64_t h) {
  auto add = [&](auto... v) { ((h = hash_combine(h, uint64_t(v))), ...); };
  add(k.param_bytes, k.static_shared, k.ftz, k.contracted, k.params.size());
  for (const ParamInfo& p : k.params) add(p.offset, p.size, p.align, p.kind);
  for (int a = 0; a < 3; a++) add(k.max_block[a], k.required_block[a]);
  return h;
}

constexpr uint32_t kRecordVersion = 1;

}  // namespace

Expected<std::shared_ptr<const KernelData>> make_kernel_data(llvm::Module& m, KernelInfo info) {
  Expected<llvm::Function*> f = canonicalise(m, &info);
  if (!f.ok()) return f.error();
  if (log_enabled(2)) {
    if (const char* wrong = verify_canonical(**f, info)) log(1, "kernel %s is not in canonical form: %s", info.name.c_str(), wrong);
  }
  auto k = std::make_shared<KernelData>();
  k->summary = analysis::summarise(**f, info);
  drop_value_names(m);
  // The hash must not depend on the name: the same lambda gets another one in every translation unit.
  (*f)->setName("gw_the_kernel");
  const std::string nameless = to_bitcode(m);
  (*f)->setName(info.name);
  k->bitcode = to_bitcode(m);
  k->content_hash = hash_layout(info, hash_bytes(nameless.data(), nameless.size()));
  k->info = std::move(info);
  return std::shared_ptr<const KernelData>(std::move(k));
}

Expected<std::unique_ptr<llvm::Module>> parse_kernel(const KernelData& k, llvm::LLVMContext& ctx) {
  auto m = llvm::parseBitcodeFile(llvm::MemoryBufferRef(k.bitcode, "kernel"), ctx);
  if (!m) return Error{GW_ERROR_COMPILE, "kernel " + k.info.name + ": " + llvm::toString(m.takeError())};
  if (!(*m)->getFunction(k.info.name)) return Error{GW_ERROR_COMPILE, "kernel " + k.info.name + ": damaged bitcode"};
  return std::move(*m);
}

std::string encode_kernel(const KernelData& k) {
  const KernelInfo& i = k.info;
  Writer w;
  w.pod(kRecordVersion);
  w.pod(k.content_hash);
  w.bytes(k.bitcode);
  w.bytes(i.name);
  w.pod(uint64_t(i.params.size()));
  for (const ParamInfo& p : i.params) w.pod(p);
  w.pod(uint64_t(i.slots.size()));
  for (const Slot& s : i.slots) w.pod(s);
  w.pod(uint64_t(i.globals.size()));
  for (const std::string& g : i.globals) w.bytes(g);
  w.pod(std::array<uint32_t, 3>{i.param_bytes, i.static_shared, i.local_bytes});
  w.pod(i.max_block);
  w.pod(i.required_block);
  w.pod(std::array<bool, 15>{i.uses_barrier, i.uses_shared, i.uses_warp_ops, i.uses_atomics, i.uses_ordered_atomics, i.uses_f64, i.uses_f16, i.uses_recursion,
                             i.may_spin, i.host_visible_effects, i.gid_only, i.extent_free, i.contracted});
  w.pod(i.ftz);
  std::vector<int64_t> summary;
  analysis::encode(k.summary, &summary);
  w.pod(uint64_t(summary.size()));
  for (int64_t v : summary) w.pod(v);
  return w.take();
}

std::shared_ptr<const KernelData> decode_kernel(std::string_view text) {
  Reader r(text);
  if (r.pod<uint32_t>() != kRecordVersion) return nullptr;
  auto k = std::make_shared<KernelData>();
  KernelInfo& i = k->info;
  k->content_hash = r.pod<uint64_t>();
  k->bitcode = r.bytes();
  i.name = r.bytes();
  i.params.resize(r.count(sizeof(ParamInfo)));
  for (ParamInfo& p : i.params) p = r.pod<ParamInfo>();
  i.slots.resize(r.count(sizeof(Slot)));
  for (Slot& s : i.slots) s = r.pod<Slot>();
  i.globals.resize(r.count(8));
  for (std::string& g : i.globals) g = r.bytes();
  const auto sizes = r.pod<std::array<uint32_t, 3>>();
  i.param_bytes = sizes[0], i.static_shared = sizes[1], i.local_bytes = sizes[2];
  const auto max_block = r.pod<std::array<uint32_t, 3>>(), required_block = r.pod<std::array<uint32_t, 3>>();
  std::copy(max_block.begin(), max_block.end(), i.max_block);
  std::copy(required_block.begin(), required_block.end(), i.required_block);
  const auto flags = r.pod<std::array<bool, 15>>();
  i.uses_barrier = flags[0], i.uses_shared = flags[1], i.uses_warp_ops = flags[2], i.uses_atomics = flags[3], i.uses_ordered_atomics = flags[4];
  i.uses_f64 = flags[5], i.uses_f16 = flags[6], i.uses_recursion = flags[7], i.may_spin = flags[8], i.host_visible_effects = flags[9];
  i.gid_only = flags[10], i.extent_free = flags[11], i.contracted = flags[12];
  i.ftz = r.pod<FtzMode>();
  std::vector<int64_t> summary(r.count(8));
  for (int64_t& v : summary) v = r.pod<int64_t>();
  if (!r.done()) return nullptr;
  const int64_t* p = summary.data();
  if (!analysis::decode(&p, summary.data() + summary.size(), &k->summary)) return nullptr;
  return k;
}

}  // namespace gw::jit
