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

set(unit_tests_sources
  account.cpp
  apply_permutation.cpp
  address_from_url.cpp
  base58.cpp
  blockchain_db.cpp
  block_queue.cpp
  block_reward.cpp
  bulletproofs.cpp
  bulletproofs_plus.cpp
  canonical_amounts.cpp
  carrot_convergence.cpp
  carrot_core.cpp
  carrot_fcmp.cpp
  carrot_impl.cpp
  carrot_legacy.cpp
  carrot_mock_helpers.cpp
  carrot_transcript_fixed.cpp
  carrot_tx_builder.cpp
  chacha.cpp
  checkpoints.cpp
  command_line.cpp
  connection_context.cpp
  curve_trees.cpp
  crypto.cpp
  cryptonote_format_utils.cpp
  decompose_amount_into_digits.cpp
  device.cpp
  difficulty.cpp
  dns_resolver.cpp
  download.cpp
  epee_boosted_tcp_server.cpp
  epee_levin_protocol_handler_async.cpp
  epee_http_server.cpp
  epee_serialization.cpp
  epee_utils.cpp
  expect.cpp
  fake_pruned_blockchain.cpp
  fcmp_pp.cpp
  json_serialization.cpp
  pq_node.cpp
  pq_payment.cpp
  get_xtype_from_string.cpp
  hashchain.cpp
  hmac_keccak.cpp
  http.cpp
  http_bin_request_limits.cpp
  http_host_check.cpp
  rpc_block_submission_scoring.cpp
  wallet_api_destination_checks.cpp
  http_client_response_limit.cpp
  keccak.cpp
  levin.cpp
  logging.cpp
  tx_construction_logging.cpp
  long_term_block_weight.cpp
  lmdb.cpp
  main.cpp
  memwipe.cpp
  mlocker.cpp
  mnemonics.cpp
  mul_div.cpp
  multiexp.cpp
  multisig.cpp
  net.cpp
  node_server.cpp
  notify.cpp
  output_distribution.cpp
  parse_amount.cpp
  pruning.cpp
  random.cpp
  request_manager.cpp
  rolling_median.cpp
  rpc_args.cpp
  scaling_2021.cpp
  serialization.cpp
  sha256.cpp
  slow_memmem.cpp
  subaddress.cpp
  test_tx_utils.cpp
  test_peerlist.cpp
  test_protocol_pack.cpp
  threadpool.cpp
  tree_cache.cpp
  tx_construction_helpers.cpp
  tx_proof.cpp
  tx_verification_utils.cpp
  hardfork.cpp
  unbound.cpp
  unit_tests_utils.cpp
  uri.cpp
  util.cpp
  varint.cpp
  verRctNonSemanticsSimple.cpp
  ringct.cpp
  output_selection.cpp
  vercmp.cpp
  ringdb.cpp
  wallet_hot_cold.cpp
  wallet_key_vectors.cpp
  wallet_scanning.cpp
  wallet_daemon_limits.cpp
  wallet_fee_bounds.cpp
  wallet_storage.cpp
  wallet_tx_builder.cpp
  wipeable_string.cpp
  is_hdd.cpp
  aligned.cpp
  rpc_version_str.cpp
  x25519.cpp
  zmq_rpc.cpp)

set(unit_tests_headers
  unit_tests_utils.h)

veylorah_add_minimal_executable(unit_tests
  ${unit_tests_sources}
  ${unit_tests_headers})
target_link_libraries(unit_tests
  PRIVATE
    ringct
    carrot_core
    carrot_impl
    cryptonote_protocol
    cryptonote_core
    daemon_messages
    daemon_rpc_server
    blockchain_db
    fcmp_pp
    pq
    lmdb_lib
    rpc
    net
    serialization
    wallet
    p2p
    version
    ${Boost_CHRONO_LIBRARY}
    ${Boost_THREAD_LIBRARY}
    ${GTEST_LIBRARIES}
    ${CMAKE_THREAD_LIBS_INIT}
    ${EXTRA_LIBRARIES}
    PkgConfig::libzmq)
