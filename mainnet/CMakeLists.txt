veylorah_add_executable(veylorah_release_check release_check.cpp)
target_link_libraries(veylorah_release_check PRIVATE cryptonote_core cryptonote_basic common cncrypto ${Boost_PROGRAM_OPTIONS_LIBRARY} ${Boost_FILESYSTEM_LIBRARY} ${Boost_THREAD_LIBRARY})

option(BUILD_VEYLORAH_WALLET_BRIDGE "Build local-only C ABI for the Veylorah wallet app" OFF)
if(BUILD_VEYLORAH_WALLET_BRIDGE)
  add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../../apps/wallet/native" "${CMAKE_BINARY_DIR}/wallet-app-native")
endif()

# Coinbase inspection and negative-test tool (test networks; never used by nodes).
veylorah_add_executable(veylorah_coinbase_tool tools/coinbase_tool.cpp)
target_link_libraries(veylorah_coinbase_tool PRIVATE cryptonote_core cryptonote_basic carrot_impl common cncrypto ${Boost_PROGRAM_OPTIONS_LIBRARY} ${Boost_FILESYSTEM_LIBRARY} ${Boost_THREAD_LIBRARY})
