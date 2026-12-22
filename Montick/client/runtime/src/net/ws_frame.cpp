// RFC 6455 client framing (see net/ws_frame.h).
#include "net/ws_frame.h"

namespace ws {

std::vector<uint8_t> encode(uint8_t opcode, const uint8_t* payload, size_t len, const uint8_t mask[4]) {
    std::vector<uint8_t> f = {static_cast<uint8_t>(0x80 | opcode)};
    if (len < 126) {
        f.push_back(static_cast<uint8_t>(0x80 | len));
    } else if (len < 65536) {
        f.insert(f.end(), {0x80 | 126, static_cast<uint8_t>(len >> 8), static_cast<uint8_t>(len)});
    } else {
        f.push_back(0x80 | 127);
        for (int i = 7; i >= 0; i--) f.push_back(static_cast<uint8_t>(static_cast<uint64_t>(len) >> (8 * i)));
    }
    f.insert(f.end(), mask, mask + 4);
    for (size_t i = 0; i < len; i++) f.push_back(payload[i] ^ mask[i & 3]);
    return f;
}

bool Decoder::next(Msg* out) {
    while (!bad_) {
        if (pos_ == buf_.size() || pos_ > (64u << 10)) {  // drop consumed bytes now and then, not on every frame
            buf_.erase(buf_.begin(), buf_.begin() + static_cast<std::ptrdiff_t>(pos_));
            pos_ = 0;
        }
        const size_t avail = buf_.size() - pos_;
        if (avail < 2) break;
        const uint8_t* h = buf_.data() + pos_;
        const bool fin = h[0] & 0x80;
        const uint8_t op = h[0] & 0x0F;
        if (h[1] & 0x80) { bad_ = true; break; }  // servers never mask (5.1)
        uint64_t len = h[1] & 0x7F;
        size_t head = 2;
        if (len >= 126) {
            const size_t n = len == 126 ? 2 : 8;
            if (avail < 2 + n) break;
            len = 0;
            for (size_t i = 0; i < n; i++) len = len << 8 | h[2 + i];
            head += n;
        }
        if (len > kMaxMessage || (op < kClose && partial_.payload.size() + len > kMaxMessage)) { bad_ = true; break; }
        if (avail < head + len) break;
        const uint8_t* p = h + head;
        pos_ += head + static_cast<size_t>(len);  // p stays valid: buf_ is only compacted at the loop top
        if (op >= kClose) {  // control frames: never fragmented, may sit between fragments
            out->opcode = op;
            out->payload.assign(p, p + len);
            return true;
        }
        if ((op == kContinuation) != in_message_) { bad_ = true; break; }
        if (!in_message_) partial_.opcode = op;
        partial_.payload.insert(partial_.payload.end(), p, p + len);
        in_message_ = !fin;
        if (fin) {
            *out = std::move(partial_);
            partial_ = Msg{};
            return true;
        }
    }
    return false;
}

}  // namespace ws
