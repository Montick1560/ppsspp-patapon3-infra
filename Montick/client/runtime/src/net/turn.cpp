#include "net/turn.h"

#include "net/stun_auth.h"

#include <algorithm>
#include <cstring>

namespace turn {

namespace {

constexpr uint32_t kMagic = 0x2112A442;
constexpr int kRetransmitMs = 500, kGiveUpMs = 1500, kMaxSends = 3;  // RFC 5389 retransmission, shortened
constexpr int64_t kStallMs = 1000;
constexpr int64_t kBindRenewMs = 240000, kBindLifeMs = 600000, kBindRetryMs = 5000;  // the permission a bind refreshes lasts 300 s
constexpr uint32_t kAskLifetime = 600;

void put16(std::vector<uint8_t>& v, uint16_t x) { v.push_back(uint8_t(x >> 8)), v.push_back(uint8_t(x)); }
uint16_t get16(const uint8_t* p) { return uint16_t(p[0] << 8 | p[1]); }
uint32_t get32(const uint8_t* p) { return uint32_t(p[0]) << 24 | p[1] << 16 | p[2] << 8 | p[3]; }
std::vector<uint8_t> be32(uint32_t x) { return {uint8_t(x >> 24), uint8_t(x >> 16), uint8_t(x >> 8), uint8_t(x)}; }
std::pair<uint32_t, uint16_t> addr_key(const direct::Addr& a) { return {a.ip, a.port}; }

Attr transport_udp() { return {kAttrTransport, {17, 0, 0, 0}}; }
uint32_t lifetime_of(const Message& m) {
    const auto* v = m.find(kAttrLifetime);
    return v && v->size() == 4 ? get32(v->data()) : kAskLifetime;
}

}  // namespace

const std::vector<uint8_t>* Message::find(uint16_t t) const {
    for (const Attr& a : attrs)
        if (a.type == t) return &a.value;
    return nullptr;
}

int Message::error_code() const {
    const auto* v = find(kAttrError);
    return v && v->size() >= 4 ? ((*v)[2] & 7) * 100 + (*v)[3] : 0;
}

std::vector<uint8_t> encode(const Message& m, const uint8_t* key, size_t klen) {
    std::vector<uint8_t> out;
    put16(out, m.type);
    put16(out, 0);
    for (uint8_t b : be32(kMagic)) out.push_back(b);
    out.insert(out.end(), m.txid, m.txid + 12);
    for (const Attr& a : m.attrs) {
        put16(out, a.type);
        put16(out, static_cast<uint16_t>(a.value.size()));
        out.insert(out.end(), a.value.begin(), a.value.end());
        while (out.size() % 4) out.push_back(0);
    }
    if (key) {  // MESSAGE-INTEGRITY: the HMAC covers a header whose length already counts the attribute itself
        const uint16_t with_mi = static_cast<uint16_t>(out.size() - 20 + 24);
        out[2] = uint8_t(with_mi >> 8), out[3] = uint8_t(with_mi);
        const auto mac = stun::hmac_sha1(key, klen, out.data(), out.size());
        put16(out, kAttrIntegrity);
        put16(out, 20);
        out.insert(out.end(), mac.begin(), mac.end());
    }
    const uint16_t len = static_cast<uint16_t>(out.size() - 20);
    out[2] = uint8_t(len >> 8), out[3] = uint8_t(len);
    return out;
}

bool decode(const uint8_t* p, size_t n, Message* m) {
    if (n < 20 || (p[0] & 0xC0) || get32(p + 4) != kMagic) return false;
    const size_t len = get16(p + 2);
    if (len % 4 || 20 + len > n) return false;
    Message r;
    r.type = get16(p);
    std::memcpy(r.txid, p + 8, 12);
    for (size_t at = 20; at + 4 <= 20 + len;) {
        const uint16_t t = get16(p + at), l = get16(p + at + 2);
        if (at + 4 + l > 20 + len) return false;
        r.attrs.push_back({t, std::vector<uint8_t>(p + at + 4, p + at + 4 + l)});
        at += 4 + ((l + 3u) & ~3u);
    }
    *m = std::move(r);
    return true;
}

bool integrity_ok(const uint8_t* p, size_t n, const uint8_t* key, size_t klen) {
    if (n < 20) return false;
    const size_t len = std::min<size_t>(get16(p + 2), n - 20);
    for (size_t at = 20; at + 4 <= 20 + len;) {
        const uint16_t t = get16(p + at), l = get16(p + at + 2);
        if (t == kAttrIntegrity) {
            if (l != 20 || at + 24 > n) return false;
            std::vector<uint8_t> head(p, p + at);
            const uint16_t with_mi = static_cast<uint16_t>(at - 20 + 24);
            head[2] = uint8_t(with_mi >> 8), head[3] = uint8_t(with_mi);
            const auto mac = stun::hmac_sha1(key, klen, head.data(), head.size());
            uint8_t diff = 0;
            for (int i = 0; i < 20; i++) diff |= mac[i] ^ p[at + 4 + i];
            return diff == 0;
        }
        at += 4 + ((l + 3u) & ~3u);
    }
    return false;
}

std::vector<uint8_t> xor_addr(const direct::Addr& a) {
    std::vector<uint8_t> v = {0, 1};
    put16(v, static_cast<uint16_t>(a.port ^ (kMagic >> 16)));
    for (uint8_t b : be32(a.ip ^ kMagic)) v.push_back(b);
    return v;
}

bool parse_xor_addr(const std::vector<uint8_t>* v, direct::Addr* a) {
    if (!v || v->size() < 8 || (*v)[1] != 1) return false;
    a->port = static_cast<uint16_t>(get16(v->data() + 2) ^ (kMagic >> 16));
    a->ip = get32(v->data() + 4) ^ kMagic;
    return true;
}

bool is_channel_data(const uint8_t* p, size_t n) { return n >= 4 && p[0] >= 0x40 && p[0] <= 0x7F; }

Client::Client(Config cfg, direct::Rng rng, int64_t now_ms) : cfg_(std::move(cfg)), rng_(std::move(rng)), last_ms_(now_ms) {}

bool Client::is_server(const direct::Addr& from) const {
    return server_ < cfg_.servers.size() && from == cfg_.servers[server_];
}

void Client::fail(int status) {
    state_ = State::Failed;
    status_ = status;
    pending_.clear();
}

void Client::catch_up(int64_t now_ms) {
    const int64_t gap = now_ms - last_ms_;
    if (gap > kStallMs) {  // our own stall: resume as if no time passed, no burst and no false timeouts
        if (refresh_ms_) refresh_ms_ += gap;
        alloc_first_ms_ += gap;
        for (Pending& p : pending_) p.first_ms += gap, p.sent_ms += gap;
        for (auto& [k, b] : binds_) b.renew_ms += gap, b.expires_ms += b.expires_ms ? gap : 0;
    }
    last_ms_ = std::max(last_ms_, now_ms);
}

void Client::request(uint16_t method, std::vector<Attr> attrs, const direct::Addr& peer, int64_t now_ms,
                     std::vector<direct::Out>* out, int stale) {
    Pending p;
    p.method = method;
    for (int i = 0; i < 12; i += 4) {
        const uint64_t r = rng_();
        std::memcpy(p.txid + i, &r, 4);
    }
    p.authed = !key_.empty();
    p.attrs = attrs;
    p.peer = peer;
    p.stale = stale;
    Message m;
    m.type = method;
    std::memcpy(m.txid, p.txid, 12);
    if (p.authed) {
        m.attrs = {{kAttrUsername, {cfg_.user.begin(), cfg_.user.end()}},
                   {kAttrRealm, {realm_.begin(), realm_.end()}},
                   {kAttrNonce, {nonce_.begin(), nonce_.end()}}};
    }
    m.attrs.insert(m.attrs.end(), attrs.begin(), attrs.end());
    p.bytes = encode(m, p.authed ? key_.data() : nullptr, key_.size());
    p.first_ms = p.sent_ms = now_ms;
    p.sends = 1;
    out->push_back({cfg_.servers[server_], p.bytes});
    pending_.push_back(std::move(p));
}

void Client::tick(int64_t now_ms, std::vector<direct::Out>* out) {
    catch_up(now_ms);
    if (state_ == State::Failed) return;
    if (state_ == State::Idle) {
        if (cfg_.servers.empty()) return fail(-2);
        state_ = State::Allocating;
        alloc_first_ms_ = now_ms;
        request(kAllocate, {transport_udp()}, {}, now_ms, out);
        return;
    }
    std::vector<Pending> expired;
    for (auto it = pending_.begin(); it != pending_.end();) {
        if (now_ms - it->first_ms >= kGiveUpMs) {
            expired.push_back(std::move(*it));
            it = pending_.erase(it);
            continue;
        }
        if (now_ms - it->sent_ms >= kRetransmitMs && it->sends < kMaxSends) {
            out->push_back({cfg_.servers[server_], it->bytes});
            it->sent_ms = now_ms;
            it->sends++;
        }
        ++it;
    }
    for (const Pending& p : expired) {
        on_timeout(p, now_ms, out);
        if (state_ == State::Failed) return;
    }
    if (state_ != State::Ready) return;
    const bool refreshing = std::any_of(pending_.begin(), pending_.end(), [](const Pending& p) { return p.method == kRefresh; });
    if (!refreshing && now_ms >= refresh_ms_) request(kRefresh, {{kAttrLifetime, be32(kAskLifetime)}}, {}, now_ms, out);
    for (auto& [k, b] : binds_)
        if (!b.pending && now_ms >= b.renew_ms) send_bind({k.first, k.second}, b, now_ms, out);
}

void Client::on_timeout(const Pending& p, int64_t now_ms, std::vector<direct::Out>* out) {
    switch (p.method) {
    case kAllocate:
        if (server_ + 1 >= cfg_.servers.size()) return fail(-2);
        server_++;  // the next port; its own 401 dance (a nonce belongs to one server)
        key_.clear(), realm_.clear(), nonce_.clear();
        alloc_first_ms_ = now_ms;
        request(kAllocate, {transport_udp()}, {}, now_ms, out);
        return;
    case kRefresh:
        if (++refresh_fails_ >= 2) {  // lost: status stays 1, the session did allocate
            state_ = State::Failed;
            pending_.clear();
            return;
        }
        refresh_ms_ = now_ms;
        return;
    default: {
        auto it = binds_.find(addr_key(p.peer));
        if (it != binds_.end()) it->second.pending = false, it->second.renew_ms = now_ms + kBindRetryMs;
    }
    }
}

bool Client::on_packet(const uint8_t* pkt, size_t len, int64_t now_ms, std::vector<direct::Out>* out,
                       direct::Addr* peer, std::vector<uint8_t>* payload) {
    catch_up(now_ms);
    if (is_channel_data(pkt, len)) {
        const uint16_t chan = get16(pkt), n = get16(pkt + 2);
        if (4u + n > len) return false;
        for (const auto& [k, b] : binds_) {
            if (b.channel != chan) continue;
            *peer = {k.first, k.second};
            payload->assign(pkt + 4, pkt + 4 + n);
            return true;
        }
        return false;
    }
    Message m;
    if (!decode(pkt, len, &m)) return false;
    if (m.type == kDataInd) {  // only from a peer we bound: the server forwards nothing else anyway
        direct::Addr from;
        const auto* data = m.find(kAttrData);
        if (!data || !parse_xor_addr(m.find(kAttrPeer), &from) || !binds_.count(addr_key(from))) return false;
        *peer = from;
        *payload = *data;
        return true;
    }
    if ((m.type & 0x0110) != kSuccess && (m.type & 0x0110) != kError) return false;
    auto it = std::find_if(pending_.begin(), pending_.end(),
                           [&](const Pending& p) { return std::memcmp(p.txid, m.txid, 12) == 0 && (m.type & 0x3EEF) == p.method; });
    if (it == pending_.end()) return false;
    const int code = m.error_code();
    const bool unsigned_ok = (m.type & 0x0110) == kError && (code == 400 || code == 401 || code == 438);
    if (it->authed && !unsigned_ok && !integrity_ok(pkt, len, key_.data(), key_.size())) return false;
    const Pending p = std::move(*it);
    pending_.erase(it);
    on_answer(p, m, now_ms, out);
    return false;
}

void Client::on_answer(const Pending& p, const Message& m, int64_t now_ms, std::vector<direct::Out>* out) {
    const bool ok = (m.type & 0x0110) == kSuccess;
    const int code = m.error_code();
    if (!ok && code == 438) {  // stale nonce: sign again with the new one, once per request
        const auto* nonce = m.find(kAttrNonce);
        if (p.stale == 0 && nonce && !key_.empty()) {
            nonce_.assign(nonce->begin(), nonce->end());
            request(p.method, p.attrs, p.peer, now_ms, out, 1);
            return;
        }
        if (p.method == kAllocate) return fail(-4);
    }
    switch (p.method) {
    case kAllocate:
        if (ok) {
            if (!parse_xor_addr(m.find(kAttrRelayed), &relayed_)) return fail(-4);
            state_ = State::Ready;
            status_ = 1;
            alloc_rtt_ = static_cast<int>(now_ms - p.first_ms);
            refresh_ms_ = now_ms + int64_t{lifetime_of(m)} * 500;
            for (auto& [k, b] : binds_)
                if (!b.pending) send_bind({k.first, k.second}, b, now_ms, out);
            return;
        }
        if (code == 401 && !p.authed) {
            const auto* realm = m.find(kAttrRealm);
            const auto* nonce = m.find(kAttrNonce);
            if (!realm || !nonce) return fail(-4);
            realm_.assign(realm->begin(), realm->end());
            nonce_.assign(nonce->begin(), nonce->end());
            const auto k = stun::long_term_key(cfg_.user, realm_, cfg_.pass);
            key_.assign(k.begin(), k.end());
            request(kAllocate, {transport_udp(), {kAttrLifetime, be32(kAskLifetime)}}, {}, now_ms, out);
            return;
        }
        return fail(code == 401 || code == 403 ? -3 : -4);
    case kRefresh:
        if (ok) {
            refresh_fails_ = 0;
            refresh_ms_ = now_ms + int64_t{lifetime_of(m)} * 500;
            return;
        }
        if (++refresh_fails_ >= 2) {
            state_ = State::Failed;
            pending_.clear();
            return;
        }
        refresh_ms_ = now_ms;
        return;
    default: {
        auto it = binds_.find(addr_key(p.peer));
        if (it == binds_.end()) return;
        it->second.pending = false;
        if (ok) {
            it->second.expires_ms = now_ms + kBindLifeMs;
            it->second.renew_ms = now_ms + kBindRenewMs;
        } else {
            it->second.renew_ms = now_ms + kBindRetryMs;
        }
    }
    }
}

void Client::bind(const direct::Addr& peer, int64_t now_ms, std::vector<direct::Out>* out) {
    if (binds_.count(addr_key(peer)) || next_channel_ > 0x7FFE) return;
    Binding& b = binds_[addr_key(peer)];
    b.channel = next_channel_++;
    if (state_ == State::Ready) send_bind(peer, b, now_ms, out);
}

void Client::send_bind(const direct::Addr& peer, Binding& b, int64_t now_ms, std::vector<direct::Out>* out) {
    request(kChannelBind, {{kAttrChannel, {uint8_t(b.channel >> 8), uint8_t(b.channel), 0, 0}}, {kAttrPeer, xor_addr(peer)}},
            peer, now_ms, out);
    b.pending = true;
}

bool Client::bound(const direct::Addr& peer) const {
    auto it = binds_.find(addr_key(peer));
    return state_ == State::Ready && it != binds_.end() && it->second.expires_ms > last_ms_;
}

bool Client::wrap(const direct::Addr& peer, const uint8_t* data, size_t len, direct::Out* out) const {
    if (!bound(peer) || len > 0xFFFF) return false;
    const uint16_t ch = binds_.at(addr_key(peer)).channel;
    out->to = cfg_.servers[server_];
    out->bytes = {uint8_t(ch >> 8), uint8_t(ch), uint8_t(len >> 8), uint8_t(len)};
    out->bytes.insert(out->bytes.end(), data, data + len);
    return true;
}

}  // namespace turn
