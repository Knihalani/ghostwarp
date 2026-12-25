// object.h - object file in, callable code out: a linker for a JIT without LLVM's. Same contract as load_object() in jit/engine/compiler.h, which it can replace.
//
// What the caller's back end emits decides whether it works: see the input rules in link.h. An object that breaks them is refused with GW_ERROR_NOT_SUPPORTED, and
// the caller links it the old way.
#pragma once
#include <functional>
#include <memory>
#include <span>
#include <string>
#include <string_view>
#include <vector>

#include "aot/image.h"

namespace gw::aot {

struct LoadedObject {
  std::vector<void*> symbols;        // addresses in the order requested; null for names that the object does not define
  size_t code_bytes = 0;
  std::shared_ptr<Image> image;      // unmaps the code
};
// resolve: address of an external symbol, or null. The functions of base/abi.h need not be known to it. Takes no lock and starts no thread; if it crashes on a
// damaged object, nothing is left behind.
Expected<LoadedObject> load_object(std::string_view object, std::span<const std::string> symbols, const std::function<void*(std::string_view)>& resolve);

}  // namespace gw::aot
