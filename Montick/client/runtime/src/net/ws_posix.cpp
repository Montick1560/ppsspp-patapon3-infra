// WebSocket transport off Windows (Windows uses WinHTTP, net/infra_client.cpp): TCP from relay_conn, TLS for wss://
// (peer and host name verified, SNI), the HTTP/1.1 upgrade, and RFC 6455 framing from net/ws_frame. TLS comes from
// the system OpenSSL (system CA store), or on the Switch from mbedTLS (PSPRECOMP_WS_MBEDTLS) with the CA bundle
// cacert.pem shipped beside the game, or on Android from Java (PSPRECOMP_WS_ANDROID). The socket is nonblocking: one mutex serializes every TLS call (the client
// reads on one thread and writes on another) and is never held while waiting.
#include "net/ws_posix.h"

#include "psp_socket_compat.h"

#if defined(PSPRECOMP_WS_ANDROID)
#include <SDL_system.h>
#include <fcntl.h>
#include <jni.h>
#include <sys/socket.h>
#elif defined(PSPRECOMP_WS_MBEDTLS)
#include <mbedtls/base64.h>
#include <mbedtls/ctr_drbg.h>
#include <mbedtls/error.h>
#include <mbedtls/net_sockets.h>
#include <mbedtls/sha1.h>
#include <mbedtls/ssl.h>
#include <mbedtls/x509_crt.h>
#else
#include <openssl/err.h>
#include <openssl/evp.h>
#include <openssl/sha.h>
#include <openssl/ssl.h>
#endif
#include <poll.h>
#include <signal.h>

#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <string>

#include "net/relay_conn.h"
#include "net/secure_random.h"
#include "net/ws_frame.h"

