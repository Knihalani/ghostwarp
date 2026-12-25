// vprintf(format, arguments): the arguments lie in a buffer in private memory, each at its natural alignment, promoted as in C.
#include <cstdio>

#include "executor.h"
#include "planted_bugs.h"

namespace gwref {

int Launch::print_formatted(Block& b, Thread& t, const Instruction& in, uint64_t format_address, uint64_t args) {
  const std::string format = read_string(b, t, in, format_address);
  std::string out;
  uint64_t at = args;
  int converted = 0;
  auto next = [&](unsigned bytes) {
    at = (at + bytes - 1) / bytes * bytes;
    uint64_t v = 0;
    if (planted(Bug::PrintfAlign) && bytes == 8 && converted % 2) {
      for (unsigned k = 0; k < 2; ++k) std::memcpy(reinterpret_cast<uint8_t*>(&v) + 4 * k, memory(b, t, in, Space::Generic, at - 4 + 4 * k, 4, Access::Read), 4);
    } else {
      std::memcpy(&v, memory(b, t, in, Space::Generic, at, bytes, Access::Read), bytes);
    }
    at += bytes;
    ++converted;
    return v;
  };

  for (size_t i = 0; i < format.size();) {
    if (format[i] != '%') {
      out += format[i++];
      continue;
    }
    if (format.compare(i, 2, "%%") == 0) {
      out += '%';
      i += 2;
      continue;
    }
    size_t end = format.find_first_of("diouxXcsfFeEgGaAp", i + 1);
    if (end == std::string::npos) fault(b, t, in, "bad printf format '" + format + "'");
    std::string spec = "%";
    bool is_long = false;
    for (size_t k = i + 1; k < end; ++k) {
      char c = format[k];
      if (c == '*') spec += std::to_string(int32_t(next(4)));
      else if (c == 'l' || c == 'z' || c == 'j' || c == 't') is_long = true;
      else if (c != 'h' && c != 'L') spec += c;
    }
    char type = format[end], buffer[512];
    int n = 0;
    if (type == 's') {
      out += read_string(b, t, in, next(8));
    } else if (type == 'p') {
      n = std::snprintf(buffer, sizeof buffer, "%p", reinterpret_cast<void*>(next(8)));
    } else if (type == 'c') {
      n = std::snprintf(buffer, sizeof buffer, (spec + 'c').c_str(), int(next(4)));
    } else if (std::string("diouxX").find(type) != std::string::npos) {
      uint64_t v = next(is_long ? 8 : 4);
      if (!is_long && (type == 'd' || type == 'i')) v = uint64_t(sign_extend(v, 32));
      n = std::snprintf(buffer, sizeof buffer, (spec + "ll" + type).c_str(), (long long)v);
    } else {
      n = std::snprintf(buffer, sizeof buffer, (spec + type).c_str(), bit_cast_partial<double>(next(8)));
    }
    out.append(buffer, size_t(std::max(0, std::min(n, int(sizeof buffer) - 1))));
    i = end + 1;
  }
  if (machine_.print) machine_.print(out);
  else std::fwrite(out.data(), 1, out.size(), stdout);
  return converted;
}

}  // namespace gwref