set_property(TARGET unit_tests
  PROPERTY
    FOLDER "tests")

set_property(TARGET unit_tests
  APPEND_STRING
  PROPERTY
    COMPILE_FLAGS " -Wno-undef -Wno-sign-compare")

veylorah_add_library(unit_tests_utils
  unit_tests_utils.cpp)

target_link_libraries(unit_tests_utils
  PUBLIC
    fcmp_pp
    serialization
  PRIVATE
    ${EXTRA_LIBRARIES})

SET_PROPERTY(SOURCE memwipe.cpp PROPERTY COMPILE_FLAGS -Ofast)

add_test(
  NAME    unit_tests
  COMMAND unit_tests --data-dir "${TEST_DATA_DIR}")

veylorah_add_minimal_executable(test_notifier test_notifier.cpp)
target_link_libraries(test_notifier ${EXTRA_LIBRARIES})
set_property(TARGET test_notifier PROPERTY FOLDER "tests")

# Veylorah: focused FCMP++/Carrot/curve-tree subset of the upstream unit tests,
# so these suites can be built and run without the full unit_tests binary.
veylorah_add_minimal_executable(unit_tests_fcmp
  main.cpp
  unit_tests_utils.cpp
  carrot_convergence.cpp
  carrot_core.cpp
  carrot_fcmp.cpp
  carrot_impl.cpp
  carrot_legacy.cpp
  carrot_mock_helpers.cpp
  carrot_transcript_fixed.cpp
  carrot_tx_builder.cpp
  curve_trees.cpp
  fcmp_pp.cpp
  tree_cache.cpp
  veylorah_v17_params.cpp
  veylorah_funding_anchor.cpp
  unit_tests_utils.h)
target_link_libraries(unit_tests_fcmp
  PRIVATE
    ringct carrot_core carrot_impl cryptonote_protocol cryptonote_core daemon_messages daemon_rpc_server
    blockchain_db fcmp_pp lmdb_lib rpc net serialization wallet p2p version
    ${Boost_CHRONO_LIBRARY} ${Boost_THREAD_LIBRARY} ${GTEST_LIBRARIES} ${CMAKE_THREAD_LIBS_INIT} ${EXTRA_LIBRARIES}
    PkgConfig::libzmq)
set_property(TARGET unit_tests_fcmp APPEND_STRING PROPERTY COMPILE_FLAGS " -Wno-undef -Wno-sign-compare")

# Post-quantum payments (experimental, testnet only): the PQ module's own tests and the
# node-level tests, as one small binary that builds without the full unit_tests.
veylorah_add_minimal_executable(unit_tests_pq
  main.cpp
  unit_tests_utils.cpp
  pq_payment.cpp
  pq_node.cpp
  pq_withdrawal.cpp
  unit_tests_utils.h)
target_link_libraries(unit_tests_pq
  PRIVATE
    pq ringct carrot_core carrot_impl cryptonote_protocol cryptonote_core daemon_messages daemon_rpc_server
    blockchain_db fcmp_pp lmdb_lib rpc net serialization wallet p2p version
    ${Boost_CHRONO_LIBRARY} ${Boost_THREAD_LIBRARY} ${GTEST_LIBRARIES} ${CMAKE_THREAD_LIBS_INIT} ${EXTRA_LIBRARIES}
    PkgConfig::libzmq)
set_property(TARGET unit_tests_pq APPEND_STRING PROPERTY COMPILE_FLAGS " -Wno-undef -Wno-sign-compare")
target_compile_definitions(unit_tests_pq PRIVATE PQ_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data/pq")
target_compile_definitions(unit_tests PRIVATE PQ_TEST_DATA_DIR="${CMAKE_SOURCE_DIR}/tests/data/pq")
add_test(
  NAME    unit_tests_pq
  COMMAND unit_tests_pq --data-dir "${TEST_DATA_DIR}")
