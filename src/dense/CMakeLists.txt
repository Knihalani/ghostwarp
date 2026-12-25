# Module dense. Kernels for one instruction set have their own files, see src/base/cpu.h.
gw_module(dense
  SOURCES gemm.cpp check.cpp operand.cpp output.cpp
          gemm_chain.cpp chain_generic.cpp chain_avx2.cpp chain_avx512.cpp
          gemm_bf16.cpp bf16_generic.cpp bf16_avx512.cpp bf16_amx.cpp
          gemm_digits.cpp digits_amx.cpp
          gemm_int.cpp int_generic.cpp int_avx512.cpp int_amx.cpp
          layers.cpp nnops.cpp
  DEPS gw_asmkern gw_runtime gw_base)
gw_isa_sources(gw_dense avx2 chain_avx2.cpp)
gw_isa_sources(gw_dense avx512base chain_avx512.cpp bf16_avx512.cpp int_avx512.cpp)
gw_isa_sources(gw_dense amx bf16_amx.cpp digits_amx.cpp int_amx.cpp)

gw_test(dense SOURCES tests/contract_test.cpp tests/gemm_exact_test.cpp tests/gemm_relaxed_test.cpp LIBS gw_dense)
