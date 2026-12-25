#include <algorithm>
#include <cstring>

#include "base/status.h"

namespace {
struct Text { gwResult code; const char *name, *text; };
#define GW_E(c, t) {c, #c, t}
constexpr Text kTexts[] = {
  GW_E(GW_OK, "no error"), GW_E(GW_ERROR_INVALID_VALUE, "invalid argument"), GW_E(GW_ERROR_OUT_OF_MEMORY, "out of memory"), GW_E(GW_ERROR_NOT_INITIALIZED, "not usable in this process (forked after first use?)"),
  GW_E(GW_ERROR_INVALID_CONFIGURATION, "invalid grid, block or shared memory size"), GW_E(GW_ERROR_INVALID_DEVICE_FUNCTION, "unknown host stub"), GW_E(GW_ERROR_INVALID_DEVICE, "invalid device ordinal"),
  GW_E(GW_ERROR_INVALID_IMAGE, "not a recognised kernel image"), GW_E(GW_ERROR_INVALID_PTX, "invalid PTX"), GW_E(GW_ERROR_FILE_NOT_FOUND, "file not found"), GW_E(GW_ERROR_INVALID_HANDLE, "invalid handle"),
  GW_E(GW_ERROR_NOT_FOUND, "no such kernel or variable"), GW_E(GW_ERROR_NOT_READY, "not ready"), GW_E(GW_ERROR_ILLEGAL_ADDRESS, "a kernel accessed an illegal address"), GW_E(GW_ERROR_ASSERT, "device-side assert triggered"),
  GW_E(GW_ERROR_LAUNCH_FAILURE, "kernel trapped or deadlocked"), GW_E(GW_ERROR_NOT_PERMITTED, "called from code that ghostwarp is running"),
  GW_E(GW_ERROR_NOT_SUPPORTED, "not supported"), GW_E(GW_ERROR_UNKNOWN, "unknown error"), GW_E(GW_ERROR_NOT_IMPLEMENTED, "not implemented"),
  GW_E(GW_ERROR_COMPILE, "compilation failed"), GW_E(GW_ERROR_CONTRACT, "the active accuracy contract does not permit this")};
const Text& find(gwResult r) { for (const Text& t : kTexts) if (t.code == r) return t; static constexpr Text u{GW_ERROR_UNKNOWN, "unrecognised error code", "unrecognised error code"}; return u; }
}  // namespace

extern "C" {
const char* gwErrorName(gwResult r) { return find(r).name; }
const char* gwErrorString(gwResult r) { return find(r).text; }
size_t gwGetLastErrorDetail(char* buf, size_t n) {
  const std::string_view d = gw::error_detail();
  if (buf && n) { const size_t k = std::min(n - 1, d.size()); std::memcpy(buf, d.data(), k); buf[k] = 0; }
  return d.size();
}
}
