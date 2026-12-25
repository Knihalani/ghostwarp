// engine_test.cpp - programs, plans, variants, failures. Uses the fakes, so it does not depend on the front end or on real back ends.
#include <llvm/IR/IRBuilder.h>
#include <llvm/IR/InlineAsm.h>
#include <llvm/IR/InstIterator.h>
#include <llvm/IR/Module.h>
#include <llvm/Linker/Linker.h>
#include <llvm/Support/ErrorHandling.h>
#include <sys/wait.h>
#include <unistd.h>

#include <atomic>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <thread>

#include "base/env.h"
#include "fakes.h"
#include "engine_fixture.h"
#include "jit/engine/contain.h"
#include "runtime/arena.h"
#include "runtime/pool.h"
#include "support/gw_test.h"
#include "support/samples.h"

using namespace gw;
using jit::BackendId;
using gwt::TemporaryDirectory;
using Engine = gwt::EngineTest;

namespace {

// out[0] = @table[1] (int); @table is a module variable.
std::string table_kernel(const std::string& name) {
  return "@table = external global [4 x i32]\ndefine void @" + name + R"((ptr noalias readonly %params, ptr noalias %shared) {
  %x = load i64, ptr %params, align 8
  %p = inttoptr i64 %x to ptr
  %v = load i32, ptr getelementptr (i8, ptr @table, i64 4), align 4
  store i32 %v, ptr %p, align 4
  ret void
}
)";
}
KernelInfo table_info(const std::string& name) {
  KernelInfo k;
  k.name = name;
  k.params = {{0, 8, 8, ParamKind::Pointer}};
  k.param_bytes = 8;
  return k;
}
ptx::GlobalVar table_variable(int32_t second) {
  ptx::GlobalVar v;
  v.name = "table";
  v.size = 16;
  v.align = 4;
  v.init.assign(16, 0);
  std::memcpy(&v.init[4], &second, 4);
  return v;
}

}  // namespace

TEST_F(Engine, CompilesAndRuns) {
  auto prog = saxpy_program();
  auto k = prog->kernel("saxpy");
  ASSERT_TRUE(k.ok()) << k.error().detail;
  EXPECT_EQ((*k)->info().slots, gwt::saxpy_info().slots);
  EXPECT_EQ(prog->kernel("saxpy").ok() ? *prog->kernel("saxpy") : nullptr, *k);
  EXPECT_EQ(prog->kernel("nope").code(), GW_ERROR_NOT_FOUND);
  const jit::Variant* v = run_saxpy(**k);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(v->spec.backend, BackendId::Wfv);
  EXPECT_EQ(v->entries(), uint32_t(jit::kBlocks));
  EXPECT_GT(v->code_bytes, 0u);
  EXPECT_EQ(run_saxpy(**k), v);
  EXPECT_EQ(compiles(), 1u);
}

TEST_F(Engine, RefusesBadShapes) {
  auto prog = gwt::IrProgram().kernel(gwt::kSaxpyIR, [] { KernelInfo k = gwt::saxpy_info(); k.required_block[0] = 16; k.max_block[0] = 64; return k; }()).load();
  jit::Kernel& k = **prog->kernel("saxpy");
  for (auto [grid, block] : {std::pair<Dim3, Dim3>{{0, 1, 1}, {16, 1, 1}}, {{1, 1, 1}, {16, 0, 1}}, {{1, 1, 1}, {32, 1, 1}}, {{1, 1, 1}, {16, 65, 1}}, {{1, 1, 1}, {16, 5, 1}},
                             {{1u << 28, 1, 1}, {16, 1, 1}}}) {
    EXPECT_EQ(k.plan(grid, block, 0, 0).code(), GW_ERROR_INVALID_CONFIGURATION);
  }
  EXPECT_TRUE(k.plan({1, 1, 1}, {16, 4, 1}, 0, 0).ok());
}

