// net/stun_auth.h: the hashes of the STUN long-term credential mechanism (RFC 5389 15.4) for TURN: MD5 for the key,
// HMAC-SHA1 for MESSAGE-INTEGRITY. Portable, no dependency. Not for anything else: MD5 and SHA-1 are broken as
// general hashes; here they only authenticate TURN control messages, as the RFC requires.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>

namespace stun {

std::array<uint8_t, 16> md5(const uint8_t* data, size_t len);
std::array<uint8_t, 20> sha1(const uint8_t* data, size_t len);
std::array<uint8_t, 20> hmac_sha1(const uint8_t* key, size_t klen, const uint8_t* msg, size_t mlen);
// MD5(user ":" realm ":" pass); the strings are used as given (the supplied values are ASCII, so SASLprep changes nothing).
std::array<uint8_t, 16> long_term_key(const std::string& user, const std::string& realm, const std::string& pass);

}  // namespace stun
