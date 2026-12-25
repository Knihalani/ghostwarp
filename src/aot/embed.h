// embed.h - puts a code image into an executable. No LLVM.
#pragma once
#include <string>
#include <string_view>

namespace gw::aot {

// A relocatable x86-64 object that defines SYMBOL (hidden) at the start of `image`, in a read-only, page-aligned section of its own. In the finished program the
// image lies on pages that nobody writes, so Image::attach uses it where it is: no copy, and pages are shared between processes. The section also adds an
// entry to the section "gw_images" that lists the addresses of all images in the program: __start_gw_images .. __stop_gw_images.
std::string object_with_image(std::string_view symbol, std::string_view image);

}  // namespace gw::aot