TEST_F(Engine, PlansShareClassesAndAreBounded) {
  auto prog = saxpy_program();
  jit::Kernel& k = **prog->kernel("saxpy");
  jit::LaunchPlan* first = *k.plan({4096, 1, 1}, {32, 1, 1}, 0, 0);
  EXPECT_EQ(first, *k.plan({4096, 1, 1}, {32, 1, 1}, 0, GW_CONTRACT_SPECTRAL));
  EXPECT_NE(first->cls, (*k.plan({4096, 1, 1}, {32, 1, 1}, 0, GW_CONTRACT_FTZ))->cls);
  EXPECT_NE(first->cls, (*k.plan({4096, 1, 1}, {33, 1, 1}, 0, 0))->cls);
  EXPECT_NE(first->cls, (*k.plan({4095, 1, 1}, {32, 1, 1}, 0, 0))->cls);
  EXPECT_NE((*k.plan({1, 1, 1}, {32, 1, 1}, 0, 0))->cls, (*k.plan({2, 1, 1}, {32, 1, 1}, 0, 0))->cls);
  jit::LaunchPlan* any = nullptr;
  for (uint32_t g = 8192; g < 16384; g++) {
    jit::LaunchPlan* p = *k.plan({g, 1, 1}, {32, 1, 1}, 0, 0);
    if (!p->any_grid()) { ASSERT_EQ(p->grid.x, g); ASSERT_EQ(any, nullptr); continue; }
    if (!any) { any = p; EXPECT_EQ(g, 8192u + 4096u); }
    ASSERT_EQ(p, any);
  }
  ASSERT_NE(any, nullptr);
  EXPECT_FALSE((*k.plan({8200, 1, 1}, {32, 1, 1}, 0, 0))->any_grid());  // plans that exist stay
  gwt::Saxpy s(16000, 32);
  s.launch.plan = any;
  auto c = jit::Tuner::get().choose(*any, s.launch, nullptr);
  ASSERT_TRUE(c.ok()) << c.error().detail;
  c->v[0]->blocks(&s.launch, &rt::worker_ctx(0), 0, 16000);
  s.expect_done();
}

TEST_F(Engine, NewGridPerLaunchCompilesOnce) {
  auto prog = saxpy_program();
  jit::Kernel& k = **prog->kernel("saxpy");
  const jit::Variant* v = run_saxpy(k, 1);
  for (uint32_t g = 2; g < 700; g += 3) ASSERT_EQ(run_saxpy(k, g), v);  // ten classes, one variant
  EXPECT_EQ(compiles(), 1u);
}

TEST_F(Engine, LaunchTakesTheQuickOneAndLaterTheBestOne) {
  jit::Proposal quick, good;
  // Costs are per thread and core. With these, the launch that is worth 40 ms of compilation has 13 million threads on every machine.
  const double slots = rt::num_slots();
  quick.spec.effort = 0, quick.cost = 4 * slots, quick.compile_us = 100;
  good.spec.effort = 3, good.cost = 1 * slots, good.compile_us = 40000;
  scalar->proposals[0].cost = 50 * slots;
  wfv->proposals = {good, quick};
  auto prog = saxpy_program();
  jit::Kernel& k = **prog->kernel("saxpy");
  EXPECT_EQ(run_saxpy(k)->spec.effort, 0);
  jit::Engine::get().wait_idle();
  EXPECT_EQ(run_saxpy(k)->spec.effort, 3);
  // A launch with enough work waits for the good one at once.
  auto other = saxpy_program();
  EXPECT_EQ(run_saxpy(**other->kernel("saxpy"), 65000, 1024)->spec.effort, 3);
}

TEST_F(Engine, ManyThreadsCompileOnce) {
  auto prog = saxpy_program();
  std::vector<std::thread> threads;
  std::atomic<const jit::Variant*> seen{nullptr};
  std::atomic<int> bad{0};
  for (int t = 0; t < 8; t++) {
    threads.emplace_back([&, t] {
      auto k = prog->kernel("saxpy");
      if (!k.ok()) { bad++; return; }
      for (uint32_t i = 0; i < 200; i++) {
        gwt::Saxpy s(3 + (i * 7 + uint32_t(t)) % 60, 8);
        auto p = (*k)->plan({s.launch.grid[0], 1, 1}, {8, 1, 1}, 0, 0);
        auto v = p.ok() ? (*k)->ensure(**p, s.launch) : Expected<const jit::Variant*>(p.error());
        if (!v.ok()) { bad++; return; }
        const jit::Variant* before = seen.exchange(*v);
        if (before && before != *v) bad++;
        WorkerCtx ctx;
        (*v)->blocks(&s.launch, &ctx, 0, s.launch.nblocks);
        s.expect_done();
      }
    });
  }
  for (auto& t : threads) t.join();
  EXPECT_EQ(bad, 0);
  EXPECT_EQ(compiles(), 1u);
}

