// engine_code.h - private to src/runtime.
#pragma once
#include <immintrin.h>

#include "runtime/fastpath_internal.h"
#include "runtime/thread_state.h"

namespace gw::rt {

// Around code of the program that the engine calls: native operations and host functions. api_permitted() is false inside, launches are refused, and the
// floating-point environment is the default one.
class EngineCode {
 public:
  EngineCode() : mxcsr_(_mm_getcsr()) {
    t_thread.engine_code++;
    _mm_setcsr(0x1F80);
  }
  ~EngineCode() {
    _mm_setcsr(mxcsr_);
    t_thread.engine_code--;
  }

 private:
  uint32_t mxcsr_;
  const FastPathPause pause_;
};

}  // namespace gw::rt
