// status.h - how errors travel inside the engine. FROZEN CONTRACT.
//
// Rules:
//   - No C++ exception crosses a module boundary, and none is thrown on a worker thread. A module may use exceptions
//     internally if it catches them itself.
//   - Fallible functions return gwResult or Expected<T>. A gwResult other than GW_OK that is handed to the API layer should be
//     accompanied by set_error_detail() on the same thread.
//   - "This kernel is outside what I can do" is GW_ERROR_NOT_SUPPORTED with a reason, never an abort. The caller falls back.
//   - GW_CHECK_INTERNAL is for violated invariants of our own code only. It prints and aborts.
#pragma once
#include <optional>
#include <string>
#include <string_view>
#include <utility>

#include "ghostwarp/ghostwarp.h"

namespace gw {

struct Error {
  gwResult code = GW_ERROR_UNKNOWN;
  std::string detail;  // one line, no trailing newline; names the construct and, for PTX, "line N: ..."
};

template <class T> class [[nodiscard]] Expected {
 public:
  Expected(T v) : value_(std::move(v)) {}
  Expected(Error e) : error_(std::move(e)) {}
  explicit operator bool() const { return value_.has_value(); }
  bool ok() const { return value_.has_value(); }
  T& operator*() { return *value_; }
  const T& operator*() const { return *value_; }
  T* operator->() { return &*value_; }
  const T* operator->() const { return &*value_; }
  const Error& error() const { return error_; }
  gwResult code() const { return ok() ? GW_OK : error_.code; }

 private:
  std::optional<T> value_;
  Error error_;
};

inline Error not_implemented(std::string_view what) { return {GW_ERROR_NOT_IMPLEMENTED, std::string(what) + " is not implemented"}; }
inline Error unsupported(std::string_view why) { return {GW_ERROR_NOT_SUPPORTED, std::string(why)}; }

// Thread-local text behind gwGetLastErrorDetail. set_error stores e.detail and returns e.code.
void set_error_detail(std::string_view text);
gwResult set_error(const Error& e);
std::string_view error_detail();

[[noreturn]] void internal_error(const char* file, int line, const char* what);
#define GW_CHECK_INTERNAL(cond) ((cond) ? (void)0 : ::gw::internal_error(__FILE__, __LINE__, #cond))

// printf-style diagnostics on stderr, prefix "ghostwarp: ". Level 1 = warnings, 2 = decisions, 3 = everything. See GW_LOG.
bool log_enabled(int level);
void log(int level, const char* fmt, ...) __attribute__((format(printf, 2, 3)));

}  // namespace gw
