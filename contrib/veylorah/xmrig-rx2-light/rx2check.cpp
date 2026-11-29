// Test tool: RandomX v2 light vs fast cross-check on the node's own RandomX library
// (Veylorah FCMP++ tree, external/randomx @ aaafe71 = tevador/RandomX v2.0.1).
// Usage: rx2check vectors            -> reference test vectors a..e in 4 VM modes
//        rx2check job SEEDHEX BLOBHEX NONCEHEX...  -> v2 hash + commitment per nonce in 4 VM modes
#include "randomx.h"
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>
#include <thread>
#include <chrono>
static std::string hx(const void* p, size_t n){ static const char*d="0123456789abcdef"; std::string s; auto*b=(const unsigned char*)p; for(size_t i=0;i<n;i++){s+=d[b[i]>>4];s+=d[b[i]&15];} return s; }
static std::string unhex(const std::string& h){ std::string o; for(size_t i=0;i+1<h.size();i+=2) o+=(char)std::stoi(h.substr(i,2),nullptr,16); return o; }
struct Mode { const char* name; bool fast; bool jit; };
static const Mode modes[] = { {"light-interp",false,false}, {"light-jit",false,true}, {"fast-interp",true,false}, {"fast-jit",true,true} };
struct Ctx { randomx_cache* cache=nullptr; randomx_dataset* ds=nullptr; randomx_vm* vm[4]={}; };
static void setup(Ctx& c, const std::string& key, bool need_fast) {
  randomx_flags base = randomx_get_flags();
  randomx_flags noj = (randomx_flags)(base & ~RANDOMX_FLAG_JIT);
  c.cache = randomx_alloc_cache((randomx_flags)(base | RANDOMX_FLAG_JIT));
  randomx_init_cache(c.cache, key.data(), key.size());
  if (need_fast) {
    c.ds = randomx_alloc_dataset(RANDOMX_FLAG_DEFAULT);
    if (!c.ds) { fprintf(stderr, "dataset alloc failed\n"); exit(2); }
    unsigned long n = randomx_dataset_item_count();
    auto t0 = std::chrono::steady_clock::now();
    std::thread t1(randomx_init_dataset, c.ds, c.cache, 0, n/2); randomx_init_dataset(c.ds, c.cache, n/2, n - n/2); t1.join();
    fprintf(stderr, "dataset ready %.1f s\n", std::chrono::duration<double>(std::chrono::steady_clock::now()-t0).count());
  }
  for (int i=0;i<4;i++) {
    if (modes[i].fast && !need_fast) continue;
    randomx_flags f = (randomx_flags)((modes[i].jit ? base : noj) | RANDOMX_FLAG_V2 | (modes[i].fast ? RANDOMX_FLAG_FULL_MEM : 0));
    c.vm[i] = randomx_create_vm(f, modes[i].fast ? nullptr : c.cache, modes[i].fast ? c.ds : nullptr);
    if (!c.vm[i]) { fprintf(stderr, "vm %s failed\n", modes[i].name); exit(2); }
  }
}
static void teardown(Ctx& c){ for(auto v: c.vm) if(v) randomx_destroy_vm(v); if(c.ds) randomx_release_dataset(c.ds); randomx_release_cache(c.cache); }
int main(int argc, char** argv) {
  printf("randomx_get_flags()=0x%x (JIT=%d HARD_AES=%d ARGON2_AVX2=%d)\n", randomx_get_flags(), !!(randomx_get_flags()&RANDOMX_FLAG_JIT), !!(randomx_get_flags()&RANDOMX_FLAG_HARD_AES), !!(randomx_get_flags()&RANDOMX_FLAG_ARGON2_AVX2));
  int fails = 0;
  if (argc >= 2 && !strcmp(argv[1], "vectors")) {
    struct V { const char* key; std::string in; const char* expect; char id; };
    std::vector<V> vs = {
      {"test key 000", "This is a test", "22ec6b861b3eb23686b2efbad69513c967ecfce80983df66c9c5b4fbfb4cdb6f", 'a'},
      {"test key 000", "Lorem ipsum dolor sit amet", "9e2c772c12fd48f93c14c97fdc89d556264d9100597023f44d9163e279012ecf", 'b'},
      {"test key 000", "sed do eiusmod tempor incididunt ut labore et dolore magna aliqua", "4d6b063a1a603751d525f18a171336a4002f2f06df6c17e4b25fe17e17796e42", 'c'},
      {"test key 001", "sed do eiusmod tempor incididunt ut labore et dolore magna aliqua", "97024134686ce27d362ea8d86d8ef16483ac272abdabd46ef13359400777fe5e", 'd'},
      {"test key 001", unhex("0b0b98bea7e805e0010a2126d287a2a0cc833d312cb786385a7c2f9de69d25537f584a9bc9977b00000000666fd8753bf61a8631f12984e3fd44f4014eca629276817b56f32e9b68bd82f416"), "c8e92c5f7c1946fecf06bc382b92e3111da38ee3e6a5ad90704e1a9d8aaf6e76", 'e'},
    };
    for (const char* key : {"test key 000", "test key 001"}) {
      Ctx c; setup(c, key, true);
      for (auto& v : vs) if (!strcmp(v.key, key)) {
        for (int i=0;i<4;i++) { char h[32]; randomx_calculate_hash(c.vm[i], v.in.data(), v.in.size(), h);
          bool ok = hx(h,32) == v.expect; fails += !ok;
          printf("vector %c  %-12s %s %s\n", v.id, modes[i].name, hx(h,32).c_str(), ok ? "== spec" : "!= SPEC"); }
      }
      teardown(c);
    }
  } else if (argc >= 5 && !strcmp(argv[1], "job")) {
    std::string seed = unhex(argv[2]), blob = unhex(argv[3]);
    Ctx c; setup(c, seed, true);
    for (int a = 4; a < argc; a++) {
      std::string b = blob, n = unhex(argv[a]); memcpy(&b[39], n.data(), 4);
      std::string first;
      for (int i=0;i<4;i++) { char h[32], cm[32]; randomx_calculate_hash(c.vm[i], b.data(), b.size(), h); randomx_calculate_commitment(b.data(), b.size(), h, cm);
        std::string s = hx(h,32); if (i==0) first = s; fails += s != first;
        printf("nonce %s %-12s v2 %s commit %s\n", argv[a], modes[i].name, s.c_str(), hx(cm,32).c_str()); }
    }
    teardown(c);
  } else { fprintf(stderr, "usage\n"); return 2; }
  printf("RESULT: %s (%d mismatches)\n", fails ? "FAIL" : "PASS", fails);
  return fails != 0;
}
