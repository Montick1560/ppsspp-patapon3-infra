#pragma once
// RFC 6455 framing, client side: masked frames out, unmasked server frames in (net/ws_posix.cpp; Windows
// lets WinHTTP do this). Pure: no sockets, no TLS.
#include <cstddef>
#include <cstdint>
#include <vector>

namespace ws {

constexpr uint8_t kContinuation = 0x0, kText = 0x1, kBinary = 0x2, kClose = 0x8, kPing = 0x9, kPong = 0xA;
constexpr uint64_t kMaxMessage = 16u << 20;  // far above any infra frame; a bigger one means a broken stream

// One FIN frame with opcode, payload masked with mask (clients must mask, RFC 6455 5.3).
std::vector<uint8_t> encode(uint8_t opcode, const uint8_t* payload, size_t len, const uint8_t mask[4]);

struct Msg {
    uint8_t opcode = 0;
    std::vector<uint8_t> payload;
};

// Server bytes in, whole messages out: fragments joined, control frames (ping/pong/close) delivered as they
// come, even between fragments. A masked frame, a message over kMaxMessage or a stray continuation makes it
// bad() for good.
class Decoder {
public:
    void feed(const uint8_t* data, size_t len) { buf_.insert(buf_.end(), data, data + len); }
    bool next(Msg* out);
    bool bad() const { return bad_; }

private:
    std::vector<uint8_t> buf_;
    size_t pos_ = 0;
    Msg partial_;
    bool in_message_ = false;
    bool bad_ = false;
};

}  // namespace ws
