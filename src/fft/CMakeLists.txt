# Module fft. Machine code is generated at plan time (asm.h, dag.cpp, codelet.cpp), so no file here needs special ISA flags.
gw_module(fft SOURCES capi.cpp dag.cpp codelet.cpp kernels.cpp line.cpp plan.cpp tune.cpp DEPS gw_runtime gw_base)

# libcufft.so.11: sees the engine only through the public C API.
add_library(gw_cufft SHARED cufft.cpp)
target_link_libraries(gw_cufft PRIVATE gw_flags ghostwarp)
set_target_properties(gw_cufft PROPERTIES OUTPUT_NAME cufft SOVERSION 11 VERSION 11.0)

gw_test(fft SOURCES tests/fft_test.cpp LIBS gw_fft TIMEOUT 400)
gw_test(fft_kernels MODULE fft SOURCES tests/kernel_test.cpp LIBS gw_fft TIMEOUT 400)
gw_test(cufft MODULE fft SOURCES tests/cufft_test.cpp LIBS gw_cufft ghostwarp)
gw_test(fft_asm MODULE fft SOURCES tests/asm_test.cpp LIBS gw_fft gw_llvm)

# Prints new lines for wisdom.inc; see the comment in the file.
add_executable(fft_tune_wisdom EXCLUDE_FROM_ALL tests/tune_wisdom.cpp)
target_link_libraries(fft_tune_wisdom PRIVATE gw_flags gw_fft)
