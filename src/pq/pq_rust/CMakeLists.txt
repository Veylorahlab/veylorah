# Copyright (c) 2026, The Veylorah Project
#
# Builds the PQ payment verifier (Rust, static library) with cargo. Always a locked,
# optimised build: the verifier is far too slow unoptimised, and the lock file pins the
# proof library to the exact release the frames were made with.
#
# In the node tree it is built for the Rust target src/fcmp_pp/fcmp_pp_rust works out
# (VEYLORAH_RUST_TARGET), so cross builds follow the node. On its own (tests/pq) it is
# built for the host.

find_program(CARGO cargo REQUIRED)

set(PQ_RUST_LIB "${CMAKE_CURRENT_BINARY_DIR}/libveylorah_pq.a")
set(PQ_RUST_LIB "${PQ_RUST_LIB}" PARENT_SCOPE)
if(VEYLORAH_RUST_TARGET)
  set(PQ_RUST_TARGET_ARGS --target ${VEYLORAH_RUST_TARGET})
  set(PQ_RUST_RAW_LIB "${CMAKE_CURRENT_BINARY_DIR}/${VEYLORAH_RUST_TARGET}/release/libveylorah_pq.a")
else()
  set(PQ_RUST_TARGET_ARGS "")
  set(PQ_RUST_RAW_LIB "${CMAKE_CURRENT_BINARY_DIR}/release/libveylorah_pq.a")
endif()

# The functions declared in veylorah_pq.h. Keep the two in step.
set(PQ_RUST_EXPORTS
  vey_pq_frame_len
  vey_pq_parse_public
  vey_pq_verify
  vey_pq_tree_parent
  vey_pq_note_leaf
  vey_pq_selftest)

# A Rust static library carries its own copy of the Rust standard library. The node
# already links one such library (fcmp_pp_rust), and two of them in one binary collide on
# every standard-library symbol. So the cargo output is not used as it is: it is linked
# into a single relocatable object in which every symbol except the C interface is made
# local, and that object is what goes into libveylorah_pq.a. The verifier keeps its own
# private runtime, built with unwinding, whatever the other library was built with.
#
#   ELF (Linux, BSD, Android) and MinGW: ld -r, then objcopy keeps only the C interface
#     global. On 32-bit Windows C symbols carry a leading underscore. objcopy also drops
#     the LLVM bitcode sections Rust leaves in its objects: a normal link ignores them
#     where they are, but after ld -r on Windows they would be linked into the image.
#   Apple: ld -r with an exported-symbols list, run through the C compiler driver so that
#     it gets the platform and SDK arguments ld insists on. Symbols not on the list become
#     private externs, which ld -r turns into local symbols.
#
# Anywhere else the cargo output is used directly, which works only as long as it is the
# only Rust static library in the binary.
# Windows is not supported yet. With the packing below a MinGW build links, but every
# executable that contains the verifier stops with an access violation as it starts: a
# relocatable link does not keep what a PE image needs from the Rust runtime's objects in
# working order. The likely answer is to ship the verifier as a DLL there, or to build
# both Rust crates into one static library. Until then a Windows build stops here instead
# of producing programs that cannot run. The option is for whoever continues that work.
option(VEYLORAH_PQ_WINDOWS_EXPERIMENTAL "Build the PQ verifier for Windows although the result does not run" OFF)
if(WIN32 AND NOT VEYLORAH_PQ_WINDOWS_EXPERIMENTAL)
  message(FATAL_ERROR "This branch does not build for Windows yet: the post-quantum payment verifier cannot share a Windows executable with the FCMP++ Rust library. See docs/testnet-unified.md, \"Known limits\".")
endif()

