// sample_image.h - images of the sample kernels for tests.
#pragma once
#include <string>
#include <string_view>

#include "aot/compile.h"
#include "aot/image.h"
#include "support/gw_test.h"
#include "support/samples.h"

namespace gwt {

inline std::string image_of(std::string_view ir, gw::KernelInfo info, gw::aot::BuildOptions options = {}) {
  auto k = gw::aot::canonical_from_ir(ir, info);
  if (!k.ok()) { ADD_FAILURE() << k.error().detail; return {}; }
  gw::aot::CanonicalProgram p;
  p.info.kernels = {info.name};
  p.source = 42;
  p.kernels.push_back(std::move(*k));
  std::vector<std::string> notes;
  auto image = gw::aot::build_image(p, options, &notes);
  if (!image.ok()) { ADD_FAILURE() << image.error().detail; return {}; }
  for (const std::string& n : notes) ADD_FAILURE() << n;
  return std::move(*image);
}

}  // namespace gwt
