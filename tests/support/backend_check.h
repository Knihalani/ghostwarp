// backend_check.h - drive a jit::Backend from a unit test: IR in, entries out. FROZEN CONTRACT. Header-only.
#pragma once
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>
#include <llvm/Target/TargetMachine.h>

#include <memory>
#include <span>
#include <string_view>

#include "ghostwarp/fastpath.h"
#include "jit/backend.h"
#include "support/gw_test.h"
#include "support/mini_jit.h"

namespace gwt {

struct Compiled {
  std::unique_ptr<MiniJit> jit;
  gw::jit::Emitted info;             // module is consumed
  gw::GwBlocksFn blocks = nullptr;
  gw::GwBoxFn box = nullptr;
  gw::GwThreadsFn threads = nullptr;
  gwInlineEntry inlined = nullptr;
  size_t frame_bytes(uint32_t threads_per_block, uint64_t threads_per_call) const { return info.traits.frame_bytes(threads_per_block, threads_per_call); }
};

inline gw::Expected<Compiled> compile(const gw::jit::Backend& be, std::string_view ir, const gw::KernelInfo& info, const gw::jit::CompileSpec& spec,
                                    std::span<const Symbol> symbols = {}) {
  auto ctx = std::make_unique<llvm::LLVMContext>();
  auto tm = host_machine();
  gw::jit::BackendInput in;
  in.module = parse_ir(ir, *ctx);
  in.kernel = in.module->getFunction(info.name);
  in.ctx = ctx.get();
  in.info = &info;
  const gw::analysis::KernelSummary summary = gw::analysis::summarise(*in.kernel, info);
  in.summary = &summary;
  in.tm = tm.get();
  in.symbol_prefix = "t_";
  in.resolve = [symbols](std::string_view name) -> void* {
    for (const Symbol& s : symbols) if (name == s.name) return const_cast<void*>(s.address);
    return nullptr;
  };
  auto e = be.emit(std::move(in), spec);
  if (!e.ok()) return e.error();
  Compiled c;
  c.info = std::move(*e);
  if (c.info.module) {
    c.jit = std::make_unique<MiniJit>();
    for (const Symbol& s : symbols) c.jit->define(s.name, s.address);
    c.jit->add(std::move(c.info.module), std::move(ctx));
    auto get = [&](const std::string& s) { return s.empty() ? nullptr : c.jit->lookup(s.c_str()); };
    c.blocks = reinterpret_cast<gw::GwBlocksFn>(get(c.info.blocks));
    c.box = reinterpret_cast<gw::GwBoxFn>(get(c.info.box));
    c.threads = reinterpret_cast<gw::GwThreadsFn>(get(c.info.threads));
    c.inlined = reinterpret_cast<gwInlineEntry>(get(c.info.inlined));
  } else {
    c.blocks = reinterpret_cast<gw::GwBlocksFn>(c.info.native.blocks);
    c.box = reinterpret_cast<gw::GwBoxFn>(c.info.native.box);
    c.threads = reinterpret_cast<gw::GwThreadsFn>(c.info.native.threads);
    c.inlined = reinterpret_cast<gwInlineEntry>(c.info.native.inlined);
  }
  return c;
}

}  // namespace gwt
