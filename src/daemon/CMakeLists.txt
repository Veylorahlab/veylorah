# Copyright (c) 2014-2024, The Monero Project
#
# All rights reserved.
#
# Redistribution and use in source and binary forms, with or without modification, are
# permitted provided that the following conditions are met:
#
# 1. Redistributions of source code must retain the above copyright notice, this list of
#    conditions and the following disclaimer.
#
# 2. Redistributions in binary form must reproduce the above copyright notice, this list
#    of conditions and the following disclaimer in the documentation and/or other
#    materials provided with the distribution.
#
# 3. Neither the name of the copyright holder nor the names of its contributors may be
#    used to endorse or promote products derived from this software without specific
#    prior written permission.
#
# THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY
# EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
# MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL
# THE COPYRIGHT HOLDER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
# SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO,
# PROCUREMENT OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
# INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT,
# STRICT LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF
# THE USE OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

set(daemon_sources
  command_parser_executor.cpp
  command_server.cpp
  daemon.cpp
  executor.cpp
  main.cpp
  rpc_command_executor.cpp
)

set(daemon_headers)

veylorah_find_all_headers(daemon_private_headers "${CMAKE_CURRENT_SOURCE_DIR}")

veylorah_private_headers(daemon
  ${daemon_private_headers})
veylorah_add_executable(daemon
  ${daemon_sources}
  ${daemon_headers}
  ${daemon_private_headers})
set(daemon_libraries
    rpc
    blockchain_db
    cryptonote_core
    cncrypto
    common
    p2p
    cryptonote_protocol
    daemonizer
    serialization
    daemon_rpc_server
    ${EPEE_READLINE}
    version
    ${Boost_FILESYSTEM_LIBRARY}
    ${Boost_PROGRAM_OPTIONS_LIBRARY}
    ${Boost_REGEX_LIBRARY}
    ${Boost_SYSTEM_LIBRARY}
    ${CMAKE_THREAD_LIBS_INIT}
    PkgConfig::libzmq
    ${GNU_READLINE_LIBRARY}
    ${EXTRA_LIBRARIES}
    $<TARGET_NAME_IF_EXISTS:blocks>)
target_link_libraries(daemon PRIVATE ${daemon_libraries})
set_property(TARGET daemon
  PROPERTY
    OUTPUT_NAME "veylorahd")
# The one Rust library of the tree also holds the wallet's half of post-quantum
# (experimental, testnet only) payments: keys, note encryption, the prover. The daemon
# calls none of it. On ELF targets the linker is told to drop what is not referenced, so
# that code is not in the daemon at all; tests/pq/daemon-has-no-prover.sh checks it.
if(CMAKE_SYSTEM_NAME MATCHES "^(Linux|Android|FreeBSD|OpenBSD|DragonFly)$")
  target_link_options(daemon PRIVATE -Wl,--gc-sections)
endif()
install(TARGETS daemon DESTINATION bin)

# Keep this target out of bin/ and out of release packages.
if(BUILD_TESTS)
  veylorah_add_executable(veylorah_regtest_daemon ${daemon_sources})
  target_compile_definitions(veylorah_regtest_daemon PRIVATE VEYLORAH_REGTEST_DRIVER=1)
  target_link_libraries(veylorah_regtest_daemon PRIVATE ${daemon_libraries})
  set_target_properties(veylorah_regtest_daemon PROPERTIES
    FOLDER "tests" RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/tests/regtest")
endif()
