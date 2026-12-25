#include "aot/object.h"

#include "aot/link.h"

namespace gw::aot {

Expected<LoadedObject> load_object(std::string_view object, std::span<const std::string> symbols, const std::function<void*(std::string_view)>& resolve) {
  LinkInput in;
  std::vector<uint32_t> offsets;
  in.objects.push_back(object);
  in.symbols = symbols;
  in.offsets = &offsets;
  Expected<std::string> bytes = link_image(in);
  if (!bytes.ok()) return bytes.error();
  Expected<std::shared_ptr<Image>> image = Image::attach(bytes->data(), bytes->size());
  if (!image.ok()) return image.error();
  const Resolver r{[](void* user, std::string_view name) { return (*static_cast<const std::function<void*(std::string_view)>*>(user))(name); },
                   const_cast<std::function<void*(std::string_view)>*>(&resolve)};
  if ((*image)->bind(resolve ? r : Resolver{}) != GW_OK) return Error{GW_ERROR_COMPILE, "link: " + std::string(error_detail())};
  LoadedObject o;
  for (uint32_t at : offsets) o.symbols.push_back(at ? const_cast<char*>(reinterpret_cast<const char*>(&(*image)->header())) + at : nullptr);
  o.code_bytes = (*image)->header().code_bytes;
  o.image = std::move(*image);
  return o;
}

}  // namespace gw::aot
