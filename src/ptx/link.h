// link.h - joins the declarations of several texts into one program. Private to src/ptx.
#pragma once
#include <memory>
#include <string>
#include <vector>

#include "ptx/parser.h"

namespace gw::ptx {

// Throws LinkError.
struct LinkError : std::runtime_error {
  using std::runtime_error::runtime_error;
};
std::unique_ptr<Ast> link(std::vector<Unit> units);

// What an extern function without a definition stands for.
// PureVirtual: what vtables contain where there is nothing to call.
enum class Builtin : uint8_t { None, Vprintf, Malloc, Free, AssertFail, PureVirtual, Math };
Builtin builtin(std::string_view name);

}  // namespace gw::ptx
