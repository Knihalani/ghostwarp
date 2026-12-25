#include "aot/direct.h"
#include "aot/image.h"
#include "aot/object.h"

#include <fcntl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <cstdlib>
#include <cstring>
#include <random>

#include "sample_image.h"
#include "support/gw_test.h"
#include "support/reference.h"

using namespace gw;
using namespace gw::aot;

namespace {

std::shared_ptr<Image> through_file(const std::string& bytes) {
  char name[] = "/tmp/gw_image_XXXXXX";
  const int fd = mkstemp(name);
  EXPECT_GE(fd, 0);
  unlink(name);
  EXPECT_EQ(write(fd, bytes.data(), bytes.size()), ssize_t(bytes.size()));
  auto image = Image::map(fd, 0, bytes.size());
  close(fd);                         // the mapping stays
  EXPECT_TRUE(image.ok()) << image.error().detail;
  return image.ok() ? *image : nullptr;
}

// Kernel with everything a mini linker gets wrong: calls to the runtime, a constant table that contains addresses, module variables, a constant pool.
constexpr std::string_view kLinksIR = R"(
@counter = external global i32
@a = internal constant [4 x i32] [i32 3, i32 1, i32 4, i32 1]
@b = internal constant [4 x i32] [i32 2, i32 7, i32 1, i32 8]
@table = internal constant [2 x ptr] [ptr @a, ptr @b]
define void @links(ptr noalias readonly %params, ptr noalias %shared) {
  %o = load i64, ptr %params, align 8, !invariant.load !0
  %c = call i32 @gw.ctaid.x()
  %w = call i32 @gw.ntid.x()
  %t = call i32 @gw.tid.x()
  %m = mul i32 %c, %w
  %i = add i32 %m, %t
  %which = and i32 %i, 1
  %slot = getelementptr [2 x ptr], ptr @table, i32 0, i32 %which
  %list = load ptr, ptr %slot, align 8
  %rest = lshr i32 %i, 1
  %index = and i32 %rest, 3
  %item = getelementptr i32, ptr %list, i32 %index
  %v = load i32, ptr %item, align 4
  %k = load i32, ptr @counter, align 4
  %s = add i32 %v, %k
  %now = call i64 @gw_rt_clock64()
  %late = icmp eq i64 %now, 0
  %z = zext i1 %late to i32
  %r = add i32 %s, %z
  %base = inttoptr i64 %o to ptr
  %p = getelementptr i32, ptr %base, i32 %i
  store i32 %r, ptr %p, align 4
  ret void
}
declare i32 @gw.ctaid.x() memory(none)
declare i32 @gw.ntid.x() memory(none)
declare i32 @gw.tid.x() memory(none)
declare i64 @gw_rt_clock64()
!0 = !{}
)";
KernelInfo links_info() {
  KernelInfo k;
  k.name = "links";
  k.params = {{0, 8, 8, ParamKind::Pointer}};
  k.param_bytes = 8;
  k.slots = {{Slot::Param, ParamKind::Pointer, 8, 0, 0}};
  k.globals = {"counter"};
  k.gid_only = true;
  return k;
}

}  // namespace

TEST(Codec, KernelInfoSurvives) {
  KernelInfo k = gwt::affine_info();
  k.may_spin = k.uses_f16 = true;
  k.ftz = FtzMode::Mixed;
  k.required_block[1] = 7;
  k.max_block[2] = 9;
  Writer w;
  encode(k, w);
  const std::string s = w.take();
  KernelInfo q;
  Reader r(s);
  ASSERT_TRUE(decode(r, &q));
  EXPECT_TRUE(r.done());
  Writer again;
  encode(q, again);
  EXPECT_EQ(again.take(), s);
  EXPECT_EQ(q.name, k.name);
  EXPECT_EQ(q.slots, k.slots);
  EXPECT_EQ(q.globals, k.globals);
  EXPECT_TRUE(q.may_spin && q.uses_f16 && !q.uses_f64);
  for (size_t n = 0; n < s.size(); n++) {  // every truncation is noticed
    Reader cut(std::string_view(s).substr(0, n));
    KernelInfo x;
    EXPECT_FALSE(decode(cut, &x));
  }
}

