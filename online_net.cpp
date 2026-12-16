// Staunton online - transport implementation. See online_net.h.
#include "online_net.h"
#include <cstring>

#ifdef _WIN32
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

bool OnlineNetInit() {
#ifdef _WIN32
    WSADATA wsa;
    return WSAStartup(MAKEWORD(2, 2), &wsa) == 0;
#else
    return true;
#endif
}

OnlineSock OnlineInvalidSock() {
#ifdef _WIN32
    return INVALID_SOCKET;
#else
    return -1;
#endif
}

static bool SockValid(OnlineSock s) { return s != OnlineInvalidSock(); }

static void SetNonBlocking(OnlineSock s, bool on) {
#ifdef _WIN32
    u_long mode = on ? 1 : 0;
    ioctlsocket(s, FIONBIO, &mode);
#else
    int flags = fcntl(s, F_GETFL, 0);
    fcntl(s, F_SETFL, on ? (flags | O_NONBLOCK) : (flags & ~O_NONBLOCK));
#endif
}

OnlineSock OnlineListen(uint16_t port, uint16_t* boundPort) {
    OnlineSock s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (!SockValid(s)) return OnlineInvalidSock();
#ifdef _WIN32
    // Exclusive bind (Batch 1A review): stale-mapping adoption
    // infers "no live Staunton host owns this port" from a
    // successful bind, so the bind must actually exclude
    // another socket - including one asking for SO_REUSEADDR.
    {
        BOOL excl = TRUE;
        if (setsockopt(s, SOL_SOCKET, SO_EXCLUSIVEADDRUSE,
                       (const char*)&excl, sizeof excl) != 0) {
            // Exclusivity not established: the stale-adoption
            // inference would be unsound, so do not listen.
            OnlineCloseSock(s);
            return OnlineInvalidSock();
        }
    }
#endif
#ifndef _WIN32
    // Linux harness: allow rebinding a port in TIME_WAIT. The
    // Windows build keeps SO_EXCLUSIVEADDRUSE above; the
    // stale-mapping inference is a Windows-host concern.
    { int reuse = 1;
      setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof reuse); }
#endif
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(port);
    if (bind(s, (sockaddr*)&addr, sizeof addr) != 0 || listen(s, 4) != 0) {
        OnlineCloseSock(s);
        return OnlineInvalidSock();
    }
    if (boundPort) {
        sockaddr_in got{};
#ifdef _WIN32
        int gl = sizeof got;
#else
        socklen_t gl = sizeof got;
#endif
        if (getsockname(s, (sockaddr*)&got, &gl) == 0)
            *boundPort = ntohs(got.sin_port);
    }
    return s;
}

OnlineSock OnlineAccept(OnlineSock listener, int timeoutMs) {
    fd_set rf;
    FD_ZERO(&rf);
    FD_SET(listener, &rf);
    timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
    if (select(int(listener) + 1, &rf, nullptr, nullptr, &tv) <= 0)
        return OnlineInvalidSock();
    OnlineSock c = accept(listener, nullptr, nullptr);
    return c;
}

OnlineSock OnlineConnect(const char* ipv4, uint16_t port, int timeoutMs) {
    OnlineSock s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (!SockValid(s)) return OnlineInvalidSock();
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    if (inet_pton(AF_INET, ipv4, &addr.sin_addr) != 1) {
        OnlineCloseSock(s);
        return OnlineInvalidSock();
    }
    SetNonBlocking(s, true);
    int rc = connect(s, (sockaddr*)&addr, sizeof addr);
#ifdef _WIN32
    if (rc != 0 && WSAGetLastError() != WSAEWOULDBLOCK) {
        OnlineCloseSock(s);
        return OnlineInvalidSock();
    }
#else
    if (rc != 0 && errno != EINPROGRESS) {
        OnlineCloseSock(s);
        return OnlineInvalidSock();
    }
#endif
    if (rc != 0) {
        fd_set wf;
        FD_ZERO(&wf);
        FD_SET(s, &wf);
        timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
        if (select(int(s) + 1, nullptr, &wf, nullptr, &tv) <= 0) {
            OnlineCloseSock(s);
            return OnlineInvalidSock();
        }
        int err = 0;
#ifdef _WIN32
        int el = sizeof err;
#else
        socklen_t el = sizeof err;
#endif
        if (getsockopt(s, SOL_SOCKET, SO_ERROR, (char*)&err, &el) != 0 || err != 0) {
            OnlineCloseSock(s);
            return OnlineInvalidSock();
        }
    }
    SetNonBlocking(s, false);
    return s;
}

void OnlineCloseSock(OnlineSock s) {
    if (!SockValid(s)) return;
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
}

bool OnlineChannel::Flush(uint64_t nowMs, int budgetMs) {
    const int step = 10;
    for (int waited = 0;; waited += step) {
        if (pendingOut.empty() && session->OutboxEmpty()) return true;
        if (waited >= budgetMs) return false;
        if (!Pump(nowMs, step))  // session closed mid-drain
            return pendingOut.empty() && session->OutboxEmpty();
    }
}

bool OnlineChannel::Pump(uint64_t nowMs, int timeoutMs) {
    if (dead || !SockValid(sock)) { dead = true; return false; }
    // collect anything the session wants sent
    std::vector<uint8_t> out = session->TakeOutbox();
    pendingOut.insert(pendingOut.end(), out.begin(), out.end());

    fd_set rf, wf;
    FD_ZERO(&rf);
    FD_ZERO(&wf);
    FD_SET(sock, &rf);
    if (!pendingOut.empty()) FD_SET(sock, &wf);
    timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
    int n = select(int(sock) + 1, &rf, &wf, nullptr, &tv);
    if (n < 0) { dead = true; return false; }

    if (n > 0 && FD_ISSET(sock, &wf) && !pendingOut.empty()) {
        int sent = send(sock, (const char*)pendingOut.data(),
                        int(pendingOut.size()), 0);
        if (sent < 0) {
#ifdef _WIN32
            if (WSAGetLastError() != WSAEWOULDBLOCK) { dead = true; return false; }
#else
            if (errno != EAGAIN && errno != EWOULDBLOCK) { dead = true; return false; }
#endif
        } else if (sent > 0) {
            pendingOut.erase(pendingOut.begin(), pendingOut.begin() + sent);
        }
    }
    if (n > 0 && FD_ISSET(sock, &rf)) {
        uint8_t buf[8192];
        int got = recv(sock, (char*)buf, sizeof buf, 0);
        if (got == 0) { dead = true; return false; }  // peer closed
        if (got < 0) {
#ifdef _WIN32
            if (WSAGetLastError() != WSAEWOULDBLOCK) { dead = true; return false; }
#else
            if (errno != EAGAIN && errno != EWOULDBLOCK) { dead = true; return false; }
#endif
        } else {
            if (!session->Feed(buf, size_t(got), nowMs)) {
                // session closed; still flush a queued BYE if any
                std::vector<uint8_t> tail = session->TakeOutbox();
                if (!tail.empty())
                    send(sock, (const char*)tail.data(), int(tail.size()), 0);
                dead = true;
                return false;
            }
        }
    }
    return !session->IsClosed();
}
