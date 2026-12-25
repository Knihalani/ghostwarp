// Parsing and linking: what is accepted, what the messages say, what the rest of the engine learns about a program.
#include <gtest/gtest.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include "ptx/ast.h"
#include "ptx/frontend.h"

namespace {

using namespace gw;
using ptx::Source;

const std::string kHeader = ".version 8.5\n.target sm_90\n.address_size 64\n";  // three lines

std::shared_ptr<const Source> parse(std::vector<std::string> texts) {
  std::vector<std::string_view> views;
  for (std::string& t : texts) views.push_back(t = kHeader + t);
  auto r = Source::parse(views);
  if (!r) { ADD_FAILURE() << r.error().detail; return nullptr; }
  return *r;
}
Error error_of(std::vector<std::string> texts) {
  std::vector<std::string_view> views;
  for (std::string& t : texts) views.push_back(t = kHeader + t);
  auto r = Source::parse(views);
  if (!r) return r.error();
  ADD_FAILURE() << "parsed: " << texts[0];
  return {};
}
const ptx::GlobalVar* global(const Source& s, std::string_view name) {
  for (const auto& g : s.globals()) if (g.name == name) return &g;
  return nullptr;
}
template <class T> T value_at(const ptx::GlobalVar& g, size_t offset) {
  T v{};
  if (offset + sizeof v <= g.init.size()) std::memcpy(&v, g.init.data() + offset, sizeof v);
  return v;
}

// ---- errors ----

TEST(Parser, SyntaxErrorsCarryTheLine) {
  const struct { const char* text; int line; const char* part; } cases[] = {
      {".visible .entry k() {\n  .reg .b32 %a;\n  add.u32 %a %a, 1;\n}\n", 6, ""},
      {".visible .entry k() {\n  .reg .b32 %a;\n  mov.u32 %a, %nothing;\n}\n", 6, "%nothing"},
      {".visible .entry k() {\n  bra $nowhere;\n}\n", 5, "$nowhere"},
      {".visible .entry k() {\n  ret;\n", 4, "not closed"},
      {".visible .entry k() {\n  ret\n}\n", 6, ""},
      {".global .u32 x = {1, 2;\n", 4, ""},
      {".global .u32 x[2] = {1, 2, 3};\n", 4, ""},
      {".visible .entry k() { ret; }\n/* unfinished\n", 5, ""},
      {".visible .entry k(.param .u32 a, .param .u32 a) { ret; }\n", 4, "a"},
      {".visible .entry k() { ret; }\n.visible .entry k() { ret; }\n", 5, "k"},
      {".visible .entry k() {\n  .reg .b32 %a;\n  .reg .b32 %a;\n  ret;\n}\n", 6, "%a"},
      {".visible .entry k() {\nx:\n  ret;\nx:\n  ret;\n}\n", 7, "x"},
      {"}\n", 4, ""},
      {".visible .entry k() {\n  .reg .b32 %a;\n  vadd4.u32.u32.u32 %a.b4, %a, %a, %a;\n}\n", 6, "selector"},
      {".visible .entry k() {\n  .reg .b32 %a;\n  vadd4.u32.u32.u32 %a.b13, %a, %a, %a;\n}\n", 6, "selector"},
      {".visible .entry k() {\n  .reg .b32 %a;\n  vadd2.u32.u32.u32 %a, %a.h4, %a, %a;\n}\n", 6, "selector"},
      {".visible .entry k() {\n  .reg .b32 %a;\n  vadd.u32.u32.u32 %a, %a, %a, %a;\n}\n", 6, "operand c"},
      {".visible .entry k() {\n  .reg .b32 %a;\n  vadd.u32.u32 %a, %a, %a;\n}\n", 6, "three types"},
  };
  for (const auto& c : cases) {
    const Error e = error_of({c.text});
    EXPECT_EQ(e.code, GW_ERROR_INVALID_PTX) << c.text;
    EXPECT_TRUE(e.detail.starts_with("line " + std::to_string(c.line) + ": ")) << c.text << "said: " << e.detail;
    EXPECT_NE(e.detail.find(c.part), std::string::npos) << e.detail;
    EXPECT_EQ(e.detail.find('\n'), std::string::npos) << e.detail;
  }
}

TEST(Parser, NeverCrashesOnDamagedText) {
  const std::string text = ".global .align 8 .u64 t[2] = {f, 0};\n.func (.param .b32 r) f(.param .b32 x) { ret; }\n.visible .entry k(.param .u64 p) {\n .reg .b64 %a<4>;\n"
                           " .reg .pred %q;\n ld.param.u64 %a1, [p+0];\nl:\n @!%q bra l;\n { .param .b32 z[2]; st.param.v2.b32 [z], {1, 2}; }\n t2: .branchtargets l;\n ret;\n}\n";
  for (size_t cut = 0; cut < text.size(); cut++) {
    const std::string pieces[] = {text.substr(0, cut), text.substr(cut), text.substr(0, cut) + text.substr(std::min(cut + 3, text.size())),
                                  text.substr(0, cut) + "{" + text.substr(cut), text.substr(0, cut) + "\x80" + text.substr(cut)};
    for (const std::string& p : pieces) {
      const std::string_view view = p;
      const auto r = Source::parse({&view, 1});
      if (!r) EXPECT_EQ(r.code(), GW_ERROR_INVALID_PTX);
    }
  }
}

// What a later PTX version may add. What such a directive declares is unknown where it is used.
TEST(Parser, UnknownDirectivesAreIgnored) {
  const auto s = parse({".profile fast, 3\n.visible .layout(.x(1, 2)) y\n.visible .entry k()\n.later_hint 4\n{\n  .reg .b32 %a;\n  .hint \"text\", {1,\n 2}; mov.u32 %a, 1;\n"
                        "  .mark 7\n  {\n    mov.u32 %a, 2;\n  }\n  ret;\n}\n.table t\n{\n  .entry nobody() { }\n}\n.visible .entry last() .language \"cuda c++\", 0x7 .maxnreg 9 { ret; }\n"});
  ASSERT_TRUE(s);
  EXPECT_EQ(std::vector<std::string>(s->kernels().begin(), s->kernels().end()), (std::vector<std::string>{"k", "last"}));
  EXPECT_EQ(s->ast().find("k")->code.size(), 3u);
  const Error e = error_of({".array .u32 a[4];\n.visible .entry k() {\n  .reg .b64 %a;\n  mov.u64 %a, a;\n  ret;\n}\n"});
  EXPECT_EQ(e.code, GW_ERROR_INVALID_PTX);
  EXPECT_TRUE(e.detail.starts_with("line 7: ")) << e.detail;
}

// An instruction this front end does not know must not keep a program from loading, only the kernels that use it from running.
TEST(Parser, UnknownInstructionsFailWhereTheyAreUsed) {
  const auto s = parse({".visible .entry good() { ret; }\n.visible .entry bad() {\n  .reg .f32 %f<4>;\n  tex.2d.v4.f32.f32 {%f0, %f1, %f2, %f3}, [image, {%f0, %f1}];\n  ret;\n}\n"
                        ".func helper() {\n  .reg .b32 %a;\n  sust.b.1d.b32.trap [surface, {%a}], %a;\n  ret;\n}\n.visible .entry indirect() { call helper; ret; }\n"
                        ".visible .entry rounding() {\n  .reg .f32 %f;\n  add.rx.f32 %f, %f, %f;\n  ret;\n}\n"});
  ASSERT_TRUE(s);
  llvm::LLVMContext c;
  EXPECT_TRUE(ptx::lower(*s, "good", c).ok());
  const struct { const char* kernel; const char* line; const char* part; } cases[] = {
      {"bad", "line 7: ", "tex.2d.v4.f32.f32"}, {"indirect", "line 12: ", "sust.b.1d.b32.trap"}, {"rounding", "line 18: ", "add.rx.f32"}};
  for (const auto& x : cases) {
    const auto r = ptx::lower(*s, x.kernel, c);
    ASSERT_FALSE(r.ok()) << x.kernel;
    EXPECT_EQ(r.code(), GW_ERROR_NOT_SUPPORTED);
    EXPECT_TRUE(r.error().detail.starts_with(x.line)) << r.error().detail;
    EXPECT_NE(r.error().detail.find(x.part), std::string::npos) << r.error().detail;
  }
  const auto missing = ptx::lower(*s, "nobody", c);
  ASSERT_FALSE(missing.ok());
  EXPECT_EQ(missing.code(), GW_ERROR_NOT_FOUND);
}

// ---- declarations ----

TEST(Parser, Initialisers) {
  const auto s = parse({
      ".global .align 4 .u32 a[4] = {1, 0x10, 017, 0b101};\n"
      ".global .align 4 .f32 f[3] = {0f3F800000, 0d4000000000000000, -1.5};\n"
      ".const .align 2 .s16 grid[2][3] = {{1, -2}, {3, 4, 5}};\n"
      ".global .align 8 .u64 p[3] = {a, a+8, generic(grid)+2};\n"
      ".global .align 1 .b8 bytes[12] = {0xff, 1, 0, 0, 0xFF(a), 0xFF00(a), 0xFF0000(a), 0xFF000000(a), 0xFF00000000(a), "
      "0xFF0000000000(a), 0xFF000000000000(a), 0xFF00000000000000(a)};\n"
      ".global .align 4 .u32 e = (1 << 4) | (7 > 3 ? 2 : 9);\n.global .align 16 .b8 blank[100];\n.global .attribute(.managed) .align 4 .u32 m;\n"
      ".global .align 4 .u32 inferred[] = {1, 2, 3, 4, 5};\n"});
  ASSERT_TRUE(s);
  const auto* a = global(*s, "a");
  ASSERT_NE(a, nullptr);
  EXPECT_EQ(a->size, 16u);
  EXPECT_EQ(value_at<uint32_t>(*a, 4), 16u);
  EXPECT_EQ(value_at<uint32_t>(*a, 8), 15u);
  EXPECT_EQ(value_at<uint32_t>(*a, 12), 5u);
  const auto* f = global(*s, "f");
  EXPECT_EQ(value_at<float>(*f, 0), 1.0f);
  EXPECT_EQ(value_at<float>(*f, 4), 2.0f);
  EXPECT_EQ(value_at<float>(*f, 8), -1.5f);
  const auto* grid = global(*s, "grid");
  EXPECT_TRUE(grid->is_const);
  EXPECT_EQ(grid->size, 12u);
  const int16_t expected[6] = {1, -2, 0, 3, 4, 5};
  for (size_t i = 0; i < 6; i++) EXPECT_EQ(value_at<int16_t>(*grid, 2 * i), expected[i]) << i;
  const auto* p = global(*s, "p");
  ASSERT_EQ(p->relocs.size(), 3u);
  EXPECT_EQ(p->relocs[1].symbol, "a");
  EXPECT_EQ(p->relocs[1].addend, 8);
  EXPECT_EQ(p->relocs[2].symbol, "grid");
  EXPECT_EQ(p->relocs[2].offset, 16u);
  EXPECT_EQ(p->relocs[2].addend, 2);
  EXPECT_EQ(value_at<uint64_t>(*p, 8), 0u);
  const auto* bytes = global(*s, "bytes");  // the address of a, one byte at a time
  ASSERT_EQ(bytes->relocs.size(), 1u);
  EXPECT_EQ(bytes->relocs[0].offset, 4u);
  EXPECT_EQ(value_at<uint8_t>(*bytes, 0), 0xff);
  EXPECT_EQ(value_at<uint32_t>(*global(*s, "e"), 0), 18u);
  EXPECT_TRUE(global(*s, "blank")->init.empty());
  EXPECT_EQ(global(*s, "blank")->align, 16u);
  EXPECT_TRUE(global(*s, "m")->is_managed);
  EXPECT_EQ(global(*s, "inferred")->size, 20u);
}

TEST(Parser, ParametersArePackedLikeAStruct) {
  const auto s = parse({".visible .entry k(.param .u8 a, .param .u64 .ptr .global .align 4 b, .param .align 16 .b8 c[20], .param .f64 d, .param .u16 e)\n"
                        ".maxntid 64, 2, 1\n.reqntid 32\n{\n  ret;\n}\n"});
  ASSERT_TRUE(s);
  const auto info = ptx::describe(*s, "k");
  ASSERT_TRUE(info.ok()) << info.error().detail;
  const uint32_t offsets[] = {0, 8, 16, 40, 48}, sizes[] = {1, 8, 20, 8, 2};
  ASSERT_EQ(info->params.size(), 5u);
  for (size_t i = 0; i < 5; i++) {
    EXPECT_EQ(info->params[i].offset, offsets[i]) << i;
    EXPECT_EQ(info->params[i].size, sizes[i]) << i;
  }
  EXPECT_EQ(info->param_bytes, 50u);
  EXPECT_EQ(info->params[1].kind, ParamKind::Pointer);
  EXPECT_EQ(info->params[2].kind, ParamKind::Bytes);
  EXPECT_EQ(info->max_block[0], 64u);
  EXPECT_EQ(info->max_block[1], 2u);
  EXPECT_EQ(info->required_block[0], 32u);
}

TEST(Parser, SharedVariablesOfTheKernelAddUp) {
  const auto s = parse({".shared .align 4 .b8 used[12];\n.shared .align 8 .b8 unused[1000];\n.extern .shared .align 4 .b8 dynamic[];\n"
                        ".visible .entry k() {\n  .shared .align 16 .b8 own[8];\n  .reg .b32 %a;\n  mov.u32 %a, used;\n  mov.u32 %a, own;\n  ret;\n}\n"});
  ASSERT_TRUE(s);
  const auto info = ptx::describe(*s, "k");
  ASSERT_TRUE(info.ok());
  EXPECT_GE(info->static_shared, 24u);
  EXPECT_LT(info->static_shared, 1000u);
}

// ---- linking ----

TEST(Linker, BindsSymbolsAcrossTexts) {
  const auto s = parse({
      ".extern .global .align 4 .u32 table[4];\n.extern .func (.param .b32 r) f(.param .b32 x);\n.global .u32 counter = 1;\n"
      ".visible .entry k() {\n  .reg .b64 %a;\n  .reg .b32 %v;\n  mov.u64 %a, table;\n  mov.u64 %a, counter;\n"
      "  { .param .b32 p; .param .b32 q; st.param.b32 [p], 1; call (q), f, (p); ld.param.b32 %v, [q]; }\n  ret;\n}\n",
      ".visible .global .align 4 .u32 table[4] = {1, 2, 3, 4};\n.global .u32 counter = 2;\n.weak .global .u32 shared_weak = 5;\n"
      ".visible .func (.param .b32 r) f(.param .b32 x) {\n  .reg .b64 %a;\n  mov.u64 %a, counter;\n  ret;\n}\n",
      ".weak .global .u32 shared_weak = 5;\n"});
  ASSERT_TRUE(s);
  EXPECT_EQ(global(*s, "table")->init.size(), 16u);
  std::string name;
  EXPECT_FALSE(s->has_unresolved_externs(&name)) << name;
  int counters = 0, weak = 0;        // statics of two texts stay apart, weak ones collapse
  for (const auto& g : s->globals()) counters += g.name.starts_with("counter"), weak += g.name == "shared_weak";
  EXPECT_EQ(counters, 2);
  EXPECT_EQ(weak, 1);
  llvm::LLVMContext c;
  const auto low = ptx::lower(*s, "k", c);
  ASSERT_TRUE(low.ok()) << low.error().detail;
  int variables = 0;
  for (const auto& g : low->module->globals()) { (void)g; variables++; }
  EXPECT_EQ(variables, 3);
}

TEST(Linker, ReportsDuplicatesAndMissingSymbols) {
  const Error e = error_of({".visible .global .u32 x = 1;\n", ".visible .global .u32 x = 2;\n"});
  EXPECT_EQ(e.code, GW_ERROR_INVALID_PTX);
  EXPECT_NE(e.detail.find("x"), std::string::npos) << e.detail;
  const auto s = parse({".extern .func nowhere();\n.visible .entry k() { call nowhere; ret; }\n.extern .func (.param .b32 r) vprintf(.param .b64 f, .param .b64 a);\n"
                        ".extern .func (.param .b32 r) __nv_expf(.param .b32 x);\n"});
  ASSERT_TRUE(s);
  std::string name;
  EXPECT_TRUE(s->has_unresolved_externs(&name));
  EXPECT_EQ(name, "nowhere");
}

// ---- identity ----

TEST(Source, HashIgnoresLayoutButNothingElse) {
  const std::string text = ".visible .entry k(.param .u32 n) {\n  .reg .b32 %a;\n  ld.param.u32 %a, [n];\n  add.u32 %a, %a, 1;\n  ret;\n}\n";
  const uint64_t h = parse({text})->hash();
  EXPECT_EQ(parse({"// a comment\n" + text + "\n\n"})->hash(), h);
  std::string other = text;
  other.replace(other.find("%a, 1"), 5, "%a, 2");
  EXPECT_NE(parse({other})->hash(), h);
  other = text;
  other.replace(other.find("add.u32"), 7, "add.s32");
  EXPECT_NE(parse({other})->hash(), h);
}

TEST(Source, FunctionTokens) {
  const uint64_t a = ptx::function_token("_ZN4Base1fEv"), b = ptx::function_token("_ZN7Derived1fEv");
  EXPECT_NE(a, b);
  EXPECT_EQ(a >> 48, 0x6757u);       // cannot be mistaken for a user address
  EXPECT_EQ(a, ptx::function_token("_ZN4Base1fEv"));
}

}  // namespace
