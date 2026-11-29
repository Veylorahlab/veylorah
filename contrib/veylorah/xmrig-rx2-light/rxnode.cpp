// Test tool: the daemon's own rx_slow_hash (src/crypto/rx-slow-hash.c), light vs fast.
// rxnode light|fast SEEDHEX BLOBHEX NONCE...   fast: VEYLORAH_RANDOMX_FULL_MEM=1 + main seed + dataset (as a mining node)
#include <cstdio>
#include <cstring>
#include <string>
#include <chrono>
#include <cstdlib>
#include <unistd.h>
#include "crypto/hash-ops.h"
#include "string_tools.h"
extern "C" void rx_set_main_seedhash(const char *seedhash, size_t max_dataset_init_threads);
extern "C" void rx_set_miner_thread(uint32_t value, size_t max_dataset_init_threads);
int main(int argc, char** argv) {
  bool fast = !strcmp(argv[1], "fast");
  std::string seed, blob; epee::string_tools::parse_hexstr_to_binbuff(std::string(argv[2]), seed);
  epee::string_tools::parse_hexstr_to_binbuff(std::string(argv[3]), blob);
  if (fast) { rx_set_main_seedhash(seed.data(), 2); sleep(5); /* let the seed thread take the cache lock first */ rx_set_miner_thread(1, 2); }
  for (int a = 4; a < argc; a++) {
    std::string n, b = blob; epee::string_tools::parse_hexstr_to_binbuff(std::string(argv[a]), n); memcpy(&b[39], n.data(), 4);
    char h[32], cm[32]; char w[32];
    crypto::rx_slow_hash(seed.data(), RX_VARIANT_2, b.data(), b.size(), w); // warm-up (VM creation)
    auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < 20; i++) crypto::rx_slow_hash(seed.data(), RX_VARIANT_2, b.data(), b.size(), h);
    double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / 20;
    crypto::rx_commitment(b.data(), b.size(), h, cm);
    auto hx=[](const char*p){ return epee::string_tools::buff_to_hex_nodelimer(std::string(p,32)); };
    printf("node-%s nonce %s v2 %s commit %s (%.2f ms/hash)\n", fast ? "fast" : "light", argv[a], hx(h).c_str(), hx(cm).c_str(), ms);
  }
}
