// aotbench - what the pieces of this module cost, next to what they replace. Run under tools/cpu-lock exclusive.
//
//   aotbench [path of gw-compiler]
//
// The incumbent for "link" and for "code from an earlier run" is LLVM's ORC JIT with an object cache, the way MCJIT/ORC users normally do it: the object file is read
// from disk and linked again in every process.
#include <fcntl.h>
#include <llvm/ExecutionEngine/Orc/LLJIT.h>
#include <llvm/ExecutionEngine/Orc/ObjectLinkingLayer.h>
#include <llvm/IR/Module.h>
#include <llvm/Support/MemoryBuffer.h>
#include <unistd.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>

#include "aot/cache.h"
#include "aot/compile.h"
#include "aot/direct.h"
#include "aot/host.h"
#include "aot/object.h"
#include "aot/service/service.h"
#include "base/env.h"
#include "support/samples.h"

using namespace gw;
using namespace gw::aot;

namespace {

double us(uint64_t t0) { return double(now_ns() - t0) * 1e-3; }
// Best and median of n runs.
void report(const char* what, int n, const std::function<void()>& f) {
  std::vector<double> v;
  for (int i = 0; i < n; i++) { const uint64_t t = now_ns(); f(); v.push_back(us(t)); }
  const double first = v[0];
  std::sort(v.begin(), v.end());
  std::printf("%-58s first %10.2f  best %10.2f  median %10.2f us\n", what, first, v.front(), v[v.size() / 2]);
  std::fflush(stdout);
}
[[noreturn]] void die(const std::string& why) { std::fprintf(stderr, "aotbench: %s\n", why.c_str()); std::exit(1); }
template <class T> T take(Expected<T> e) { if (!e.ok()) die(e.error().detail); return std::move(*e); }
void run(GwBlocksFn f) { static gwt::Saxpy s(4, 256); f(&s.launch, nullptr, 0, 4); }

std::unique_ptr<llvm::orc::LLJIT> make_orc() {
  auto j = llvm::orc::LLJITBuilder().setObjectLinkingLayerCreator([](llvm::orc::ExecutionSession& es, const llvm::Triple&) { return std::make_unique<llvm::orc::ObjectLinkingLayer>(es); }).create();
  if (!j) die(llvm::toString(j.takeError()));
  return std::move(*j);
}
GwBlocksFn orc_link(llvm::orc::LLJIT& j, const std::string& object, const std::string& symbol) {
  static int n = 0;
  auto dylib = j.createJITDylib("d" + std::to_string(n++));
  if (!dylib) die(llvm::toString(dylib.takeError()));
  if (auto e = j.addObjectFile(*dylib, llvm::MemoryBuffer::getMemBufferCopy(object))) die(llvm::toString(std::move(e)));
  auto s = j.lookup(*dylib, symbol);
  if (!s) die(llvm::toString(s.takeError()));
  return s->toPtr<GwBlocksFn>();
}

}  // namespace

