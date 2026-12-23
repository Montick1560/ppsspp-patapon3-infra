// Build and run from Montick/client/runtime:
//   clang++ -std=c++17 -Iinclude -Ithird_party/nlohmann ../../tests/worlds.cpp src/net/np2_structs.cpp src/net/infra_protocol.cpp -o worlds && ./worlds
// The game indexes its world table by search purpose (0-6) and VS (7): 089E8C2C returns null past the count,
// and callers read worldId at +8 of the entry without a check. Its inline table holds 10 entries.
#include "net/np2_structs.h"
#include <cstdio>
#include <cstring>
#include <vector>
int main() {
    std::vector<uint8_t> host(0x8000, 0xCD);
    const uint32_t base = 0x09000000;
    np2::GuestBuf b{host.data(), base, 0x8000, 0};
    auto u32 = [&](uint32_t a) { uint32_t v; std::memcpy(&v, host.data() + (a - base), 4); return v; };
    const uint32_t list = np2::write_world_list(b, np2::kWorldId, 0, 0);
    uint32_t n = 0;
    for (uint32_t w = u32(list); w && n < u32(list + 4); w = u32(w), n++)  // as 089EA10C..089EA244 walks it
        if (u32(w + 4) != np2::kWorldId) { std::printf("FAIL world %u id %u\n", n, u32(w + 4)); return 1; }
    if (n < 8 || n > 10 || n != u32(list + 4)) { std::printf("FAIL %u worlds, the game needs 8 (max 10)\n", n); return 1; }
    std::vector<uint8_t> small(0x60, 0);
    np2::GuestBuf s{small.data(), base, 0x60, 0};
    if (np2::write_world_list(s, 1, 0, 0) != 0) { std::printf("FAIL overflow accepted\n"); return 1; }
    std::printf("PASS %u worlds\n", n);
}