set(PQ_RUST_OBJECT "${CMAKE_CURRENT_BINARY_DIR}/veylorah_pq.o")
set(PQ_RUST_PACKAGE "")
if(APPLE AND CMAKE_AR)
  set(PQ_RUST_EXPORT_LIST "${CMAKE_CURRENT_BINARY_DIR}/veylorah_pq.exports")
  set(PQ_RUST_EXPORT_TEXT "")
  foreach(symbol IN LISTS PQ_RUST_EXPORTS)
    string(APPEND PQ_RUST_EXPORT_TEXT "_${symbol}\n")
  endforeach()
  file(WRITE "${PQ_RUST_EXPORT_LIST}" "${PQ_RUST_EXPORT_TEXT}")
  if(VEYLORAH_RUST_TARGET MATCHES "^aarch64")
    set(PQ_RUST_APPLE_ARCH arm64)
  else()
    set(PQ_RUST_APPLE_ARCH x86_64)
  endif()
  set(PQ_RUST_PACKAGE
    COMMAND ${CMAKE_C_COMPILER} -r -nostdlib -arch ${PQ_RUST_APPLE_ARCH} -Wl,-force_load,${PQ_RUST_RAW_LIB}
      -Wl,-exported_symbols_list,${PQ_RUST_EXPORT_LIST} -o ${PQ_RUST_OBJECT}
    COMMAND ${CMAKE_COMMAND} -E rm -f ${PQ_RUST_LIB}
    COMMAND ${CMAKE_AR} rcs ${PQ_RUST_LIB} ${PQ_RUST_OBJECT})
elseif(CMAKE_OBJCOPY AND CMAKE_AR AND (MINGW OR CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android|FreeBSD|OpenBSD|DragonFly)$"))
  if(MINGW AND NOT VEYLORAH_RUST_TARGET MATCHES "^(x86_64|aarch64)")
    set(PQ_RUST_SYMBOL_PREFIX "_")
  else()
    set(PQ_RUST_SYMBOL_PREFIX "")
  endif()
  set(PQ_RUST_UNDEFINED "")
  set(PQ_RUST_KEEP "")
  foreach(symbol IN LISTS PQ_RUST_EXPORTS)
    list(APPEND PQ_RUST_UNDEFINED -Wl,-u,${PQ_RUST_SYMBOL_PREFIX}${symbol})
    list(APPEND PQ_RUST_KEEP --keep-global-symbol=${PQ_RUST_SYMBOL_PREFIX}${symbol})
  endforeach()
  # The relocatable link is run through the C compiler driver, not ld directly: in a
  # cross build the driver is the one tool that is certain to be the target's.
  if(MINGW)
    set(PQ_RUST_LD_FLAGS -r -nostdlib)
  else()
    set(PQ_RUST_LD_FLAGS -r -nostdlib -Wl,--force-group-allocation)
  endif()
  if(CMAKE_C_COMPILER_TARGET AND CMAKE_C_COMPILER_ID MATCHES "Clang")
    list(APPEND PQ_RUST_LD_FLAGS --target=${CMAKE_C_COMPILER_TARGET})
  endif()
  set(PQ_RUST_PACKAGE
    COMMAND ${CMAKE_C_COMPILER} ${PQ_RUST_LD_FLAGS} ${PQ_RUST_UNDEFINED} ${PQ_RUST_RAW_LIB} -o ${PQ_RUST_OBJECT}
    COMMAND ${CMAKE_OBJCOPY} ${PQ_RUST_KEEP} --remove-section=.llvmbc --remove-section=.llvmcmd ${PQ_RUST_OBJECT}
    COMMAND ${CMAKE_COMMAND} -E rm -f ${PQ_RUST_LIB}
    COMMAND ${CMAKE_AR} rcs ${PQ_RUST_LIB} ${PQ_RUST_OBJECT})
else()
  message(WARNING "PQ verifier: symbols are not made local on this platform; it cannot share a binary with another Rust static library")
  set(PQ_RUST_PACKAGE
    COMMAND ${CMAKE_COMMAND} -E copy ${PQ_RUST_RAW_LIB} ${PQ_RUST_LIB})
endif()

file(GLOB PQ_RUST_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.rs")

add_custom_command(
  OUTPUT ${PQ_RUST_LIB}
  COMMAND ${CMAKE_COMMAND} -E env CARGO_TARGET_DIR=${CMAKE_CURRENT_BINARY_DIR} ${CARGO} build --locked --release ${PQ_RUST_TARGET_ARGS}
  ${PQ_RUST_PACKAGE}
  WORKING_DIRECTORY ${CMAKE_CURRENT_SOURCE_DIR}
  DEPENDS ${PQ_RUST_SOURCES} Cargo.toml Cargo.lock CMakeLists.txt
  COMMENT "Building the PQ payment verifier (cargo, release)"
  VERBATIM)

add_custom_target(pq_rust DEPENDS ${PQ_RUST_LIB})
