# Module jit. gw_canonical is a separate library because the back ends link it and jit links the back ends.
gw_module(canonical SOURCES canonical.cpp canon/structure.cpp canon/held_fp.cpp canon/addresses.cpp canon/slots.cpp canon/facts.cpp canon/verify.cpp canon/expand.cpp canon/scattered.cpp
  DEPS gw_mathlib gw_base LLVM)
gw_module(jit SOURCES spec.cpp engine/background.cpp engine/build.cpp engine/compiler.cpp engine/contain.cpp engine/disk_cache.cpp engine/engine.cpp engine/fatbin.cpp
    engine/frontend.cpp engine/interp_backend.cpp engine/kernel.cpp engine/kernel_data.cpp engine/program.cpp engine/tuner.cpp
  DEPS gw_canonical gw_ptx gw_interp gw_analysis gw_vec gw_reform gw_tier0 gw_mathlib gw_runtime gw_base LLVM)
gw_test(jit SOURCES tests/contract_test.cpp LIBS gw_jit)
gw_test(jit_engine MODULE jit SOURCES tests/engine_test.cpp tests/tuner_test.cpp tests/container_test.cpp tests/fakes.cpp LIBS gw_jit)
gw_test(jit_canonical MODULE jit SOURCES tests/canonical_test.cpp tests/expand_test.cpp LIBS gw_canonical)
gw_test(jit_corpus MODULE jit SOURCES tests/corpus_test.cpp ../ptx/tests/ir_machine.cpp LIBS gw_jit gw_oracle TIMEOUT 300)
if(GW_BUILD_TESTS)
  target_compile_definitions(test_jit_corpus PRIVATE GW_PTX_CORPUS="${PROJECT_SOURCE_DIR}/src/ptx/tests/corpus")
endif()

# Latency of the engine itself: jit_bench, by hand, under tools/cpu-lock exclusive.
if(GW_BUILD_BENCH AND GW_BUILD_TESTS)
  add_executable(jit_bench EXCLUDE_FROM_ALL tests/bench.cpp tests/fakes.cpp)
  target_link_libraries(jit_bench PRIVATE gw_flags gw_jit gw_test_support)
endif()