int main(int argc, char** argv) {
  char temp[] = "/tmp/gw_aotbench_XXXXXX";
  const std::string dir = mkdtemp(temp);
  const auto cleanup = [&] { std::filesystem::remove_all(dir); };
  (void)config();
  std::printf("-- what this machine is\n");
  report("cpu(): detection", 1, [] { (void)cpu(); });
  set_host_file(dir + "/host");
  remember_host(cpu());
  CpuCaps caps;
  report("recall_host", 200, [&] { if (!recall_host(&caps)) die("no host file"); });
  report("kernel_tsc_ghz", 50, [] { (void)kernel_tsc_ghz(); });
  std::printf("   TSC %.6f GHz by the kernel, %.6f measured\n", kernel_tsc_ghz(), cpu().tsc_ghz);

  jit::CompileSpec spec;
  spec.backend = jit::BackendId::Scalar;
  spec.isa = std::min(isa(), Isa::Avx512);
  spec.entries = jit::kBlocks | jit::kBox | jit::kInline;
  const auto backend = make_direct_backend();

  std::printf("-- compile (LLVM %s, saxpy, blocks + box + inline)\n", isa_name(spec.isa));
  CanonicalKernel k;
  report("parse IR, summarise, write bitcode", 10, [&] { k = take(canonical_from_ir(gwt::kSaxpyIR, gwt::saxpy_info())); });
  ObjectVariant o;
  report("bitcode -> object file", 10, [&] { o = take(compile_variant(k, *backend, spec, "gw_")); });

  std::printf("-- object file -> callable code\n");
  std::unique_ptr<llvm::orc::LLJIT> j;
  report("ORC: create the JIT", 3, [&] { j = make_orc(); });
  report("ORC + JITLink: link, look up, call", 200, [&] { run(orc_link(*j, o.object, o.input.entry[kEntryBlocks])); });
  LinkInput in;
  in.kernels.push_back({k.info, {}, k.content});
  in.objects.push_back(o.object);
  in.variants.push_back(o.input);
  std::string image;
  report("link_image", 200, [&] { image = take(link_image(in)); });
  report("link_image, attach, load, call", 200, [&] {
    const std::string bytes = take(link_image(in));
    auto m = take(Image::attach(bytes.data(), bytes.size()));
    jit::Variant v;
    if (m->bind({}) != GW_OK || !m->load(0, &v)) die("load");
    run(v.blocks);
  });
  report("load_object: the same behind the JIT's interface, call", 200, [&] {
    const LoadedObject l = take(load_object(o.object, {&o.input.entry[kEntryBlocks], 1}, nullptr));
    run(reinterpret_cast<GwBlocksFn>(l.symbols[0]));
  });
  std::printf("   object %zu bytes, image %zu bytes\n", o.object.size(), image.size());

  std::printf("-- code from an earlier run (page cache warm)\n");
  const std::string object_path = dir + "/k.o";
  { FILE* f = std::fopen(object_path.c_str(), "wb"); if (!f || std::fwrite(o.object.data(), 1, o.object.size(), f) != o.object.size()) die("write"); std::fclose(f); }
  report("ORC: read object, link, look up, call", 200, [&] {
    auto b = llvm::MemoryBuffer::getFile(object_path);
    if (!b) die("read");
    run(orc_link(*j, (*b)->getBuffer().str(), o.input.entry[kEntryBlocks]));
  });
  const uint64_t key = image_key(k.content, spec.key());
  { auto p = Pack::open(dir, 1, true); if (!p || !p->store(key, image)) die("cannot store"); for (uint64_t i = 1; i < 100; i++) p->store(key + i, image); }
  report("Pack: open, find, load, call", 200, [&] {
    auto p = Pack::open(dir, 1, false);
    auto m = p ? p->find(key) : nullptr;
    jit::Variant v;
    if (!m || m->bind({}) != GW_OK || !m->load(0, &v)) die("miss");
    run(v.blocks);
  });
  auto pack = Pack::open(dir, 1, false);
  uint64_t next = 0;
  report("Pack: find another image in an open pack, load, call", 99, [&] {
    auto m = pack->find(key + ++next);
    jit::Variant v;
    if (!m || m->bind({}) != GW_OK || !m->load(0, &v)) die("miss");
    run(v.blocks);
  });
  report("Pack: find again (1000 times)", 20, [&] { for (int i = 0; i < 1000; i++) if (!pack->find(key)) die("miss"); });

  if (argc > 1) {
    std::printf("-- compiler in another process\n");
    report("start gw-compiler, first variant, stop", 5, [&] { auto c = take(CompilerProcess::start(argv[1])); (void)take(c->variant(k, spec.backend, spec)); });
    auto c = take(CompilerProcess::start(argv[1]));
    report("variant from a running gw-compiler", 10, [&] { (void)take(c->variant(k, spec.backend, spec)); });
    report("the same in this process", 10, [&] { (void)take(variant_image(k, spec.backend, spec)); });
  }
  cleanup();
  return 0;
}