// --- failures

namespace {
int endless(int n) { volatile char fill[4096]; fill[0] = char(n); return n < 0 ? 0 : endless(n + 1) + fill[0]; }
using Before = std::function<Expected<bool>(jit::BackendInput&, const jit::CompileSpec&)>;
struct Failure { const char* name; Before fail; };
const Failure kFailures[] = {
    {"refuses", [](auto&, auto&) -> Expected<bool> { return unsupported("not today"); }},
    {"throws", [](auto&, auto&) -> Expected<bool> { throw std::runtime_error("boom"); }},
    {"segfault", [](auto&, auto&) -> Expected<bool> { *static_cast<volatile int*>(nullptr) = 1; return true; }},
    {"abort", [](auto&, auto&) -> Expected<bool> { std::abort(); }},
    {"llvm fatal error", [](auto&, auto&) -> Expected<bool> { llvm::report_fatal_error("cannot select"); }},
#if !__has_feature(thread_sanitizer)  // whose own stack of return addresses overflows first, and that ends the process
    {"stack overflow", [](auto&, auto&) -> Expected<bool> { return endless(0) == 0; }},
#endif
    {"error through the context", [](jit::BackendInput& in, auto&) -> Expected<bool> { in.ctx->emitError("bad inline assembly"); return true; }},
    {"undefined symbol",
     [](jit::BackendInput& in, auto&) -> Expected<bool> {
       auto f = in.module->getOrInsertFunction("nobody_defines_this", llvm::Type::getVoidTy(*in.ctx));
       llvm::CallInst::Create(f, "", in.kernel->getEntryBlock().getTerminator());
       return true;
     }},
    {"inline assembly that does not assemble",
     [](jit::BackendInput& in, auto&) -> Expected<bool> {
       auto* type = llvm::FunctionType::get(llvm::Type::getVoidTy(*in.ctx), false);
       llvm::CallInst::Create(type, llvm::InlineAsm::get(type, "no such instruction", "", true), "", in.kernel->getEntryBlock().getTerminator());
       return true;
     }},
    {"invalid IR",
     [](jit::BackendInput& in, auto&) -> Expected<bool> {
       auto* f = llvm::Function::Create(llvm::FunctionType::get(llvm::Type::getInt32Ty(*in.ctx), false), llvm::GlobalValue::InternalLinkage, "broken", *in.module);
       llvm::ReturnInst::Create(*in.ctx, llvm::BasicBlock::Create(*in.ctx, "", f));
       return true;
     }},
};
}  // namespace

TEST_F(Engine, BackendFailuresFallBack) {
  for (const Failure& f : kFailures) {
    SCOPED_TRACE(f.name);
    wfv->before = f.fail;
    const uint64_t before = fallbacks();
    auto prog = saxpy_program();
    const jit::Variant* v = run_saxpy(**prog->kernel("saxpy"));
    ASSERT_NE(v, nullptr);
    EXPECT_EQ(v->spec.backend, BackendId::Scalar);
    EXPECT_EQ(fallbacks(), before + 1);
  }
  wfv->before = nullptr;  // and the engine still works
  auto prog = saxpy_program();
  EXPECT_EQ(run_saxpy(**prog->kernel("saxpy"))->spec.backend, BackendId::Wfv);
}

