# Module jit. gw_canonical is a separate library because the back ends link it and jit links the back ends.
gw_module(canonical SOURCES canonical.cpp DEPS gw_base LLVM)
gw_module(jit SOURCES spec.cpp engine.cpp tuner.cpp
  DEPS gw_canonical gw_ptx gw_interp gw_analysis gw_vec gw_reform gw_tier0 gw_mathlib gw_runtime gw_base LLVM)
gw_test(jit SOURCES tests/contract_test.cpp LIBS gw_jit)
