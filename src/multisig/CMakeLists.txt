# Copyright (c) 2017-2024, The Monero Project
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

set(multisig_sources
  multisig.cpp
  multisig_account.cpp
  multisig_account_kex_impl.cpp
  multisig_clsag_context.cpp
  multisig_fcmp.cpp
  multisig_kex_msg.cpp
  multisig_tx_builder_ringct.cpp)

set(multisig_headers)

veylorah_find_all_headers(multisig_private_headers "${CMAKE_CURRENT_SOURCE_DIR}")

veylorah_private_headers(multisig
  ${multisig_private_headers})

veylorah_add_library(multisig
  ${multisig_sources}
  ${multisig_headers}
  ${multisig_private_headers})

target_link_libraries(multisig
  PUBLIC
    carrot_impl
    fcmp_pp
    ringct
    cryptonote_basic
    cryptonote_core
    common
    cncrypto
  PRIVATE
    ${EXTRA_LIBRARIES})

# multisig_fcmp.cpp calls the FCMP++ multisig functions exported by the Rust
# static library. fcmp_pp links that library privately, so in a shared-library
# build (the default for debug builds) libfcmp_pp.so keeps only the Rust symbols
# it uses itself and the multisig ones are dropped. Link the archive here too so
# libmultisig.so resolves them. Static builds (all release builds) are unchanged.
if(BUILD_SHARED_LIBS)
  if(WIN32)
    set(MULTISIG_EXTRA_RUST_LIBRARIES ws2_32 ntdll userenv)
  else()
    set(MULTISIG_EXTRA_RUST_LIBRARIES )
  endif()
  add_dependencies(multisig fcmp_pp_rust)
  target_link_libraries(multisig
    PRIVATE
      ${CMAKE_BINARY_DIR}/src/fcmp_pp/fcmp_pp_rust/libfcmp_pp_rust.a
      ${MULTISIG_EXTRA_RUST_LIBRARIES})
endif()
