# Module dense. Kernels for one ISA go into their own files: gw_isa_sources(gw_dense avx512 gemm_avx512.cpp), see src/base/cpu.h.
gw_module(dense SOURCES dense.cpp nnops.cpp DEPS gw_runtime gw_base)
gw_test(dense SOURCES tests/contract_test.cpp LIBS gw_dense)
