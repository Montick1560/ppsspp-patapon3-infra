#include "net/secure_random.h"
#include <stdlib.h>

namespace net {
// Bionic exposes arc4random_buf on all supported APIs, getentropy only from API 28.
bool secure_random(uint8_t *out, size_t len) {
    if (len)
        arc4random_buf(out, len);
    return true;
}
}
