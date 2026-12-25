// Stub of libnvrtc: will spawn gwcc.
#include "cuda/registry.h"

extern "C" GW_API int nvrtcVersion(int* major, int* minor) { *major = 12; *minor = 1; return 0; }
