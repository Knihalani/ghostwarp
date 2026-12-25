// The compiler's side of service.h.
#include <llvm/Bitcode/BitcodeReader.h>
#include <llvm/IR/LLVMContext.h>
#include <llvm/IR/Module.h>

#include "aot/service/service.h"

namespace gw::aot {
namespace {

Expected<std::string> build_request(Reader& r, std::vector<std::string>* notes) {
  BuildOptions o;
  if (!decode(r, &o)) return Error{GW_ERROR_INVALID_VALUE, "damaged request"};
  std::vector<std::string_view> texts(r.count(4));
  for (auto& t : texts) t = r.text();
  if (!r.done()) return Error{GW_ERROR_INVALID_VALUE, "damaged request"};
  auto p = canonical_from_ptx(texts, o.contract);
  if (!p.ok()) return p.error();
  return build_image(*p, o, notes);
}
Expected<std::string> variant_request(Reader& r) {
  CanonicalKernel k;
  jit::CompileSpec spec;
  uint32_t backend = 0;
  if (decode(r, &k)) r.get(backend);
  if (!r.ok() || !decode(r, &spec) || !r.done()) return Error{GW_ERROR_INVALID_VALUE, "damaged request"};
  return variant_image(k, jit::BackendId(backend), spec);
}

}  // namespace

int serve_requests(int socket) {
  uint32_t kind = 0;
  std::string payload;
  while (receive_frame(socket, &kind, &payload)) {
    Reader r(payload);
    std::vector<std::string> notes;
    auto image = kind == kBuildRequest ? build_request(r, &notes) : kind == kVariantRequest ? variant_request(r) : Expected<std::string>(Error{GW_ERROR_NOT_SUPPORTED, "unknown request"});
    Writer w;
    if (image.ok()) {
      w.put(uint32_t(notes.size()));
      for (const std::string& n : notes) w.text(n);
      w.text(*image);
    } else {
      w.put(int32_t(image.error().code));
      w.text(image.error().detail);
    }
    if (!send_frame(socket, image.ok() ? kImageReply : kErrorReply, w.take())) break;
  }
  return 0;
}

}  // namespace gw::aot
