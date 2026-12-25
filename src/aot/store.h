// store.h - all machine code that a program can use without compiling: embedded by gwcc, left by earlier runs, or just made. No LLVM. This is what the engine
// talks to; image.h, cache.h and profile.h are the parts.
//
//   load     CodeStore store(source hash, images found in the fat binary);
//   plan     for (const Code& c : store.known(kernel, resolver)) publish(c.variant);      microseconds, no compiler
//   compile  bytes = variant_image(...) or CompilerProcess::variant(...);                 seconds later, elsewhere
//            code = store.add(bytes, resolver);                                           usable now, and known() in the next run
//   launch   store.note(...)                                                              one launch in 2^n
//   exit     nothing: everything that has to last is in mapped files already
#pragma once
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "aot/cache.h"
#include "aot/image.h"
#include "aot/profile.h"

namespace gw::aot {

struct Code {
  jit::Variant variant;              // entries point into the image; `id` is the caller's business
  float cost = 1;                    // expected ns per thread, for variants that were never measured
  std::shared_ptr<Image> image;      // keep it as long as the code may run
};

class CodeStore {
 public:
  // source: identifies the program's kernels, e.g. ptx::Source::hash() or ImageHeader::source. dir: cache_directory(), or "" for no files.
  CodeStore(uint64_t source, std::vector<std::shared_ptr<Image>> embedded, std::string dir);

  // Variants of a kernel that this CPU can run, best first: for each combination of shape and guards only the one for the highest instruction set. Embedded code
  // comes before cached code of equal rank. resolver supplies the addresses of module variables; an image whose symbols it does not know is left out.
  std::vector<Code> known(uint64_t kernel, const Resolver& resolver);
  // Exactly this spec, from the cache.
  std::unique_ptr<Code> find(uint64_t kernel, uint64_t spec_key, const Resolver& resolver);
  // Takes the bytes of an image with one variant and makes them callable. Stores them for later runs if there is a directory.
  Expected<Code> add(const std::string& image, const Resolver& resolver);

  Profile* profile();                // null without a directory. Created on first use

 private:
  Pack* pack(bool create);
  const uint64_t source_;
  const std::string dir_;
  const std::vector<std::shared_ptr<Image>> embedded_;
  std::mutex mu_;
  std::shared_ptr<Pack> pack_;
  bool looked_for_pack_ = false, looked_for_profile_ = false;
  std::unique_ptr<Profile> profile_;
};

}  // namespace gw::aot
