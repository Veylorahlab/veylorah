# Copyright (c) 2026, The Veylorah Project
#
# The PQ payment verifier (Rust).
#
# In the node tree it is not built here: it is part of the one Rust static library of the
# tree, src/veylorah_rust, which src/fcmp_pp/fcmp_pp_rust/CMakeLists.txt builds together
# with the FCMP++ code. A program can hold only one Rust static library on every platform
# (each carries the Rust standard library), so the two crates are joined in Rust instead
# of being packed apart by the linker.
#
# On its own (tests/pq) this crate is built for the host as a static library. Always a
# locked, optimised build: the verifier is far too slow unoptimised, and the lock file
# pins the proof library to the exact release the frames were made with.

if(TARGET fcmp_pp_rust AND VEYLORAH_RUST_LIB)
  set(PQ_RUST_LIB "${VEYLORAH_RUST_LIB}" PARENT_SCOPE)
  add_custom_target(pq_rust DEPENDS fcmp_pp_rust)
  return()
endif()

find_program(CARGO cargo REQUIRED)

set(PQ_RUST_LIB "${CMAKE_CURRENT_BINARY_DIR}/libveylorah_pq.a")
set(PQ_RUST_LIB "${PQ_RUST_LIB}" PARENT_SCOPE)
set(PQ_RUST_RAW_LIB "${CMAKE_CURRENT_BINARY_DIR}/release/libveylorah_pq.a")

file(GLOB PQ_RUST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.rs")

add_custom_command(
  OUTPUT ${PQ_RUST_LIB}
  COMMAND ${CMAKE_COMMAND} -E env CARGO_TARGET_DIR=${CMAKE_CURRENT_BINARY_DIR} ${CARGO} build --locked --release
  COMMAND ${CMAKE_COMMAND} -E copy ${PQ_RUST_RAW_LIB} ${PQ_RUST_LIB}
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  DEPENDS ${PQ_RUST_SOURCES} Cargo.toml Cargo.lock CMakeLists.txt
  COMMENT "Building the PQ payment verifier (cargo, release)"
  VERBATIM)

add_custom_target(pq_rust DEPENDS ${PQ_RUST_LIB})