namespace infra {
namespace {

using Clock = std::chrono::steady_clock;

int ms_left(Clock::time_point deadline) {
    const auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now()).count();
    return ms > 0 ? static_cast<int>(ms) : 0;
}

bool wait_fd(int fd, short events, int ms) {
    pollfd p{fd, events, 0};
    return ::poll(&p, 1, ms) > 0;
}

bool tls_fail(const char* what) {
    std::fprintf(stderr, "[INFRA] %s\n", what);
    return false;
}

#if defined(PSPRECOMP_WS_ANDROID)
// Android: the NDK has no TLS library. Java does wss:// (GameActivity.tlsBridge -> TlsBridge.java, the phone's trust
// store, host name verified) and hands back one end of a socket pair carrying the plain bytes; the WebSocket key
// check needs only base64 and SHA-1, done here.
constexpr size_t kSha1Size = 20;

std::string base64(const uint8_t* p, size_t n) {
    static const char t[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < n; i += 3) {
        const uint32_t v = uint32_t(p[i]) << 16 | (i + 1 < n ? uint32_t(p[i + 1]) << 8 : 0) | (i + 2 < n ? p[i + 2] : 0);
        out += t[v >> 18 & 63];
        out += t[v >> 12 & 63];
        out += i + 1 < n ? t[v >> 6 & 63] : '=';
        out += i + 2 < n ? t[v & 63] : '=';
    }
    return out;
}

// FIPS 180-4 SHA-1 (only for the RFC 6455 Sec-WebSocket-Accept check, not for security).
void sha1(const std::string& s, uint8_t* out) {
    uint32_t h[5] = {0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0};
    std::string m = s;
    const uint64_t bits = uint64_t(s.size()) * 8;
    m += char(0x80);
    while (m.size() % 64 != 56) m += char(0);
    for (int i = 7; i >= 0; i--) m += char(bits >> (i * 8));
    auto rol = [](uint32_t x, int c) { return x << c | x >> (32 - c); };
    for (size_t off = 0; off < m.size(); off += 64) {
        uint32_t w[80];
        for (int i = 0; i < 16; i++)
            w[i] = uint32_t(uint8_t(m[off + 4 * i])) << 24 | uint32_t(uint8_t(m[off + 4 * i + 1])) << 16 |
                   uint32_t(uint8_t(m[off + 4 * i + 2])) << 8 | uint8_t(m[off + 4 * i + 3]);
        for (int i = 16; i < 80; i++) w[i] = rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
        for (int i = 0; i < 80; i++) {
            const uint32_t f = i < 20 ? (b & c) | (~b & d) : i < 40 ? b ^ c ^ d : i < 60 ? (b & c) | (b & d) | (c & d) : b ^ c ^ d;
            const uint32_t k = i < 20 ? 0x5A827999 : i < 40 ? 0x6ED9EBA1 : i < 60 ? 0x8F1BBCDC : 0xCA62C1D6;
            const uint32_t t = rol(a, 5) + f + e + k + w[i];
            e = d; d = c; c = rol(b, 30); b = a; a = t;
        }
        h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e;
    }
    for (int i = 0; i < 20; i++) out[i] = uint8_t(h[i / 4] >> (24 - 8 * (i % 4)));
}

// The plain end of a TLS connection Java made to host:port, nonblocking; -1 when it failed (Java logged why).
int android_tls_socket(const std::string& host, uint16_t port, int timeout_ms) {
    int sv[2];
    if (::socketpair(AF_UNIX, SOCK_STREAM, 0, sv) != 0) return -1;
    auto* env = static_cast<JNIEnv*>(SDL_AndroidGetJNIEnv());
    auto activity = static_cast<jobject>(SDL_AndroidGetActivity());
    jboolean ok = JNI_FALSE;
    if (env && activity) {
        jclass cls = env->GetObjectClass(activity);
        jmethodID m = env->GetStaticMethodID(cls, "tlsBridge", "(Ljava/lang/String;III)Z");
        jstring h = env->NewStringUTF(host.c_str());
        if (m) ok = env->CallStaticBooleanMethod(cls, m, h, jint(port), jint(sv[1]), jint(timeout_ms));  // Java owns sv[1] now
        if (env->ExceptionCheck()) { env->ExceptionClear(); ok = JNI_FALSE; }
        env->DeleteLocalRef(h);
        env->DeleteLocalRef(cls);
        env->DeleteLocalRef(activity);
    } else {
        ::close(sv[1]);
    }
    if (!ok) {
        ::close(sv[0]);
        std::fprintf(stderr, "[INFRA] TLS connection to %s:%u failed (see logcat P3Tls)\n", host.c_str(), unsigned(port));
        return -1;
    }
    ::fcntl(sv[0], F_SETFL, ::fcntl(sv[0], F_GETFL) | O_NONBLOCK);
    return sv[0];
}

// The bytes are already plain: Java holds the TLS session.
class Tls {
public:
    bool active() const { return false; }
    int read(uint8_t*, size_t) { return -1; }
    int write(const uint8_t*, size_t, bool*) { return -1; }
    bool pending() { return false; }
};
#elif defined(PSPRECOMP_WS_MBEDTLS)
constexpr size_t kSha1Size = 20;

std::string base64(const uint8_t* p, size_t n) {
    std::string out(4 * ((n + 2) / 3) + 1, '\0');
    size_t len = 0;
    mbedtls_base64_encode(reinterpret_cast<unsigned char*>(&out[0]), out.size(), &len, p, n);
    out.resize(len);
    return out;
}

void sha1(const std::string& s, uint8_t* out) {
    mbedtls_sha1_ret(reinterpret_cast<const unsigned char*>(s.data()), s.size(), out);
}

// mbedTLS on the nonblocking socket: its bio calls send/recv directly, EAGAIN becomes WANT_READ/WANT_WRITE.
class Tls {
public:
    Tls() {
        mbedtls_ssl_init(&ssl_);
        mbedtls_ssl_config_init(&conf_);
        mbedtls_x509_crt_init(&ca_);
        mbedtls_ctr_drbg_init(&drbg_);
    }
    ~Tls() {
        mbedtls_ssl_free(&ssl_);
        mbedtls_ssl_config_free(&conf_);
        mbedtls_x509_crt_free(&ca_);
        mbedtls_ctr_drbg_free(&drbg_);
    }
    bool active() const { return active_; }