TEST(Codec, SpecSurvives) {
  jit::CompileSpec s;
  s.backend = jit::BackendId::Reform;
  s.isa = Isa::Amx;
  s.bf16 = true;
  s.tile = {8, 3, 4, 1, 0, true};
  s.block = {1, 2, 3};
  s.grid = {4, 5, 6};
  s.guards = {{jit::Guard::SlotInRange, 1, 2, 3, 4}, {jit::Guard::NoAlias, 5, 6, 0, 0}};
  s.inline_budget = 77;
  s.nt = true;
  s.prefetch_bytes = 512;
  s.strip = 9;
  s.loop_mode = 3;
  s.effort = 1;
  Writer w;
  encode(s, w);
  const std::string bytes = w.take();
  Reader r(bytes);
  jit::CompileSpec q;
  ASSERT_TRUE(decode(r, &q));
  EXPECT_EQ(q.key(), s.key());
}

TEST(Image, SaxpyFromAFileAndFromMemory) {
  const std::string bytes = gwt::image_of(gwt::kSaxpyIR, gwt::saxpy_info());
  ASSERT_FALSE(bytes.empty());
  auto copied = Image::attach(bytes.data(), bytes.size());
  ASSERT_TRUE(copied.ok()) << copied.error().detail;
  for (const auto& image : {through_file(bytes), *copied}) {
    ASSERT_TRUE(image);
    EXPECT_EQ(image->header().source, 42u);
    ASSERT_EQ(image->find("saxpy"), 0);
    EXPECT_EQ(image->find("saxp"), -1);
    ProgramInfo program;
    ASSERT_TRUE(image->program(&program));
    EXPECT_EQ(program.kernels, std::vector<std::string>{"saxpy"});
    EXPECT_FALSE(image->needs_binding());
    uint32_t ran = 0;
    for (uint32_t i = 0; i < image->variants(); i++) {
      if (!runnable(image->variant(i))) continue;
      jit::Variant v;
      ASSERT_TRUE(image->load(i, &v));
      EXPECT_EQ(v.spec.key(), image->variant(i).key);
      EXPECT_GT(v.code_bytes, 0u);
      gwt::Saxpy s(3, 32);
      v.blocks(&s.launch, nullptr, 0, 3);
      s.expect_done();
      gwt::Saxpy t(5, 24);
      ASSERT_NE(v.box, nullptr);
      const GwBox left{{0, 0, 0}, {37, 1, 1}}, right{{37, 0, 0}, {120, 1, 1}};
      v.box(&t.launch, nullptr, &right);
      v.box(&t.launch, nullptr, &left);
      t.expect_done();
      ran++;
    }
    EXPECT_GE(ran, 1u);
  }
}

TEST(Image, InlineEntryRunsOrDeclines) {
  BuildOptions o;
  o.targets = {{Isa::Avx2}};
  const std::string bytes = gwt::image_of(gwt::kSaxpyIR, gwt::saxpy_info(), o);
  auto image = Image::attach(bytes.data(), bytes.size());
  ASSERT_TRUE(image.ok());
  jit::Variant v;
  ASSERT_TRUE((*image)->load(0, &v));
  ASSERT_NE(v.inlined, nullptr);
  auto launch = [&](gwt::Saxpy& s, uint32_t grid, uint32_t block) {
    gwFastPlan plan{};
    plan.grid_xy = 1ull << 32 | grid;
    plan.block_xy = 1ull << 32 | block;
    plan.grid_z = plan.block_z = 1;
    void* args[] = {&s.params.n, &s.params.y, &s.params.x, &s.params.a};
    return v.inlined(args, &plan);
  };
  gwt::Saxpy small(2, 16), large(1000, 256);
  const unsigned before = __builtin_ia32_stmxcsr();
  __builtin_ia32_ldmxcsr(0x9FC0);    // the caller's mode is not the kernel's
  EXPECT_EQ(launch(small, 2, 16), 1);
  EXPECT_EQ(__builtin_ia32_stmxcsr() & 0xFFC0, 0x9FC0u);
  __builtin_ia32_ldmxcsr(before);
  small.expect_done();
  EXPECT_EQ(launch(large, 1000, 256), 0);
  EXPECT_EQ(large.y, large.y0);
}