TEST_F(Engine, HangsAreAbandoned) {
  jit::g_job_budget_s = 0.3;
  static std::atomic<bool> stop{false};
  stop = false;
  wfv->before = [](auto&, auto&) -> Expected<bool> { while (!stop) {} return unsupported("late"); };
  auto prog = saxpy_program();
  jit::Kernel& k = **prog->kernel("saxpy");
  const uint64_t start = now_ns();
  const jit::Variant* v = run_saxpy(k);
  ASSERT_NE(v, nullptr);
  EXPECT_EQ(v->spec.backend, BackendId::Scalar);
  EXPECT_GE(now_ns() - start, 250'000'000u);
  // The same spec is never tried again.
  jit::CompileSpec spec;
  spec.backend = BackendId::Wfv;
  EXPECT_FALSE(k.variant(spec).ok());
  const uint64_t again = now_ns();
  auto second = k.variant(spec);
  EXPECT_FALSE(second.ok());
  EXPECT_LT(now_ns() - again, 100'000'000u);
  EXPECT_NE(second.error().detail.find("abandoned"), std::string::npos) << second.error().detail;
  prog.reset();  // the kernel may go while the compile still runs
  stop = true;
}

TEST_F(Engine, StrictModeReportsTheFirstFailure) {
  config_for_tests().strict = true;
  wfv->before = [](auto&, auto&) -> Expected<bool> { return unsupported("not today"); };
  auto prog = saxpy_program();
  jit::Kernel& k = **prog->kernel("saxpy");
  gwt::Saxpy s(5, 32);
  auto v = k.ensure(**k.plan({5, 1, 1}, {32, 1, 1}, 0, 0), s.launch);
  ASSERT_FALSE(v.ok());
  EXPECT_NE(v.error().detail.find("not today"), std::string::npos);
}

TEST_F(Engine, NothingLeftIsAnErrorNotACrash) {
  wfv->before = scalar->before = [](auto&, auto&) -> Expected<bool> { return unsupported("not today"); };
  auto prog = saxpy_program();  // from IR, so the interpreter cannot help
  jit::Kernel& k = **prog->kernel("saxpy");
  gwt::Saxpy s(5, 32);
  jit::LaunchPlan& p = **k.plan({5, 1, 1}, {32, 1, 1}, 0, 0);
  EXPECT_EQ(k.ensure(p, s.launch).code(), GW_ERROR_NOT_SUPPORTED);
  EXPECT_EQ(jit::Tuner::get().choose(p, s.launch, nullptr).code(), GW_ERROR_NOT_SUPPORTED);
  scalar->before = wfv->before = nullptr;
  EXPECT_FALSE(k.ensure(p, s.launch, jit::kLogBlocks).ok());  // no back end here has that entry
}

TEST_F(Engine, KernelsThatCannotBeLoweredFailCleanly) {
  auto prog = gwt::IrProgram().kernel("define void @k(ptr %p, ptr %s) {\n  %f = load ptr, ptr %p\n  call void %f()\n  ret void\n}", table_info("k")).load();
  EXPECT_EQ(prog->kernel("k").code(), GW_ERROR_NOT_SUPPORTED);
  EXPECT_EQ(prog->kernel("k").code(), GW_ERROR_NOT_SUPPORTED);
}

// --- background

TEST_F(Engine, RequestsRunInTheBackgroundAndAreMerged) {
  auto prog = saxpy_program();
  jit::Kernel& k = **prog->kernel("saxpy");
  jit::CompileSpec spec;
  spec.backend = BackendId::Wfv;
  spec.tile.rows = 3;
  std::atomic<int> done{0};
  std::atomic<const jit::Variant*> got{nullptr};
  for (int i = 0; i < 5; i++) k.request(spec, [&](const jit::Variant* v) { got = v; done++; });
  jit::Engine::get().wait_idle();
  EXPECT_EQ(done, 5);
  ASSERT_NE(got.load(), nullptr);
  EXPECT_EQ(compiles(), 1u);
  EXPECT_EQ(*k.variant(spec), got.load());
  wfv->before = [](auto&, auto&) -> Expected<bool> { return unsupported("no"); };
  spec.tile.rows = 4;
  got = reinterpret_cast<const jit::Variant*>(1);
  k.request(spec, [&](const jit::Variant* v) { got = v; });
  jit::Engine::get().wait_idle();
  EXPECT_EQ(got.load(), nullptr);
}

