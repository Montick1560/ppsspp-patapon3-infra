#pragma once
// WebSocket (ws:// and wss://) transport for the infrastructure client off Windows: OpenSSL + net/ws_frame.
#include <memory>

#include "net/infra_client.h"

namespace infra {
std::unique_ptr<Transport> make_posix_ws_transport();
}  // namespace infra