    bool connect(int fd, const std::string& host, Clock::time_point deadline) {
        fd_ = fd;
        // Mozilla's roots, copied beside the .nro by tools/switch_build.py; the working directory is the game folder.
        if (mbedtls_x509_crt_parse_file(&ca_, "cacert.pem") < 0 || ca_.version == 0)
            return tls_fail("no CA bundle (cacert.pem next to the game): wss:// refused");
        static const char pers[] = "psprecomp-infra";
        if (mbedtls_ctr_drbg_seed(&drbg_, entropy, nullptr, reinterpret_cast<const unsigned char*>(pers),
                                  sizeof(pers) - 1) != 0 ||
            mbedtls_ssl_config_defaults(&conf_, MBEDTLS_SSL_IS_CLIENT, MBEDTLS_SSL_TRANSPORT_STREAM,
                                        MBEDTLS_SSL_PRESET_DEFAULT) != 0)
            return tls_fail("TLS setup failed");
        mbedtls_ssl_conf_authmode(&conf_, MBEDTLS_SSL_VERIFY_REQUIRED);
        mbedtls_ssl_conf_ca_chain(&conf_, &ca_, nullptr);
        mbedtls_ssl_conf_rng(&conf_, mbedtls_ctr_drbg_random, &drbg_);
        mbedtls_ssl_conf_min_version(&conf_, MBEDTLS_SSL_MAJOR_VERSION_3, MBEDTLS_SSL_MINOR_VERSION_3);  // TLS 1.2
        if (mbedtls_ssl_setup(&ssl_, &conf_) != 0 || mbedtls_ssl_set_hostname(&ssl_, host.c_str()) != 0)
            return tls_fail("TLS setup failed");
        mbedtls_ssl_set_bio(&ssl_, &fd_, bio_send, bio_recv, nullptr);
        for (;;) {
            const int r = mbedtls_ssl_handshake(&ssl_);
            if (r == 0) return active_ = true;
            const bool want = r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE;
            if (want && wait_fd(fd_, r == MBEDTLS_ERR_SSL_WANT_READ ? POLLIN : POLLOUT, ms_left(deadline))) continue;
            char why[256] = "no answer or connection closed";
            const uint32_t flags = mbedtls_ssl_get_verify_result(&ssl_);
            if (flags != 0 && flags != static_cast<uint32_t>(-1)) {
                // e.g. "The certificate validity starts in the future" when the console's clock is wrong
                mbedtls_x509_crt_verify_info(why, sizeof(why), "", flags);
                for (char* c = why; *c; ++c)
                    if (*c == '\n') *c = ' ';
            } else if (!want) {
                mbedtls_strerror(r, why, sizeof(why));
            }
            std::fprintf(stderr, "[INFRA] TLS handshake with %s failed (%s)\n", host.c_str(), why);
            return false;
        }
    }

    // >0 bytes, 0 nothing yet, -1 closed or failed.
    int read(uint8_t* buf, size_t len) {
        const int n = mbedtls_ssl_read(&ssl_, buf, len);
        if (n > 0) return n;
        return n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE ? 0 : -1;
    }
    // Same buffer on a retry (mbedTLS requires it, as OpenSSL does).
    int write(const uint8_t* p, size_t len, bool* want_read) {
        const int n = mbedtls_ssl_write(&ssl_, p, len);
        if (n > 0) return n;
        *want_read = n == MBEDTLS_ERR_SSL_WANT_READ;
        return n == MBEDTLS_ERR_SSL_WANT_READ || n == MBEDTLS_ERR_SSL_WANT_WRITE ? 0 : -1;
    }
    bool pending() { return mbedtls_ssl_get_bytes_avail(&ssl_) > 0; }

private:
    static int entropy(void*, unsigned char* out, size_t len) { return net::secure_random(out, len) ? 0 : -1; }
    static int bio_send(void* ctx, const unsigned char* buf, size_t len) {
        const ssize_t n = ::send(*static_cast<int*>(ctx), buf, len, 0);
        if (n >= 0) return static_cast<int>(n);
        return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_WANT_WRITE : MBEDTLS_ERR_NET_SEND_FAILED;
    }
    static int bio_recv(void* ctx, unsigned char* buf, size_t len) {
        const ssize_t n = ::recv(*static_cast<int*>(ctx), buf, len, 0);
        if (n >= 0) return static_cast<int>(n);  // 0: the server closed
        return errno == EAGAIN || errno == EWOULDBLOCK ? MBEDTLS_ERR_SSL_WANT_READ : MBEDTLS_ERR_NET_RECV_FAILED;
    }

    int fd_ = -1;
    bool active_ = false;
    mbedtls_ssl_context ssl_;
    mbedtls_ssl_config conf_;
    mbedtls_x509_crt ca_;
    mbedtls_ctr_drbg_context drbg_;
};
#else
constexpr size_t kSha1Size = SHA_DIGEST_LENGTH;

std::string base64(const uint8_t* p, size_t n) {
    std::string out(4 * ((n + 2) / 3) + 1, '\0');
    out.resize(static_cast<size_t>(EVP_EncodeBlock(reinterpret_cast<unsigned char*>(&out[0]), p, static_cast<int>(n))));
    return out;
}

void sha1(const std::string& s, uint8_t* out) {
    SHA1(reinterpret_cast<const unsigned char*>(s.data()), s.size(), out);
}

class Tls {
public:
    ~Tls() {
        if (ssl_) SSL_free(ssl_);
        if (ctx_) SSL_CTX_free(ctx_);
    }
    bool active() const { return active_; }

