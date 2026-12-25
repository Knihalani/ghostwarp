// fatbin.h - PTX out of NVIDIA's fat binary container. Private to module jit.
#pragma once
#include <string>
#include <string_view>
#include <vector>

#include "base/status.h"

namespace gw::jit {

bool is_fatbin(std::string_view image);
// The PTX for the newest architecture in it, unpacked. GW_ERROR_INVALID_IMAGE if the container is damaged or has machine code for real GPUs only.
Expected<std::vector<std::string>> ptx_in_fatbin(std::string_view image);

// LZ4 block format. False if the input is malformed or does not give exactly out->size() bytes.
bool lz4_decompress(std::string_view in, std::string* out);

}  // namespace gw::jit