TEST(Image, ImportsTablesAndVariables) {
  const std::string bytes = gwt::image_of(kLinksIR, links_info());
  ASSERT_FALSE(bytes.empty());
  auto image = through_file(bytes);
  ASSERT_TRUE(image);
  ASSERT_TRUE(image->needs_binding());
  EXPECT_EQ(image->bind({}), GW_ERROR_NOT_FOUND);  // nobody knows `counter`
  static int counter = 100;
  ASSERT_EQ(image->bind({[](void*, std::string_view n) -> void* { return n == "counter" ? &counter : nullptr; }, nullptr}), GW_OK) << error_detail();
  for (uint32_t i = 0; i < image->variants(); i++) {
    if (!runnable(image->variant(i))) continue;
    jit::Variant v;
    ASSERT_TRUE(image->load(i, &v));
    int out[24] = {};
    gwt::Call call(3, 8);
    call.with(static_cast<int*>(out));
    v.blocks(&call.launch, nullptr, 0, 3);
    const int expected[8] = {103, 102, 101, 107, 104, 101, 101, 108};
    for (int t = 0; t < 24; t++) EXPECT_EQ(out[t], expected[t % 8]) << t;
  }
}

// A module that is loaded twice has two sets of variables. Both uses of the embedded image must find their own.
alignas(4096) constexpr char g_rom[256 << 10] = {1};   // part of this program's read-only segment, like an image that gwcc embedded
TEST(Image, EmbeddedImageUsedTwice) {
  BuildOptions o;
  o.targets = {{Isa::Avx2}};
  const std::string bytes = gwt::image_of(kLinksIR, links_info(), o);
  ASSERT_LE(bytes.size(), sizeof g_rom);
  void* rom = const_cast<char*>(g_rom);
  __asm__("" : "+r"(rom));           // the compiler may drop writes to a constant that it recognises
  ASSERT_EQ(mprotect(rom, sizeof g_rom, PROT_READ | PROT_WRITE), 0);
  std::memcpy(rom, bytes.data(), bytes.size());
  ASSERT_EQ(mprotect(rom, sizeof g_rom, PROT_READ), 0);
  static int counters[3] = {100, 200, 300};
  auto use = [&](int* counter) {
    auto image = Image::attach(rom, bytes.size());
    if (!image.ok()) { ADD_FAILURE() << image.error().detail; std::abort(); }
    EXPECT_EQ((*image)->bind({[](void* user, std::string_view n) -> void* { return n == "counter" ? user : nullptr; }, counter}), GW_OK) << error_detail();
    return *image;
  };
  auto first_output = [](const Image& image) {
    jit::Variant v;
    EXPECT_TRUE(image.load(0, &v));
    int out[8] = {};
    gwt::Call call(1, 8);
    call.with(static_cast<int*>(out));
    v.blocks(&call.launch, nullptr, 0, 1);
    return out[0];
  };
  auto a = use(&counters[0]);
  EXPECT_TRUE(a->contains(g_rom));   // no copy
  auto b = use(&counters[1]);
  EXPECT_FALSE(b->contains(g_rom));
  EXPECT_EQ(first_output(*a), 103);
  EXPECT_EQ(first_output(*b), 203);
  a.reset();
  auto c = use(&counters[2]);        // free again
  EXPECT_TRUE(c->contains(g_rom));
  EXPECT_EQ(first_output(*c), 303);
  EXPECT_EQ(first_output(*b), 203);
}

