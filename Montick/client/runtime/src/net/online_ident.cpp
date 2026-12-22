#include "net/online_ident.h"

#include "monocypher.h"
#include "net/secure_random.h"

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <sstream>

namespace {

bool is_ident(const std::string& s) {
    if (s.size() != 64) return false;
    for (char c : s)
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    return true;
}

std::string to_hex(const uint8_t* p, size_t n) {
    static const char* kHex = "0123456789abcdef";
    std::string out;
    for (size_t i = 0; i < n; i++) {
        out.push_back(kHex[p[i] >> 4]);
        out.push_back(kHex[p[i] & 15]);
    }
    return out;
}

}  // namespace

OnlineIdent online_ident_resolve(const std::string& file_text, const std::string& machine_hash,
                                 const std::string& fresh_hex) {
    const std::string machine = machine_hash.empty() ? "-" : machine_hash;  // no machine id: still one token
    std::istringstream in(file_text);
    std::string ident, hash;
    if (in >> ident >> hash && is_ident(ident) && hash == machine) return {ident, ""};
    return {fresh_hex, fresh_hex + " " + machine + "\n"};
}

std::string online_ident_for(const std::string& ident, const std::string& server) {
    if (ident.empty()) return {};
    uint8_t mac[32];
    crypto_blake2b_keyed(mac, sizeof(mac), reinterpret_cast<const uint8_t*>(ident.data()), ident.size(),
                         reinterpret_cast<const uint8_t*>(server.data()), server.size());
    return to_hex(mac, sizeof(mac));
}

std::string psp_online_ident(const std::string& machine_hash) {
    static std::mutex mu;
    static std::string ident;
    std::lock_guard<std::mutex> lock(mu);
    if (!ident.empty()) return ident;
    uint8_t raw[32];
    if (!net::secure_random(raw, sizeof(raw))) {
        std::fprintf(stderr, "[INFRA] online ident: no randomness\n");
        return {};
    }
    const char* env = std::getenv("PSPRECOMP_ONLINE_IDENT_FILE");
    const std::string path = env && *env ? env : "psprecomp_online_ident.txt";
    std::stringstream text;
    if (std::ifstream f{std::filesystem::u8path(path), std::ios::binary}) text << f.rdbuf();
    const OnlineIdent r = online_ident_resolve(text.str(), machine_hash, to_hex(raw, sizeof(raw)));
    ident = r.ident;
    if (!r.write.empty()) {  // whole file or nothing: a crash mid-write must not leave half a secret
        const std::filesystem::path dst = std::filesystem::u8path(path), tmp = std::filesystem::u8path(path + ".tmp");
        bool ok = false;
        {
            std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
            out << r.write;
            ok = static_cast<bool>(out);
        }
        std::error_code ec;
        if (ok) std::filesystem::rename(tmp, dst, ec);
        if (ok && ec) {  // the Switch's rename never replaces a file: drop the old one first
            std::error_code rm;
            std::filesystem::remove(dst, rm);
            ec.clear();
            std::filesystem::rename(tmp, dst, ec);
        }
        if (!ok || ec)
            std::fprintf(stderr, "[INFRA] online ident: %s not written (a new one each run)\n", path.c_str());
    }
    return ident;
}