    bool connect(int fd, const std::string& host, Clock::time_point deadline) {
        ctx_ = SSL_CTX_new(TLS_client_method());
        if (!ctx_ || SSL_CTX_set_default_verify_paths(ctx_) != 1) return tls_fail("TLS setup failed");
        SSL_CTX_set_min_proto_version(ctx_, TLS1_2_VERSION);
        SSL_CTX_set_verify(ctx_, SSL_VERIFY_PEER, nullptr);
        ssl_ = SSL_new(ctx_);
        if (!ssl_ || SSL_set_fd(ssl_, fd) != 1 || SSL_set_tlsext_host_name(ssl_, host.c_str()) != 1 ||
            SSL_set1_host(ssl_, host.c_str()) != 1)
            return tls_fail("TLS setup failed");
        for (;;) {
            const int r = SSL_connect(ssl_);
            if (r == 1) return active_ = true;
            const int e = SSL_get_error(ssl_, r);
            if ((e != SSL_ERROR_WANT_READ && e != SSL_ERROR_WANT_WRITE) ||
                !wait_fd(fd, e == SSL_ERROR_WANT_READ ? POLLIN : POLLOUT, ms_left(deadline))) {
                const long v = SSL_get_verify_result(ssl_);
                std::fprintf(stderr, "[INFRA] TLS handshake with %s failed (%s)\n", host.c_str(),
                             v != X509_V_OK ? X509_verify_cert_error_string(v) : "no answer or connection closed");
                return false;
            }
        }
    }

    int read(uint8_t* buf, size_t len) {
        const int n = SSL_read(ssl_, buf, static_cast<int>(len));
        if (n > 0) return n;
        const int e = SSL_get_error(ssl_, n);
        return e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE ? 0 : -1;
    }
    // Same buffer on a retry (OpenSSL requires it); partial writes are off by default.
    int write(const uint8_t* p, size_t len, bool* want_read) {
        const int n = SSL_write(ssl_, p, static_cast<int>(len));
        if (n > 0) return n;
        const int e = SSL_get_error(ssl_, n);
        *want_read = e == SSL_ERROR_WANT_READ;
        return e == SSL_ERROR_WANT_READ || e == SSL_ERROR_WANT_WRITE ? 0 : -1;
    }
    bool pending() { return SSL_pending(ssl_) > 0; }

private:
    SSL_CTX* ctx_ = nullptr;
    SSL* ssl_ = nullptr;
    bool active_ = false;
};
#endif

class PosixWsTransport : public Transport {
public:
    ~PosixWsTransport() override {
        close();
        if (fd_ >= 0) psp_sock_close(fd_);
    }