TEST(Link, StoresEqualCodeOnce) {
  auto k = canonical_from_ir(kLinksIR, links_info()), other = canonical_from_ir(gwt::kSaxpyIR, gwt::saxpy_info());
  ASSERT_TRUE(k.ok() && other.ok());
  jit::CompileSpec spec;
  spec.isa = Isa::Avx2;
  spec.entries = jit::kBlocks | jit::kBox;
  std::vector<ObjectVariant> v;
  for (const char* prefix : {"a_", "b_", "c_"}) {
    auto o = compile_variant(*prefix == 'c' ? *other : *k, *make_direct_backend(), spec, prefix);
    ASSERT_TRUE(o.ok()) << o.error().detail;
    v.push_back(std::move(*o));
  }
  auto link = [&](std::initializer_list<size_t> which) {
    LinkInput in;
    in.kernels.push_back({k->info, {}, 1});
    in.kernels.push_back({other->info, {}, 2});
    for (size_t i : which) { in.objects.push_back(v[i].object); in.variants.push_back(v[i].input); in.variants.back().kernel = i == 2; }
    auto image = link_image(in);
    EXPECT_TRUE(image.ok()) << image.error().detail;
    return image.ok() ? through_file(*image) : nullptr;
  };
  auto one = link({0}), third = link({2}), all = link({0, 1, 2});
  ASSERT_TRUE(one && third && all);
  EXPECT_EQ(all->variant(0).entry[kEntryBlocks], all->variant(1).entry[kEntryBlocks]);
  EXPECT_EQ(all->variant(0).entry[kEntryBox], all->variant(1).entry[kEntryBox]);
  EXPECT_NE(all->variant(0).entry[kEntryBlocks], all->variant(2).entry[kEntryBlocks]);
  EXPECT_LT(all->header().code_bytes, one->header().code_bytes + third->header().code_bytes + 64);
  static int counter = 100;
  ASSERT_EQ(all->bind({[](void*, std::string_view n) -> void* { return n == "counter" ? &counter : nullptr; }, nullptr}), GW_OK) << error_detail();
  for (uint32_t i = 0; i < 2; i++) {
    jit::Variant x;
    ASSERT_TRUE(all->load(i, &x));
    int out[24] = {};
    gwt::Call call(3, 8);
    call.with(static_cast<int*>(out));
    x.blocks(&call.launch, nullptr, 0, 3);
    const int expected[8] = {103, 102, 101, 107, 104, 101, 101, 108};
    for (int t = 0; t < 24; t++) EXPECT_EQ(out[t], expected[t % 8]) << i << " " << t;
  }
  jit::Variant x;
  ASSERT_TRUE(all->load(2, &x));
  gwt::Saxpy s(3, 32);
  x.blocks(&s.launch, nullptr, 0, 3);
  s.expect_done();
}

TEST(Object, LinksLikeTheJit) {
  auto k = canonical_from_ir(kLinksIR, links_info());
  ASSERT_TRUE(k.ok());
  jit::CompileSpec spec;
  spec.isa = Isa::Avx2;
  spec.entries = jit::kBlocks | jit::kBox;
  auto o = compile_variant(*k, *make_direct_backend(), spec, "gw_");
  ASSERT_TRUE(o.ok()) << o.error().detail;
  static int counter = 100;
  const std::string names[] = {o->input.entry[kEntryBlocks], o->input.entry[kEntryBox], "", "no_such_function"};
  auto code = load_object(o->object, names, [](std::string_view n) -> void* { return n == "counter" ? &counter : nullptr; });
  ASSERT_TRUE(code.ok()) << code.error().detail;
  ASSERT_EQ(code->symbols.size(), 4u);
  EXPECT_TRUE(code->symbols[0] && code->symbols[1]);
  EXPECT_FALSE(code->symbols[2] || code->symbols[3]);
  EXPECT_GT(code->code_bytes, 0u);
  int out[24] = {};
  gwt::Call call(3, 8);
  call.with(static_cast<int*>(out));
  reinterpret_cast<GwBlocksFn>(code->symbols[0])(&call.launch, nullptr, 0, 3);
  const int expected[8] = {103, 102, 101, 107, 104, 101, 101, 108};
  for (int t = 0; t < 24; t++) EXPECT_EQ(out[t], expected[t % 8]) << t;

  auto missing = load_object(o->object, names, nullptr);
  ASSERT_FALSE(missing.ok());
  EXPECT_NE(missing.error().detail.find("counter"), std::string::npos) << missing.error().detail;
  EXPECT_FALSE(load_object("not an object", names, nullptr).ok());
  // Damaged objects are refused or linked, never followed out of bounds.
  std::mt19937 rng(11);
  for (int i = 0; i < 3000; i++) {
    std::string bad = o->object;
    for (int n = 1 + int(rng() % 3); n; n--) bad[rng() % bad.size()] = char(rng());
    (void)load_object(bad, names, [](std::string_view) -> void* { return &counter; });
  }
}

