# Module mathprim. Kernels for one ISA go into their own files: gw_isa_sources(gw_prim avx512 ...), see src/base/cpu.h.
gw_module(prim SOURCES prim.cpp DEPS gw_runtime gw_base)
gw_test(prim MODULE mathprim SOURCES tests/contract_test.cpp LIBS gw_prim)
