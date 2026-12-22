// net/turn.h: a TURN client (RFC 5766, UDP, long-term credentials) for the direct path's relay candidate. Pure like
// direct::Path: the caller owns the socket and the clock. One allocation, one channel per peer relayed address.
// Answers count only when their transaction id matches a request we sent and, once we hold the key, their
// MESSAGE-INTEGRITY checks out. Never logs: the caller logs states and numbers only.
#pragma once

#include "net/direct_path.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace turn {

// ---- wire codec, shared with the tests' fake server ----
enum : uint16_t {
    kBinding = 0x0001, kAllocate = 0x0003, kRefresh = 0x0004, kSendInd = 0x0016, kDataInd = 0x0017,
    kChannelBind = 0x0009,
    kSuccess = 0x0100, kError = 0x0110,  // added to a method
};
enum : uint16_t {
    kAttrUsername = 0x0006, kAttrIntegrity = 0x0008, kAttrError = 0x0009, kAttrChannel = 0x000C,
    kAttrLifetime = 0x000D, kAttrPeer = 0x0012, kAttrData = 0x0013, kAttrRealm = 0x0014, kAttrNonce = 0x0015,
    kAttrRelayed = 0x0016, kAttrTransport = 0x0019, kAttrMapped = 0x0020,
};
struct Attr {
    uint16_t type;
    std::vector<uint8_t> value;
};
struct Message {
    uint16_t type = 0;
    uint8_t txid[12] = {};
    std::vector<Attr> attrs;
    const std::vector<uint8_t>* find(uint16_t t) const;  // first attribute of that type
    int error_code() const;                              // ERROR-CODE as class*100+number, 0 when absent
};
// With a key, MESSAGE-INTEGRITY (HMAC-SHA1) is appended last.
std::vector<uint8_t> encode(const Message& m, const uint8_t* key = nullptr, size_t klen = 0);
bool decode(const uint8_t* p, size_t n, Message* m);  // false: not a well-formed STUN message
bool integrity_ok(const uint8_t* p, size_t n, const uint8_t* key, size_t klen);
std::vector<uint8_t> xor_addr(const direct::Addr& a);
bool parse_xor_addr(const std::vector<uint8_t>* v, direct::Addr* a);  // IPv4 only
bool is_channel_data(const uint8_t* p, size_t n);                    // first byte 0x40..0x7F and a full header

// ---- client ----
struct Config {
    std::vector<direct::Addr> servers;  // resolved, in port order (3478, then 443)
    std::string user, pass;
};
enum class State { Idle, Allocating, Ready, Failed };

class Client {
public:
    Client(Config cfg, direct::Rng rng, int64_t now_ms);
    void tick(int64_t now_ms, std::vector<direct::Out>* out);
    bool is_server(const direct::Addr& from) const;  // the server in use
    // A packet from the server. Control answers are consumed (false). Relayed data from a bound peer: true, with
    // that peer's relayed address and the payload.
    bool on_packet(const uint8_t* pkt, size_t len, int64_t now_ms, std::vector<direct::Out>* out, direct::Addr* peer,
                   std::vector<uint8_t>* payload);
    void bind(const direct::Addr& peer, int64_t now_ms, std::vector<direct::Out>* out);  // ChannelBind + renewals
    bool bound(const direct::Addr& peer) const;
    bool wrap(const direct::Addr& peer, const uint8_t* data, size_t len, direct::Out* out) const;  // ChannelData
    State state() const { return state_; }
    int status() const { return status_; }  // 0 not tried, 1 allocated, -2 no answer, -3 refused, -4 other error
    direct::Addr relayed() const { return relayed_; }
    int alloc_rtt_ms() const { return alloc_rtt_; }

private:
    struct Pending {
        uint16_t method = 0;
        uint8_t txid[12] = {};
        std::vector<uint8_t> bytes;
        int64_t first_ms = 0, sent_ms = 0;
        int sends = 0, stale = 0;  // stale: 438 retries of this request
        bool authed = false;       // signed: its answers must be too (except 400/401/438)
        std::vector<Attr> attrs;   // without the credential attributes, to sign again after a 438
        direct::Addr peer{};       // ChannelBind only
    };
    struct Binding {
        uint16_t channel = 0;
        int64_t expires_ms = 0;    // 0: never confirmed
        int64_t renew_ms = 0;      // next ChannelBind
        bool pending = false;
    };
    void request(uint16_t method, std::vector<Attr> attrs, const direct::Addr& peer, int64_t now_ms,
                 std::vector<direct::Out>* out, int stale = 0);
    void send_bind(const direct::Addr& peer, Binding& b, int64_t now_ms, std::vector<direct::Out>* out);
    void on_answer(const Pending& p, const Message& m, int64_t now_ms, std::vector<direct::Out>* out);
    void on_timeout(const Pending& p, int64_t now_ms, std::vector<direct::Out>* out);
    void fail(int status);
    void catch_up(int64_t now_ms);  // a gap over 1 s between calls was our own stall: shift the timers

    Config cfg_;
    direct::Rng rng_;
    State state_ = State::Idle;
    int status_ = 0;
    size_t server_ = 0;
    std::string realm_, nonce_;
    std::vector<uint8_t> key_;  // MD5 long-term key once the realm is known
    direct::Addr relayed_{};
    int alloc_rtt_ = -1;
    int64_t alloc_first_ms_ = 0, refresh_ms_ = 0, last_ms_ = 0;
    int refresh_fails_ = 0;
    std::vector<Pending> pending_;
    std::map<std::pair<uint32_t, uint16_t>, Binding> binds_;  // by peer (ip, port)
    uint16_t next_channel_ = 0x4000;
};

}  // namespace turn