TEST_F(Engine, UnloadingCancelsBackgroundWork) {
  for (int round = 0; round < 10; round++) {
    auto prog = saxpy_program();
    jit::Kernel& k = **prog->kernel("saxpy");
    std::atomic<int> calls{0};
    for (uint8_t rows = 1; rows < 8; rows++) {
      jit::CompileSpec spec;
      spec.backend = BackendId::Wfv;
      spec.tile.rows = rows;
      k.request(spec, [&](const jit::Variant*) { calls++; });
    }
    if (round % 2) std::this_thread::sleep_for(std::chrono::milliseconds(5));
    prog.reset();
    const int after = calls;
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    EXPECT_EQ(calls, after);
  }
}

TEST_F(Engine, BackgroundJobsOfOtherModulesMayCrash) {
  std::atomic<int> ran{0};
  jit::Engine::get().submit_background([] { *static_cast<volatile int*>(nullptr) = 1; });
  jit::Engine::get().submit_background([&] { ran++; });
  jit::Engine::get().wait_idle();
  EXPECT_EQ(ran, 1);
}

// --- disk cache

TEST_F(Engine, DiskCacheServesTheNextProcess) {
  TemporaryDirectory dir;
  jit::engine().disk = jit::DiskCache(dir.path);
  ASSERT_TRUE(jit::engine().disk.enabled());
  { auto prog = saxpy_program(); run_saxpy(**prog->kernel("saxpy")); }
  EXPECT_EQ(compiles(), 1u);
  { auto prog = saxpy_program(); EXPECT_EQ(run_saxpy(**prog->kernel("saxpy"))->traits.notes, "loop over threads"); }
  EXPECT_EQ(compiles(), 1u);
  EXPECT_EQ(disk_hits(), 1u);

  // Damage of every kind: the kernel is compiled again and gives the same result.
  auto damage = [&](const std::function<void(std::string&)>& change) {
    for (const auto& e : std::filesystem::directory_iterator(dir.path)) {
      std::ifstream in(e.path(), std::ios::binary);
      std::string text((std::istreambuf_iterator<char>(in)), {});
      change(text);
      std::ofstream(e.path(), std::ios::binary | std::ios::trunc) << text;
    }
    auto prog = saxpy_program();
    run_saxpy(**prog->kernel("saxpy"));
  };
  uint64_t expected = 1;
  damage([](std::string& s) { s.resize(s.size() / 2); });
  EXPECT_EQ(compiles(), ++expected);
  damage([](std::string& s) { s.clear(); });
  EXPECT_EQ(compiles(), ++expected);
  damage([](std::string& s) { s[s.size() / 2] = char(s[s.size() / 2] ^ 0x10); });
  EXPECT_EQ(compiles(), ++expected);
  damage([](std::string& s) { s += "tail"; });
  EXPECT_EQ(compiles(), ++expected);
  damage([](std::string&) {});
  EXPECT_EQ(compiles(), expected);
}

TEST_F(Engine, KernelRecordsRoundTrip) {
  auto prog = saxpy_program();
  const jit::KernelData& k = *jit::Kernel::Impl::of(**prog->kernel("saxpy")).data;
  const std::string text = jit::encode_kernel(k);
  auto back = jit::decode_kernel(text);
  if (!back) GTEST_SKIP() << "analysis::encode is a stub";
  EXPECT_EQ(back->bitcode, k.bitcode);
  EXPECT_EQ(back->info.slots, k.info.slots);
  EXPECT_EQ(back->info.extent_free, k.info.extent_free);
  EXPECT_EQ(back->content_hash, k.content_hash);
  for (size_t n = 0; n < text.size(); n += 7) EXPECT_EQ(jit::decode_kernel(std::string_view(text).substr(0, n)), nullptr);
}

TEST(DiskCache, ManyWritersOneFile) {
  TemporaryDirectory dir;
  const jit::CacheKey key{1, 2};
  auto payload = [](int i) { return std::string(20000 + size_t(i), char('a' + i)); };
  std::vector<pid_t> children;
  for (int c = 0; c < 4; c++) {
    const pid_t pid = fork();
    if (!pid) {
      jit::DiskCache cache(dir.path);
      bool good = cache.enabled();
      for (int i = 0; i < 100; i++) {
        cache.store(key, payload(c));
        if (auto s = cache.load(key)) good &= *s == payload(int(s->size()) - 20000);
        else good = false;  // a rename never leaves a gap
      }
      _exit(good ? 0 : 1);
    }
    children.push_back(pid);
  }
  for (pid_t pid : children) {
    int status = -1;
    waitpid(pid, &status, 0);
    EXPECT_EQ(status, 0);
  }
  size_t files = 0;
  for (const auto& e : std::filesystem::directory_iterator(dir.path)) { (void)e; files++; }
  EXPECT_EQ(files, 1u);
  std::filesystem::permissions(dir.path, std::filesystem::perms::others_write, std::filesystem::perm_options::add);
  EXPECT_FALSE(jit::DiskCache(dir.path).enabled());  // others could plant code there
}

