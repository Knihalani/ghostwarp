// sanitizers.h - what the tests have to know about address and thread sanitizer.
#pragma once
#include <cstdint>

// An access to an address where nothing can be. Not instrumented: a sanitizer would look at the shadow of the address first, and fault there.
__attribute__((noinline, no_sanitize("address", "thread", "undefined"))) inline void write_to_wild_address(uintptr_t p) { *reinterpret_cast<volatile int*>(p) = 1; }
