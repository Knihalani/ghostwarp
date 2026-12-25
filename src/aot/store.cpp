#include "aot/store.h"

#include <algorithm>

#include "base/env.h"
#include "base/status.h"

namespace gw::aot {
namespace {

// Same request for another instruction set?
bool same_purpose(const jit::CompileSpec& a, const jit::CompileSpec& b) {
  return a.grid == b.grid && a.block == b.block && a.guards == b.guards && a.contract == b.contract && a.backend == b.backend && a.tile.axis == b.tile.axis;
}
bool bound(Image& image, const Resolver& resolver) {
  if (image.bind(resolver) == GW_OK) return true;
  log(1, "code image is not used: %s", std::string(error_detail()).c_str());
  return false;
}
uint32_t rank(const VariantEntry& e) { return uint32_t(e.isa) * 4 + e.fp16 + e.bf16; }

}  // namespace

CodeStore::CodeStore(uint64_t source, std::vector<std::shared_ptr<Image>> embedded, std::string dir) : source_(source), dir_(std::move(dir)), embedded_(std::move(embedded)) {}

Pack* CodeStore::pack(bool create) {
  if (!pack_ && (create || !looked_for_pack_)) pack_ = Pack::open(dir_, source_, create);
  looked_for_pack_ = true;
  return pack_.get();
}

std::vector<Code> CodeStore::known(uint64_t kernel, const Resolver& resolver) {
  std::lock_guard lock(mu_);
  struct Candidate { Code code; uint32_t rank; };
  std::vector<Candidate> best;
  auto look = [&](const std::shared_ptr<Image>& image) {
    for (uint32_t v = 0; v < image->variants(); v++) {
      const VariantEntry& e = image->variant(v);
      if (image->kernel_content(e.kernel) != kernel || !runnable(e)) continue;
      Candidate c{{{}, e.cost, image}, rank(e)};
      if (!image->load(v, &c.code.variant)) continue;
      const auto rival = std::find_if(best.begin(), best.end(), [&](const Candidate& b) { return same_purpose(b.code.variant.spec, c.code.variant.spec); });
      if (rival != best.end() && rival->rank >= c.rank) continue;
      if (!bound(*image, resolver)) return;
      if (rival != best.end()) *rival = std::move(c);
      else best.push_back(std::move(c));
    }
  };
  for (const auto& image : embedded_) look(image);
  if (Pack* p = pack(false)) for (uint64_t key : p->keys(kernel)) if (auto image = p->find(key)) look(image);
  std::stable_sort(best.begin(), best.end(), [](const Candidate& a, const Candidate& b) { return a.code.cost < b.code.cost; });
  std::vector<Code> r;
  for (Candidate& c : best) r.push_back(std::move(c.code));
  return r;
}

std::unique_ptr<Code> CodeStore::find(uint64_t kernel, uint64_t spec_key, const Resolver& resolver) {
  std::lock_guard lock(mu_);
  Pack* p = pack(false);
  const auto image = p ? p->find(image_key(kernel, spec_key)) : nullptr;
  if (!image || image->variants() == 0 || !runnable(image->variant(0)) || image->variant(0).key != spec_key) return nullptr;
  auto c = std::make_unique<Code>(Code{{}, image->variant(0).cost, image});
  return image->load(0, &c->variant) && bound(*image, resolver) ? std::move(c) : nullptr;
}

Expected<Code> CodeStore::add(const std::string& bytes, const Resolver& resolver) {
  std::lock_guard lock(mu_);
  auto image = Image::attach(bytes.data(), bytes.size());
  if (!image.ok()) return image.error();
  if ((*image)->variants() == 0) return Error{GW_ERROR_INVALID_IMAGE, "code image without code"};
  const VariantEntry e = (*image)->variant(0);
  const uint64_t kernel = (*image)->kernel_content(e.kernel), key = image_key(kernel, e.key);
  if (Pack* p = pack(true); p && p->store(key, bytes, kernel)) {
    if (auto stored = p->find(key)) image = stored;  // the mapped copy is shared with other processes: drop the private one
  }
  Code c{{}, e.cost, *image};
  if (!runnable(e)) return Error{GW_ERROR_NOT_SUPPORTED, "code for another CPU"};
  if (!(*image)->load(0, &c.variant)) return Error{GW_ERROR_INVALID_IMAGE, "damaged code image"};
  if (!bound(**image, resolver)) return Error{GW_ERROR_NOT_FOUND, std::string(error_detail())};
  return c;
}

Profile* CodeStore::profile() {
  std::lock_guard lock(mu_);
  if (!looked_for_profile_) profile_ = Profile::open(dir_, source_, true);
  looked_for_profile_ = true;
  return profile_.get();
}

}  // namespace gw::aot
