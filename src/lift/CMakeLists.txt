# Module analysis.
gw_module(lift SOURCES
    accumulate.cpp canary.cpp common.cpp effects.cpp evaluate.cpp expression.cpp lift.cpp match.cpp match_atomic.cpp match_dft.cpp match_gemm.cpp match_nbody.cpp match_scan.cpp match_transpose.cpp match_window.cpp
    pass.cpp polynomial.cpp prepare.cpp program.cpp program_avx512.cpp program_baseline.cpp
    real.cpp reroll.cpp scalar.cpp simplify.cpp sort_action.cpp sort_step.cpp trip_count.cpp
    kernels/convolve_avx512.cpp kernels/convolve_baseline.cpp kernels/nbody_avx512.cpp kernels/nbody_baseline.cpp kernels/product_avx512.cpp kernels/product_baseline.cpp
  DEPS gw_plancore gw_analysis gw_dense gw_prim gw_base LLVM)
gw_isa_sources(gw_lift avx512base program_avx512.cpp kernels/convolve_avx512.cpp kernels/nbody_avx512.cpp kernels/product_avx512.cpp)
gw_test(lift MODULE analysis SOURCES tests/contract_test.cpp tests/canary_test.cpp tests/expression_test.cpp LIBS gw_lift)
gw_test(corpus MODULE analysis SOURCES tests/corpus_test.cpp tests/corpus.cpp LIBS gw_lift)
gw_test(mutation MODULE analysis SOURCES tests/mutation_test.cpp tests/mutate.cpp tests/corpus.cpp LIBS gw_lift)
gw_test(lift_pass MODULE analysis SOURCES tests/pass_test.cpp tests/sort_test.cpp LIBS gw_api gw_planner)
gw_test(lift_speed MODULE analysis SOURCES tests/speed_test.cpp tests/corpus.cpp LIBS gw_lift ${CMAKE_DL_LIBS})
if(GW_BUILD_TESTS)
  foreach(test test_corpus test_mutation test_lift_pass test_lift_speed)
    target_compile_definitions(${test} PRIVATE LIFT_CORPUS="${CMAKE_CURRENT_SOURCE_DIR}/tests/corpus")
  endforeach()
endif()
