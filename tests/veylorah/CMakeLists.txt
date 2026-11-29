# Copyright (c) 2026, The Veylorah Project
# Unit tests for Veylorah-specific code. Build: make veylorah_tests; run: tests/veylorah/veylorah_tests
veylorah_add_minimal_executable(veylorah_tests fcmp_multisig.cpp)
target_link_libraries(veylorah_tests
  PRIVATE
    wallet
    multisig
    carrot_impl
    fcmp_pp
    cryptonote_core
    ${Boost_FILESYSTEM_LIBRARY}
    ${Boost_THREAD_LIBRARY}
    ${GTEST_LIBRARIES}
    ${CMAKE_THREAD_LIBS_INIT}
    ${EXTRA_LIBRARIES})
add_test(NAME veylorah_tests COMMAND veylorah_tests)
