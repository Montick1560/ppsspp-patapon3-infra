#pragma once

#include <atomic>
#include <cstdint>

namespace Montick {
using LineFn = void (*)(void *, const char *, int64_t);
using ChatFn = void (*)(int, const char *, LineFn, void *, int *);
// Published after the game profile is initialized, cleared before reset.
inline std::atomic<ChatFn> chatAPI{nullptr};
}