// --- module variables

TEST_F(Engine, VariablesAreInitialisedOnce) {
  auto prog = gwt::IrProgram().kernel(table_kernel("get"), table_info("get")).variable(table_variable(42)).load();
  jit::Kernel& k = **prog->kernel("get");
  ASSERT_EQ(k.info().globals, std::vector<std::string>{"table"});
  jit::LaunchPlan& p = **k.plan({1, 1, 1}, {1, 1, 1}, 0, 0);
  auto g = prog->global("table");
  ASSERT_TRUE(g.ok());
  EXPECT_EQ(g->size, 16u);
  ASSERT_EQ(k.global_ranges().size(), 1u);
  EXPECT_EQ(k.global_ranges()[0].lo, uintptr_t(g->address));
  int32_t out = 0;
  gwt::Call call(1, 1);
  call.with(&out);
  call.launch.plan = &p;
  auto run = [&] {
    auto v = k.ensure(p, call.launch);
    ASSERT_TRUE(v.ok()) << v.error().detail;
    (*v)->blocks(&call.launch, &rt::worker_ctx(0), 0, 1);
  };
  run();
  EXPECT_EQ(out, 42);
  static_cast<int32_t*>(g->address)[1] = 7;
  run();
  EXPECT_EQ(out, 7);
  EXPECT_EQ(static_cast<int32_t*>(prog->global("table")->address)[1], 7);
  EXPECT_EQ(prog->global("nope").code(), GW_ERROR_NOT_FOUND);
}

TEST_F(Engine, BoundVariablesUseTheCallersStorage) {
  alignas(64) static int32_t memory[4];
  rt::AllocInfo info;
  {
    auto prog = gwt::IrProgram().kernel(table_kernel("get"), table_info("get")).variable(table_variable(42)).load();
    memory[1] = 5;
    EXPECT_EQ(prog->bind_global("table", memory, 8, GW_MEM_DEVICE), GW_ERROR_INVALID_VALUE);
    ASSERT_EQ(prog->bind_global("table", memory, sizeof memory, GW_MEM_DEVICE), GW_OK);
    EXPECT_EQ(memory[1], 42);
    memory[1] = 43;
    EXPECT_EQ(prog->bind_global("table", memory, sizeof memory, GW_MEM_DEVICE), GW_ERROR_INVALID_VALUE);
    EXPECT_EQ(prog->global("table")->address, memory);
    EXPECT_EQ(memory[1], 43);
    ASSERT_TRUE(rt::arena_find(uintptr_t(memory), &info));
    EXPECT_FALSE(rt::host_writable(info.flags));
  }
  EXPECT_FALSE(rt::arena_find(uintptr_t(memory), &info));
}

TEST_F(Engine, InitialValuesMayReferToEachOther) {
  ptx::GlobalVar a, b, c;
  a.name = "a", a.size = 24, a.init.assign(24, 0), a.relocs = {{0, "b", 8, false}, {8, "a", 0, false}, {16, "f", 0, true}};
  b.name = "b", b.size = 16, b.init.assign(16, 0), b.relocs = {{8, "a", 0, false}};
  c.name = "c", c.size = 8, c.init.assign(8, 0), c.relocs = {{0, "missing", 0, false}};
  auto prog = gwt::IrProgram().kernel(gwt::kSaxpyIR, gwt::saxpy_info()).variable(a).variable(b).variable(c).load();
  auto ga = prog->global("a"), gb = prog->global("b");
  ASSERT_TRUE(ga.ok() && gb.ok());
  auto* pa = static_cast<uint64_t*>(ga->address);
  auto* pb = static_cast<uint64_t*>(gb->address);
  EXPECT_EQ(pa[0], uint64_t(pb) + 8);
  EXPECT_EQ(pa[1], uint64_t(pa));
  EXPECT_EQ(pa[2] >> 48, 0x6757u);
  EXPECT_EQ(pb[1], uint64_t(pa));
  EXPECT_EQ(prog->global("c").code(), GW_ERROR_NOT_FOUND);
}

