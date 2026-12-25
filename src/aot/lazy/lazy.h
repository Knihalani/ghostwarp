// lazy.h - a shared library that is loaded when it is needed for the first time, in practice LLVM. See gen_lazy.py.
#pragma once
#include <string>

namespace gw::aot {

// Loads the library and makes its variables usable. Call it at every entrance to code that uses the library, before that code runs: a stub function would load it
// too, but inline functions of the library may read one of its variables before they call anything. Thread-safe; one load of a flag once it has succeeded.
// false, with the reason, if the library cannot be loaded: the caller then has no compiler and says so. Always true in programs linked the ordinary way.
bool require_library(std::string* why = nullptr);
bool library_loaded();

}  // namespace gw::aot
