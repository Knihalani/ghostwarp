#include "aot/store.h"

#include <cstdlib>
#include <filesystem>

#include "sample_image.h"
#include "support/gw_test.h"

using namespace gw;
using namespace gw::aot;

namespace {
struct TempDir {
  TempDir() { char n[] = "/tmp/gw_store_XXXXXX"; path = mkdtemp(n); }
  ~TempDir() { std::filesystem::remove_all(path); }
  std::string path;
};
std::shared_ptr<Image> embedded(BuildOptions o) {
  const std::string bytes = gwt::image_of(gwt::kSaxpyIR, gwt::saxpy_info(), std::move(o));
  auto i = Image::attach(bytes.data(), bytes.size());
  EXPECT_TRUE(i.ok());
  return *i;
}
void run(const Code& c) { gwt::Saxpy s(3, 32); c.variant.blocks(&s.launch, nullptr, 0, 3); s.expect_done(); }
}  // namespace

TEST(Store, OffersTheBestEmbeddedCode) {
  BuildOptions o;
  o.targets = {{Isa::Avx2}, {Isa::Avx512Base}};
  o.shapes = {{"", {0, 0, 0}, {32, 1, 1}, {}}};
  const auto image = embedded(o);
  ASSERT_EQ(image->variants(), 4u);
  CodeStore store(1, {image}, "");
  const auto known = store.known(image->kernel_content(0), {});
  ASSERT_EQ(known.size(), 2u);       // any block, and blocks of 32
  for (const Code& c : known) { EXPECT_EQ(c.variant.spec.isa, std::min(isa(), Isa::Avx512Base)); run(c); }
  EXPECT_TRUE(store.known(12345, {}).empty());
  EXPECT_EQ(store.profile(), nullptr);
}

TEST(Store, RemembersNewCode) {
  TempDir d;
  auto k = canonical_from_ir(gwt::kSaxpyIR, gwt::saxpy_info());
  ASSERT_TRUE(k.ok());
  jit::CompileSpec spec;
  spec.isa = Isa::Avx2;
  spec.entries = jit::kBlocks | jit::kBox;
  {
    CodeStore store(7, {}, d.path);
    EXPECT_TRUE(store.known(k->content, {}).empty());
    EXPECT_EQ(store.find(k->content, spec.key(), {}), nullptr);
    auto bytes = variant_image(*k, jit::BackendId::Scalar, spec);
    ASSERT_TRUE(bytes.ok()) << bytes.error().detail;
    auto code = store.add(*bytes, {});
    ASSERT_TRUE(code.ok()) << code.error().detail;
    run(*code);
    EXPECT_EQ(store.known(k->content, {}).size(), 1u);
    EXPECT_FALSE(store.add("nonsense", {}).ok());
    EXPECT_NE(store.profile(), nullptr);
  }
  CodeStore next(7, {}, d.path);     // the next run
  auto code = next.find(k->content, spec.key(), {});
  ASSERT_TRUE(code);
  run(*code);
  EXPECT_EQ(next.known(k->content, {}).size(), 1u);
  EXPECT_TRUE(CodeStore(8, {}, d.path).known(k->content, {}).empty());  // another program
}