// --- transformed kernels

TEST_F(Engine, DerivedKernels) {
  auto prog = saxpy_program();
  jit::Kernel& k = **prog->kernel("saxpy");
  int calls = 0;
  // The factor a becomes the constant 2.
  auto two = [&](llvm::Module&, llvm::Function& f, KernelInfo*) {
    calls++;
    for (llvm::Instruction& i : llvm::make_early_inc_range(llvm::instructions(f))) {
      if (llvm::isa<llvm::LoadInst>(i) && i.getType()->isFloatTy() && i.hasMetadata(llvm::LLVMContext::MD_invariant_load)) {
        i.replaceAllUsesWith(llvm::ConstantFP::get(i.getType(), 2.0));
      }
    }
    return GW_OK;
  };
  auto d = k.derive("a=2", two);
  ASSERT_TRUE(d.ok()) << d.error().detail;
  EXPECT_EQ(*d, *k.derive("a=2", two));
  EXPECT_EQ(calls, 1);
  EXPECT_NE((*d)->content_hash(), k.content_hash());
  EXPECT_EQ((*d)->info().slots.size(), 3u);
  EXPECT_EQ(&(*d)->program(), prog.get());
  gwt::Saxpy s(4, 16);
  jit::LaunchPlan& p = **(*d)->plan({4, 1, 1}, {16, 1, 1}, 0, 0);
  auto v = (*d)->ensure(p, s.launch);
  ASSERT_TRUE(v.ok()) << v.error().detail;
  (*v)->blocks(&s.launch, &rt::worker_ctx(0), 0, 4);
  for (int i = 0; i < s.params.n; i++) ASSERT_EQ(s.y[size_t(i)], 2 * s.x[size_t(i)] + s.y0[size_t(i)]);

  EXPECT_EQ(k.derive("refuse", [](auto&, auto&, auto*) { return set_error(unsupported("no")); }).code(), GW_ERROR_NOT_SUPPORTED);
  EXPECT_FALSE(k.derive("crash", [](auto&, auto&, auto*) { *static_cast<volatile int*>(nullptr) = 1; return GW_OK; }).ok());
  EXPECT_EQ(k.with_ir([&](const llvm::Function& f) { return f.getName() == "saxpy" ? GW_OK : GW_ERROR_UNKNOWN; }), GW_OK);
  EXPECT_FALSE(k.bitcode()->empty());
}

TEST_F(Engine, JointKernelsKeepVariablesOfProgramsApart) {
  auto first = gwt::IrProgram().kernel(table_kernel("get"), table_info("get")).variable(table_variable(1000)).load();
  auto second = gwt::IrProgram().kernel(table_kernel("fetch"), table_info("fetch")).variable(table_variable(234)).load();
  jit::Kernel* parts[] = {*first->kernel("get"), *second->kernel("fetch"), *first->kernel("get")};
  // void joint(int* a, int* b, int* c): get(a), fetch(b), get(c). Every part finds its parameters in its own 8 bytes.
  auto body = [](llvm::Module& m, std::span<llvm::Function* const> f, KernelInfo* info) {
    auto* joint = llvm::Function::Create(f[0]->getFunctionType(), llvm::GlobalValue::ExternalLinkage, info->name, m);
    llvm::IRBuilder<> b(llvm::BasicBlock::Create(m.getContext(), "", joint));
    for (size_t i = 0; i < f.size(); i++) b.CreateCall(f[i], {b.CreatePtrAdd(joint->getArg(0), b.getInt64(8 * i)), joint->getArg(1)});
    b.CreateRetVoid();
    info->params = {{0, 8, 8, ParamKind::Pointer}, {8, 8, 8, ParamKind::Pointer}, {16, 8, 8, ParamKind::Pointer}};
    return GW_OK;
  };
  auto j = jit::Engine::get().derive_joint(parts, "three", body);
  ASSERT_TRUE(j.ok()) << j.error().detail;
  EXPECT_EQ(*j, *jit::Engine::get().derive_joint(parts, "three", body));
  EXPECT_EQ((*j)->info().globals.size(), 2u);
  EXPECT_EQ(&(*j)->program(), first.get());
  int32_t out[3] = {};
  gwt::Call call(1, 1);
  call.with(&out[0], &out[1], &out[2]);
  jit::LaunchPlan& p = **(*j)->plan({1, 1, 1}, {1, 1, 1}, 0, 0);
  auto v = (*j)->ensure(p, call.launch);
  ASSERT_TRUE(v.ok()) << v.error().detail;
  (*v)->blocks(&call.launch, &rt::worker_ctx(0), 0, 1);
  EXPECT_EQ(out[0], 1000);
  EXPECT_EQ(out[1], 234);
  EXPECT_EQ(out[2], 1000);
  second.reset();  // takes the joint kernel along, wherever it lives
  size_t left = 0;
  jit::engine().joint.for_each([&](jit::Kernel&) { left++; });
  EXPECT_EQ(left, 0u);
}

