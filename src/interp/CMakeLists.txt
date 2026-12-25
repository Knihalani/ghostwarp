# Module ptx.
gw_module(interp SOURCES interp.cpp DEPS gw_ptx gw_mathlib gw_runtime gw_base)
gw_test(interp MODULE ptx SOURCES tests/contract_test.cpp LIBS gw_interp)
