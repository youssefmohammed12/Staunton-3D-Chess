// Staunton online - transport layer (Phase A). Thin cross-platform
// socket wrapper feeding an OnlineSession: Winsock2 on Windows,
// BSD sockets elsewhere (the harness loopback test runs the same
// code on Linux). The listener lifecycle follows Brief v3: bind
// once, keep the socket, report the actual bound port.
#pragma once
#include <cstdint>
#include <vector>
#include "online_proto.h"

#ifdef _WIN32
#include <winsock2.h>
typedef SOCKET OnlineSock;
#else
typedef int OnlineSock;
#endif

bool OnlineNetInit();          // WSAStartup on Windows; no-op else
OnlineSock OnlineInvalidSock();

// Bind + listen on an IPv4 port (0 = ephemeral). Returns the
// listening socket or the invalid value; boundPort receives the
// actual port.
OnlineSock OnlineListen(uint16_t port, uint16_t* boundPort);

// Accept one connection, waiting up to timeoutMs.
OnlineSock OnlineAccept(OnlineSock listener, int timeoutMs);

// Connect to an IPv4 address ("127.0.0.1" form) and port.
OnlineSock OnlineConnect(const char* ipv4, uint16_t port, int timeoutMs);

void OnlineCloseSock(OnlineSock s);

// A channel binds a connected socket to a session and moves bytes
// both ways with partial-write/partial-read handling.
struct OnlineChannel {
    OnlineSock sock;
    OnlineSession* session;
    std::vector<uint8_t> pendingOut;
    bool dead = false;

    // Service the channel for up to timeoutMs. Returns false when
    // the channel is finished (session closed or socket error).
    bool Pump(uint64_t nowMs, int timeoutMs);

    // Defined drain for shutdown: keep servicing sends until the
    // session's outbox and the pending buffer are both empty, or
    // the budget runs out. Returns true iff everything queued was
    // handed to the socket. A caller closing a channel with an
    // authoritative message queued Flushes first, so a commit is
    // never silently dropped by shutdown.
    bool Flush(uint64_t nowMs, int budgetMs);
};
