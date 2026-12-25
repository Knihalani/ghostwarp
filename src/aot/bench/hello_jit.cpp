// hello_jit - the program of hello.cpp done the usual way: linked with libLLVM, kernel IR compiled in the process, linked by ORC. The incumbent for startbench.
//
//   hello_jit                 compiles
//   hello_jit OBJECT.o        keeps the object file there and uses it if it exists: ORC with an object cache
#include <llvm/ExecutionEngine/Orc/LLJIT.h>
#include <llvm/ExecutionEngine/Orc/ObjectLinkingLayer.h>
#include <llvm/Support/MemoryBuffer.h>
#include <llvm/Support/TargetSelect.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstring>

#include "aot/compile.h"
#include "aot/direct.h"
#include "support/samples.h"

using namespace gw;

int main(int argc, char** argv) {
  auto fail = [](const std::string& why) { std::fprintf(stderr, "%s\n", why.c_str()); return 1; };
  jit::CompileSpec spec;
  spec.backend = jit::BackendId::Scalar;
  spec.isa = std::min(isa(), Isa::Avx512);
  spec.entries = jit::kBlocks | jit::kBox | jit::kInline;
  std::unique_ptr<llvm::MemoryBuffer> object;
  if (argc > 1) if (auto b = llvm::MemoryBuffer::getFile(argv[1])) object = std::move(*b);
  if (!object) {
    auto k = aot::canonical_from_ir(gwt::kSaxpyIR, gwt::saxpy_info());
    if (!k.ok()) return fail(k.error().detail);
    auto v = aot::compile_variant(*k, *aot::make_direct_backend(), spec, "gw_");
    if (!v.ok()) return fail(v.error().detail);
    object = llvm::MemoryBuffer::getMemBufferCopy(v->object);
    if (argc > 1) if (FILE* f = std::fopen(argv[1], "wb")) { std::fwrite(v->object.data(), 1, v->object.size(), f); std::fclose(f); }
  } else {
    llvm::InitializeNativeTarget();
    llvm::InitializeNativeTargetAsmPrinter();
  }
  auto j = llvm::orc::LLJITBuilder().setObjectLinkingLayerCreator([](llvm::orc::ExecutionSession& es, const llvm::Triple&) { return std::make_unique<llvm::orc::ObjectLinkingLayer>(es); }).create();
  if (!j) return fail(llvm::toString(j.takeError()));
  if (auto e = (*j)->addObjectFile(std::move(object))) return fail(llvm::toString(std::move(e)));
  auto s = (*j)->lookup("gw_blocks");
  if (!s) return fail(llvm::toString(s.takeError()));
  gwt::Saxpy x(4, 256);
  s->toPtr<GwBlocksFn>()(&x.launch, nullptr, 0, 4);
  const uint64_t done = now_ns();
  for (size_t i = 0; i + 5 < x.y.size(); i++) if (i < size_t(x.params.n) && x.y[i] == x.y0[i] && x.x[i] != 0) return fail("wrong result");
  (void)!write(3, &done, 8);
  return 0;
}