    bool open(const Address& a, int timeout_ms) override {
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
#if defined(PSPRECOMP_WS_ANDROID)
        fd_ = a.kind == Address::Wss ? android_tls_socket(a.host, a.port, timeout_ms)
                                     : relay::connect_tcp(a.host, a.port, timeout_ms, "[INFRA]");
        if (fd_ < 0) return false;
#else
        fd_ = relay::connect_tcp(a.host, a.port, timeout_ms, "[INFRA]");
        if (fd_ < 0) return false;
        if (a.kind == Address::Wss && !tls_.connect(fd_, a.host, deadline)) return false;
#endif
        uint8_t nonce[16];
        if (!net::secure_random(nonce, sizeof(nonce))) return fail("no randomness for the WebSocket key");
        const std::string key = base64(nonce, sizeof(nonce));
        const std::string req = "GET " + (a.path.empty() ? std::string("/") : a.path) + " HTTP/1.1\r\nHost: " + a.host +
                                "\r\nUpgrade: websocket\r\nConnection: Upgrade\r\nSec-WebSocket-Key: " + key +
                                "\r\nSec-WebSocket-Version: 13\r\nUser-Agent: psprecomp-infra/1\r\n\r\n";
        if (!write_all(reinterpret_cast<const uint8_t*>(req.data()), req.size(), ms_left(deadline)))
            return fail("upgrade request not sent");
        std::string head;
        size_t end;
        while ((end = head.find("\r\n\r\n")) == std::string::npos) {
            if (head.size() > 8192) return fail("upgrade answer too long");
            uint8_t buf[1024];
            const int n = read_some(buf, sizeof(buf));
            if (n < 0) return fail("closed during the upgrade");
            if (n == 0 && !wait_readable(ms_left(deadline))) return fail("no upgrade answer in time");
            head.append(reinterpret_cast<char*>(buf), static_cast<size_t>(n));
        }
        const std::string magic = key + "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";  // RFC 6455 1.3
        uint8_t sha[kSha1Size];
        sha1(magic, sha);
        std::string lower = head.substr(0, end);
        for (char& c : lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        std::string want = base64(sha, sizeof(sha));
        for (char& c : want) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        if (head.compare(0, 12, "HTTP/1.1 101") != 0 || lower.find("sec-websocket-accept: " + want) == std::string::npos) {
            std::fprintf(stderr, "[INFRA] WebSocket upgrade failed (%s)\n", head.substr(0, head.find("\r\n")).c_str());
            return false;
        }
        dec_.feed(reinterpret_cast<const uint8_t*>(head.data()) + end + 4, head.size() - end - 4);
        return true;
    }

    bool send_frame(const std::vector<uint8_t>& f) override { return send_ws(ws::kBinary, f.data(), f.size()); }

    bool recv(std::vector<uint8_t>* bytes, int timeout_ms) override {
        const size_t before = bytes->size();
        for (;;) {
            if (closed_) return false;
            ws::Msg m;
            while (dec_.next(&m)) {
                if (m.opcode == ws::kBinary) bytes->insert(bytes->end(), m.payload.begin(), m.payload.end());
                else if (m.opcode == ws::kPing) send_ws(ws::kPong, m.payload.data(), m.payload.size());
                else if (m.opcode == ws::kClose) return false;
            }
            if (dec_.bad()) return fail("bad WebSocket frame from the server");
            if (bytes->size() > before) return true;  // messages carry whole frames: the stream stays aligned
            uint8_t buf[16384];
            const int n = read_some(buf, sizeof(buf));
            if (n < 0) return false;
            if (n > 0) { dec_.feed(buf, static_cast<size_t>(n)); continue; }
            if (!wait_readable(timeout_ms)) return !closed_;
            timeout_ms = 0;  // readable now: one more pass, then report what arrived
        }
    }

    void close() override {
        if (closed_.exchange(true) || fd_ < 0) return;
        ::shutdown(fd_, SHUT_RDWR);  // wakes a poll() on another thread
    }

private:
    bool fail(const char* what) { return tls_fail(what); }

    // Bytes read now: >0, 0 when nothing is there yet, -1 when closed or failed.
    int read_some(uint8_t* buf, size_t len) {
        std::lock_guard<std::mutex> l(io_);
        if (!tls_.active()) {
            const ssize_t n = ::recv(fd_, buf, len, 0);
            if (n > 0) return static_cast<int>(n);
            return n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK) ? 0 : -1;
        }
        return tls_.read(buf, len);
    }

    bool wait_readable(int ms) {
        {
            std::lock_guard<std::mutex> l(io_);
            if (tls_.active() && tls_.pending()) return true;
        }
        return wait_fd(fd_, POLLIN, ms) && !closed_;
    }

    bool write_all(const uint8_t* p, size_t len, int timeout_ms) {
        const auto deadline = Clock::now() + std::chrono::milliseconds(timeout_ms);
        while (len > 0) {
            if (closed_) return false;
            int n;
            bool want_read = false;
            {
                std::lock_guard<std::mutex> l(io_);
                if (!tls_.active()) {
                    const ssize_t s = ::send(fd_, p, len, MSG_NOSIGNAL);
                    n = s >= 0 ? static_cast<int>(s) : (errno == EAGAIN || errno == EWOULDBLOCK ? 0 : -1);
                } else {
                    n = tls_.write(p, len, &want_read);
                }
            }
            if (n < 0) return false;
            if (n == 0 && !wait_fd(fd_, want_read ? POLLIN : POLLOUT, ms_left(deadline))) return false;
            p += n;
            len -= static_cast<size_t>(n);
        }
        return true;
    }

    bool send_ws(uint8_t opcode, const uint8_t* p, size_t len) {
        uint8_t mask[4];
        if (!net::secure_random(mask, sizeof(mask))) return false;
        const auto f = ws::encode(opcode, p, len, mask);
        std::lock_guard<std::mutex> l(send_mu_);  // whole frames: the writer thread and a pong never interleave
        return write_all(f.data(), f.size(), 5000);
    }

    int fd_ = -1;
    Tls tls_;
    std::mutex io_, send_mu_;
    std::atomic<bool> closed_{false};
    ws::Decoder dec_;  // reader thread only
};

}  // namespace

std::unique_ptr<Transport> make_posix_ws_transport() {
    // OpenSSL writes with write(): a server that hangs up would kill the game with SIGPIPE instead of an error.
    static const bool sigpipe_ignored = (::signal(SIGPIPE, SIG_IGN), true);
    (void)sigpipe_ignored;
    return std::make_unique<PosixWsTransport>();
}

}  // namespace infra
