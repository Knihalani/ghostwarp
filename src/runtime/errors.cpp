// Names and texts of error codes, and the detail of the last error of a thread. Part of the C API; here because the runtime puts the texts into its own messages.
#include <algorithm>
#include <cstring>
#include <string_view>

#include "base/status.h"
#include "ghostwarp/ghostwarp.h"

namespace {

struct Text { gwResult code; const char *name, *text; };
#define GW_TEXT(code, text) {code, #code, text}
constexpr Text kTexts[] = {
    GW_TEXT(GW_OK, "no error"),
    GW_TEXT(GW_ERROR_INVALID_VALUE, "invalid argument"),
    GW_TEXT(GW_ERROR_OUT_OF_MEMORY, "out of memory"),
    GW_TEXT(GW_ERROR_NOT_INITIALIZED, "not usable in this process (forked after first use?)"),
    GW_TEXT(GW_ERROR_INVALID_CONFIGURATION, "invalid grid, block or shared memory size"),
    GW_TEXT(GW_ERROR_INVALID_DEVICE_FUNCTION, "unknown host stub"),
    GW_TEXT(GW_ERROR_INVALID_DEVICE, "invalid device ordinal"),
    GW_TEXT(GW_ERROR_INVALID_IMAGE, "not a recognised kernel image"),
    GW_TEXT(GW_ERROR_INVALID_PTX, "invalid PTX"),
    GW_TEXT(GW_ERROR_FILE_NOT_FOUND, "file not found"),
    GW_TEXT(GW_ERROR_INVALID_HANDLE, "invalid handle"),
    GW_TEXT(GW_ERROR_NOT_FOUND, "no such kernel or variable"),
    GW_TEXT(GW_ERROR_NOT_READY, "not ready"),
    GW_TEXT(GW_ERROR_ILLEGAL_ADDRESS, "a kernel accessed an illegal address"),
    GW_TEXT(GW_ERROR_ASSERT, "device-side assert triggered"),
    GW_TEXT(GW_ERROR_LAUNCH_FAILURE, "kernel trapped or deadlocked"),
    GW_TEXT(GW_ERROR_NOT_PERMITTED, "called from code that ghostwarp is running"),
    GW_TEXT(GW_ERROR_NOT_SUPPORTED, "not supported"),
    GW_TEXT(GW_ERROR_UNKNOWN, "unknown error"),
    GW_TEXT(GW_ERROR_NOT_IMPLEMENTED, "not implemented"),
    GW_TEXT(GW_ERROR_COMPILE, "compilation failed"),
    GW_TEXT(GW_ERROR_CONTRACT, "the active accuracy contract does not permit this"),
};
#undef GW_TEXT

const Text& find(gwResult r) {
  static constexpr Text unknown{GW_ERROR_UNKNOWN, "unrecognised error code", "unrecognised error code"};
  for (const Text& t : kTexts) if (t.code == r) return t;
  return unknown;
}

}  // namespace

extern "C" {

const char* gwErrorName(gwResult r) { return find(r).name; }
const char* gwErrorString(gwResult r) { return find(r).text; }
size_t gwGetLastErrorDetail(char* buf, size_t n) {
  const std::string_view detail = gw::error_detail();
  if (buf && n) {
    const size_t k = std::min(n - 1, detail.size());
    std::memcpy(buf, detail.data(), k);
    buf[k] = 0;
  }
  return detail.size();
}

}  // extern "C"
