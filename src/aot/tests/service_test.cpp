#include "aot/service/service.h"

#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <thread>

#include "sample_image.h"
#include "support/gw_test.h"

using namespace gw;
using namespace gw::aot;

namespace {
CanonicalKernel saxpy() { auto k = canonical_from_ir(gwt::kSaxpyIR, gwt::saxpy_info()); EXPECT_TRUE(k.ok()); return std::move(*k); }
jit::CompileSpec spec_for(Isa isa) { jit::CompileSpec s; s.isa = isa; s.entries = jit::kBlocks | jit::kBox; return s; }
std::unique_ptr<CompilerProcess> compiler() {
  auto c = CompilerProcess::start(GW_TEST_COMPILER);
  EXPECT_TRUE(c.ok()) << c.error().detail;
  return c.ok() ? std::move(*c) : nullptr;
}
void run(const std::string& bytes) {
  auto image = Image::attach(bytes.data(), bytes.size());
  ASSERT_TRUE(image.ok());
  jit::Variant v;
  ASSERT_TRUE((*image)->load(0, &v));
  gwt::Saxpy s(3, 32);
  v.blocks(&s.launch, nullptr, 0, 3);
  s.expect_done();
}
volatile sig_atomic_t child_signals = 0;
}  // namespace

// The other process gives exactly the bytes that compiling here gives, and code that runs.
TEST(Service, SameImageAsInProcess) {
  auto c = compiler();
  ASSERT_TRUE(c);
  const CanonicalKernel k = saxpy();
  const auto here = variant_image(k, jit::BackendId::Scalar, spec_for(Isa::Avx2)), there = c->variant(k, jit::BackendId::Scalar, spec_for(Isa::Avx2));
  ASSERT_TRUE(here.ok()) << here.error().detail;
  ASSERT_TRUE(there.ok()) << there.error().detail;
  EXPECT_TRUE(*here == *there) << "different bytes";
  run(*there);
}

TEST(Service, ErrorsComeBack) {
  auto c = compiler();
  ASSERT_TRUE(c);
  CanonicalKernel k = saxpy();
  k.bitcode = "damaged";
  const auto r = c->variant(k, jit::BackendId::Scalar, spec_for(Isa::Avx2));
  EXPECT_FALSE(r.ok());
  const std::string_view text = "this is not PTX";
  EXPECT_FALSE(c->build({&text, 1}, {}).ok());
  EXPECT_TRUE(c->variant(saxpy(), jit::BackendId::Scalar, spec_for(Isa::Avx2)).ok());  // still there
  EXPECT_FALSE(CompilerProcess::start("/nowhere/gw-compiler").ok());
}

TEST(Service, InvisibleToTheProgram) {
  struct sigaction action {}, before;
  action.sa_handler = [](int) { child_signals = child_signals + 1; };
  sigaction(SIGCHLD, &action, &before);
  {
    auto c = compiler();
    ASSERT_TRUE(c);
    EXPECT_TRUE(c->variant(saxpy(), jit::BackendId::Scalar, spec_for(Isa::Avx2)).ok());
    EXPECT_EQ(waitpid(-1, nullptr, WNOHANG), -1);
    EXPECT_EQ(errno, ECHILD);
  }
  EXPECT_EQ(child_signals, 0);
  sigaction(SIGCHLD, &before, nullptr);
}

TEST(Service, SurvivesACrashOfTheCompiler) {
  auto c = compiler();
  ASSERT_TRUE(c);
  const CanonicalKernel k = saxpy();
  ASSERT_TRUE(c->variant(k, jit::BackendId::Scalar, spec_for(Isa::Avx2)).ok());
  ASSERT_GT(c->process_id(), 0);
  kill(c->process_id(), SIGKILL);
  EXPECT_FALSE(c->variant(k, jit::BackendId::Scalar, spec_for(Isa::Avx2)).ok());
  EXPECT_TRUE(c->variant(k, jit::BackendId::Scalar, spec_for(Isa::Avx2)).ok());
}

TEST(Service, ManyThreads) {
  auto c = compiler();
  ASSERT_TRUE(c);
  const CanonicalKernel k = saxpy();
  std::vector<std::thread> threads;
  for (int t = 0; t < 3; t++) threads.emplace_back([&, t] {
    for (int i = 0; i < 3; i++) EXPECT_TRUE(c->variant(k, jit::BackendId::Scalar, spec_for(t % 2 ? Isa::Avx2 : Isa::Avx512Base)).ok());
  });
  for (auto& t : threads) t.join();
}

TEST(Service, OptionsSurviveTheTrip) {
  BuildOptions o;
  o.targets = {{Isa::Avx2}, {Isa::Amx, true, false}};
  o.shapes = {{"k", {1, 2, 3}, {4, 5, 6}, {{jit::Guard::SlotEquals, 1, 0, 7, 0}}}};
  o.contract = 5;
  Writer w;
  encode(o, w);
  const std::string s = w.take();
  Reader r(s);
  BuildOptions q;
  ASSERT_TRUE(decode(r, &q) && r.done());
  EXPECT_EQ(q.targets, o.targets);
  ASSERT_EQ(q.shapes.size(), 1u);
  EXPECT_TRUE(q.shapes[0].kernel == "k" && q.shapes[0].grid == o.shapes[0].grid && q.shapes[0].block == o.shapes[0].block && q.shapes[0].guards == o.shapes[0].guards);
  EXPECT_TRUE(q.contract == 5 && q.entries == o.entries);
}