TEST(Image, ConstantsThatBelongToTheRuntime) {
  const std::string bytes = gwt::image_of(gwt::kAffineIR, gwt::affine_info());
  auto image = through_file(bytes);
  ASSERT_TRUE(image);
  static float coef[2] = {2.5f, -0.75f};
  ASSERT_EQ(image->bind({[](void*, std::string_view n) -> void* { return n == "coef" ? coef : nullptr; }, nullptr}), GW_OK) << error_detail();
  std::vector<float> x(100), y(100, -1), want(100, -1);
  for (int i = 0; i < 100; i++) x[size_t(i)] = float(i) * 1.7f - 3;
  struct { const float* x; float* y; int n; } p{x.data(), y.data(), 97}, q{x.data(), want.data(), 97};
  gwt::Call call(7, 16), same(7, 16);
  call.with(p);
  same.with(q);
  jit::Variant v;
  ASSERT_TRUE(image->load(0, &v));
  v.blocks(&call.launch, nullptr, 0, 7);
  const gwt::Symbol symbols[] = {{"coef", coef}};
  gwt::run_reference(gwt::kAffineIR, gwt::affine_info(), same.launch, symbols);
  EXPECT_EQ(std::memcmp(y.data(), want.data(), 400), 0);
}

// Damage never crashes the loader and never goes unnoticed in a file.
TEST(Image, DamageIsNoticed) {
  BuildOptions o;
  o.targets = {{Isa::Avx2}};
  const std::string good = gwt::image_of(kLinksIR, links_info(), o);
  std::mt19937 rng(7);
  for (int round = 0; round < 4000; round++) {
    std::string bad = good;
    const size_t at = rng() % (round % 2 ? 600 : bad.size());
    bad[at] = char(bad[at] ^ (1 + rng() % 255));
    std::shared_ptr<void> none;
    if (at >= 24) { EXPECT_FALSE(Image::adopt(bad.data(), bad.size(), none, true).ok()) << at; }
    // As if the checksum were right: tables may lie, reading them must stay inside the blob.
    auto image = Image::adopt(bad.data(), bad.size(), none, false);
    if (!image.ok()) continue;
    for (uint32_t k = 0; k < (*image)->kernels(); k++) { KernelInfo info; (void)(*image)->info(k, &info); (void)(*image)->kernel_name(k); }
    for (uint32_t v = 0; v < (*image)->variants(); v++) { jit::Variant x; (void)(*image)->load(v, &x); }
    ProgramInfo p;
    (void)(*image)->program(&p);
  }
  for (size_t n = 0; n < good.size(); n += 1 + n / 50) EXPECT_EQ(Image::probe(good.data(), n), 0u);
}

TEST(Link, RefusesWhatItCannotDo) {
  KernelInfo info = links_info();
  info.name = "writes";
  auto k = canonical_from_ir(R"(
@state = internal global i32 0
define void @writes(ptr %params, ptr %shared) {
  %v = load i32, ptr @state
  %w = add i32 %v, 1
  store i32 %w, ptr @state
  ret void
}
)", info);
  ASSERT_TRUE(k.ok()) << k.error().detail;
  CanonicalProgram p;
  p.kernels.push_back(*k);
  auto image = build_image(p, {});
  ASSERT_FALSE(image.ok());
  EXPECT_NE(image.error().detail.find("writable data"), std::string::npos) << image.error().detail;
}

// Random damage to object files: an error or an image, never a crash.
TEST(Link, SurvivesDamagedObjects) {
  auto k = canonical_from_ir(kLinksIR, links_info());
  ASSERT_TRUE(k.ok());
  jit::CompileSpec spec;
  spec.entries = jit::kBlocks | jit::kBox;
  // Reuse the public path for one good object: an image build with a single target gives exactly that input.
  CanonicalProgram p;
  p.kernels.push_back(*k);
  auto v = compile_variant(*k, *make_direct_backend(), spec, "t_");
  ASSERT_TRUE(v.ok()) << v.error().detail;
  LinkInput in;
  in.kernels.push_back({k->info, {}, 1});
  in.variants.push_back(v->input);
  std::mt19937 rng(11);
  int linked = 0;
  for (int round = 0; round < 3000; round++) {
    std::string bad = v->object;
    if (round) for (uint32_t i = 0; i <= rng() % 3; i++) { const size_t at = rng() % bad.size(); bad[at] = char(bad[at] ^ (1u << rng() % 8)); }
    if (round % 5 == 4) bad.resize(rng() % bad.size());
    in.objects = {bad};
    linked += link_image(in).ok();
  }
  EXPECT_GT(linked, 0);
}