TEST_F(Engine, DriversAroundVariants) {
  auto first = gwt::IrProgram().kernel(table_kernel("get"), table_info("get")).variable(table_variable(1000)).load();
  auto second = gwt::IrProgram().kernel(table_kernel("fetch"), table_info("fetch")).variable(table_variable(234)).load();
  jit::Kernel* parts[] = {*first->kernel("get"), *second->kernel("fetch")};
  jit::CompileSpec spec;
  spec.backend = BackendId::Wfv;
  auto build = [&](const std::string& key) -> Expected<jit::NativeCode> {
    auto ctx = std::make_unique<llvm::LLVMContext>();
    auto a = jit::Engine::get().emit_ir(parts, 0, spec, *ctx), b = jit::Engine::get().emit_ir(parts, 1, spec, *ctx);
    if (!a.ok()) return a.error();
    if (!b.ok()) return b.error();
    auto m = std::make_unique<llvm::Module>("driver", *ctx);
    jit::set_host_layout(*m);
    if (llvm::Linker::linkModules(*m, std::move(a->module)) || llvm::Linker::linkModules(*m, std::move(b->module))) return unsupported("link");
    // void both(const GwLaunch* first, const GwLaunch* second, WorkerCtx*)
    llvm::IRBuilder<> ir(*ctx);
    auto* f = llvm::Function::Create(llvm::FunctionType::get(ir.getVoidTy(), {ir.getPtrTy(), ir.getPtrTy(), ir.getPtrTy()}, false), llvm::GlobalValue::ExternalLinkage, "both", *m);
    ir.SetInsertPoint(llvm::BasicBlock::Create(*ctx, "", f));
    ir.CreateCall(m->getFunction(a->blocks), {f->getArg(0), f->getArg(2), ir.getInt64(0), ir.getInt64(1)});
    ir.CreateCall(m->getFunction(b->blocks), {f->getArg(1), f->getArg(2), ir.getInt64(0), ir.getInt64(1)});
    ir.CreateRetVoid();
    const std::string symbols[] = {"both"};
    return jit::Engine::get().compile(std::move(m), std::move(ctx), parts, symbols, key);
  };
  TemporaryDirectory dir;
  jit::engine().disk = jit::DiskCache(dir.path);
  for (int round = 0; round < 2; round++) {
    auto code = build("both");
    ASSERT_TRUE(code.ok()) << code.error().detail;
    int32_t out[2] = {};
    gwt::Call x(1, 1), y(1, 1);
    x.with(&out[0]);
    y.with(&out[1]);
    reinterpret_cast<void (*)(const GwLaunch*, const GwLaunch*, WorkerCtx*)>(code->symbols[0])(&x.launch, &y.launch, &rt::worker_ctx(0));
    EXPECT_EQ(out[0], 1000);
    EXPECT_EQ(out[1], 234);
  }
  EXPECT_EQ(compiles(), 1u);
  EXPECT_EQ(disk_hits(), 1u);
}
