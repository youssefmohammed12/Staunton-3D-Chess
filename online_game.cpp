// Staunton online - game integration manager. See online_game.h.
#include "online_game.h"
#include "online_proto.h"
#include "online_net.h"
#include "online_crypto.h"
#include "online_engine.h"
#include "Staunton.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <string>
#include <vector>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <bcrypt.h>
#pragma comment(lib, "bcrypt.lib")
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

const char* const kOnlineTcNames[] = {"No clock", "10+0", "15+10", "30+0"};
static_assert((int)(sizeof(kOnlineTcNames) / sizeof(kOnlineTcNames[0])) == ONLINE_TC_COUNT,
              "kOnlineTcNames must hold exactly ONLINE_TC_COUNT entries");
// Online TC identity -> local TC identity (engine.cpp), with the
// one base-clock override the local table cannot express: 30+0
// reuses 10+0's row for its zero increment and overrides the
// base clocks after Restart. Every other choice derives its
// base from TC_LIST via this mapping (the old kOnlineBaseSec
// mirror is deleted - one less table to drift).
struct OnlineTcDef { TcId localTc; float baseOverrideSec; }; // baseOverrideSec 0 = derive from TC_LIST[localTc].base
static const OnlineTcDef kOnlineTcDefs[] = {
    {TC_NO_CLOCK, 0.0f}, {TC_10_0, 0.0f}, {TC_15_10, 0.0f}, {TC_10_0, 1800.0f}
};
static_assert((int)(sizeof(kOnlineTcDefs) / sizeof(kOnlineTcDefs[0])) == ONLINE_TC_COUNT,
              "kOnlineTcDefs must hold exactly ONLINE_TC_COUNT entries");

OnlineGameState gOnline;

// Batch 1B mutation firewall allowance (see online_game.h).
// Implementation-private: only this file's authoritative
// operations (setup, commits, SYNC reconstruction) may open it.
static int gInternalMutationDepth = 0;
struct OnlineInternalMutation {
    OnlineInternalMutation() { gInternalMutationDepth++; }
    ~OnlineInternalMutation() { gInternalMutationDepth--; }
    OnlineInternalMutation(const OnlineInternalMutation&) = delete;
    OnlineInternalMutation& operator=(const OnlineInternalMutation&) = delete;
};

// ------------------------------------------------------------------
static bool GameRng(uint8_t* dst, size_t len) {
#ifdef _WIN32
    return BCRYPT_SUCCESS(BCryptGenRandom(nullptr, dst, ULONG(len),
                                          BCRYPT_USE_SYSTEM_PREFERRED_RNG));
#else
    FILE* f = fopen("/dev/urandom", "rb");
    if (!f) return false;
    bool ok = fread(dst, 1, len, f) == len;
    fclose(f);
    return ok;
#endif
}

// ------------------------------------------------------------------
// Connect code: "IP:PORT#BASE64URL" (secret is 32 bytes -> 43 chars)
static const char kB64[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
static std::string B64UrlEncode(const uint8_t* data, size_t len) {
    std::string out;
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = uint32_t(data[i]) << 16;
        int rem = int(len - i);
        if (rem > 1) v |= uint32_t(data[i + 1]) << 8;
        if (rem > 2) v |= data[i + 2];
        out += kB64[(v >> 18) & 63];
        out += kB64[(v >> 12) & 63];
        if (rem > 1) out += kB64[(v >> 6) & 63];
        if (rem > 2) out += kB64[v & 63];
    }
    return out;
}
static bool B64UrlDecode(const std::string& s, std::vector<uint8_t>& out) {
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '-') return 62;
        if (c == '_') return 63;
        return -1;
    };
    out.clear();
    uint32_t acc = 0;
    int bits = 0;
    for (char c : s) {
        int v = val(c);
        if (v < 0) return false;
        acc = (acc << 6) | uint32_t(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out.push_back(uint8_t(acc >> bits));
        }
    }
    return true;
}

struct ParsedCode { std::string ip; int port; uint8_t secret[32]; };
static bool ParseCode(const std::string& code, ParsedCode& out) {
    size_t hash = code.rfind('#');
    size_t colon = code.rfind(':');
    if (hash == std::string::npos || colon == std::string::npos || colon > hash) return false;
    out.ip = code.substr(0, colon);
    std::string portStr = code.substr(colon + 1, hash - colon - 1);
    std::string secStr = code.substr(hash + 1);
    if (out.ip.empty() || portStr.empty() || secStr.size() != 43) return false;
    // dotted IPv4 only
    int dots = 0;
    for (char c : out.ip) {
        if (c == '.') dots++;
        else if (!isdigit((unsigned char)c)) return false;
    }
    if (dots != 3) return false;
    long p = strtol(portStr.c_str(), nullptr, 10);
    if (p < 1024 || p > 65535) return false;
    out.port = int(p);
    std::vector<uint8_t> sec;
    if (!B64UrlDecode(secStr, sec) || sec.size() != 32) {
        if (!sec.empty()) CryptoBurn(sec.data(), sec.size());
        return false;
    }
    memcpy(out.secret, sec.data(), 32);
    CryptoBurn(sec.data(), sec.size());
    return true;
}

// ------------------------------------------------------------------
// UPnP: minimal SSDP + SOAP client for the three actions the game
// needs. Deliberately dependency-free; every step is timeout-
// bounded and any failure simply means "no mapping" - hosting
// continues on the LAN address and the UI says so.
namespace upnp {

static std::string LocalIp() {
#ifdef _WIN32
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#else
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#endif
    if (s == OnlineInvalidSock()) return "127.0.0.1";
    sockaddr_in dst{};
    dst.sin_family = AF_INET;
    dst.sin_port = htons(53);
    dst.sin_addr.s_addr = inet_addr("8.8.8.8");
    std::string ip = "127.0.0.1";
    if (connect(s, (sockaddr*)&dst, sizeof dst) == 0) {
        sockaddr_in local{};
#ifdef _WIN32
        int len = sizeof local;
#else
        socklen_t len = sizeof local;
#endif
        if (getsockname(s, (sockaddr*)&local, &len) == 0)
            ip = inet_ntoa(local.sin_addr);
    }
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
    return ip;
}

static bool ParseUrl(const std::string& url, std::string& host, int& port, std::string& path) {
    if (url.compare(0, 7, "http://") != 0) return false;
    size_t slash = url.find('/', 7);
    std::string authority = url.substr(7, slash == std::string::npos ? std::string::npos : slash - 7);
    path = slash == std::string::npos ? "/" : url.substr(slash);
    size_t colon = authority.rfind(':');
    if (colon != std::string::npos) {
        host = authority.substr(0, colon);
        // Strict port parse (audit A6): the URL comes from the
        // router, so atoi's wrap-on-overflow could turn a
        // garbled port into a different valid-looking one.
        const char* p = authority.c_str() + colon + 1;
        char* end = nullptr;
        long v = strtol(p, &end, 10);
        if (end == p || *end != '\0' || v < 1 || v > 65535) return false;
        port = int(v);
    } else {
        host = authority;
        port = 80;
    }
    return !host.empty();
}

// One small HTTP request/response over a fresh TCP connection.
static bool Http(const std::string& host, int port, const std::string& request,
                 std::string& response, int timeoutMs) {
    OnlineSock s = OnlineConnect(host.c_str(), uint16_t(port), timeoutMs);
    if (s == OnlineInvalidSock()) return false;
    bool ok = false;
#ifdef _WIN32
    DWORD tv = DWORD(timeoutMs);
    if (setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tv,
                   sizeof tv) != 0 ||
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, (const char*)&tv,
                   sizeof tv) != 0) {
        OnlineCloseSock(s);
        return false;  // timeout not established: do not block
    }
    ok = send(s, request.data(), int(request.size()), 0) == int(request.size());
#else
    timeval tv{timeoutMs / 1000, (timeoutMs % 1000) * 1000};
    if (setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv) != 0 ||
        setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv) != 0) {
        OnlineCloseSock(s);
        return false;  // timeout not established: do not block
    }
    ok = send(s, request.data(), request.size(), 0) == (ssize_t)request.size();
#endif
    if (ok) {
        char buf[4096];
        for (;;) {
#ifdef _WIN32
            int n = recv(s, buf, sizeof buf, 0);
#else
            ssize_t n = recv(s, buf, sizeof buf, 0);
#endif
            if (n <= 0) break;
            response.append(buf, size_t(n));
            if (response.size() > 262144) break;
        }
        ok = !response.empty();
    }
    OnlineCloseSock(s);
    return ok;
}

static std::string XmlTag(const std::string& xml, const std::string& tag) {
    std::string open = "<" + tag + ">", close = "</" + tag + ">";
    size_t a = xml.find(open), b = xml.find(close);
    if (a == std::string::npos || b == std::string::npos || b < a) return "";
    return xml.substr(a + open.size(), b - a - open.size());
}

static bool DiscoverControlUrl(std::string& controlUrl, std::string& serviceType) {
#ifdef _WIN32
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#else
    int s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
#endif
    if (s == OnlineInvalidSock()) return false;
#ifdef _WIN32
    DWORD tvWin = 900;
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, (const char*)&tvWin, sizeof tvWin);
#else
    timeval tv{0, 900000};
    setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof tv);
    setsockopt(s, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof tv);
#endif
    sockaddr_in mcast{};
    mcast.sin_family = AF_INET;
    mcast.sin_port = htons(1900);
    mcast.sin_addr.s_addr = inet_addr("239.255.255.250");
    const char* search =
        "M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\n"
        "MAN: \"ssdp:discover\"\r\nMX: 1\r\n"
        "ST: urn:schemas-upnp-org:device:InternetGatewayDevice:1\r\n\r\n";
    sendto(s, search, int(strlen(search)), 0, (sockaddr*)&mcast, sizeof mcast);
    std::string location;
    char buf[2048];
    for (int i = 0; i < 3 && location.empty(); i++) {
#ifdef _WIN32
        int n = recv(s, buf, sizeof buf - 1, 0);
#else
        ssize_t n = recv(s, buf, sizeof buf - 1, 0);
#endif
        if (n <= 0) continue;
        std::string resp(buf, size_t(n));
        for (size_t k = 0; k + 9 <= resp.size(); k++) {
            std::string head = resp.substr(k, 9);
            for (char& c : head) c = char(toupper((unsigned char)c));
            if (head == "LOCATION:") {
                size_t a = resp.find_first_not_of(" ", k + 9);
                size_t b = resp.find_first_of("\r\n", a);
                if (a != std::string::npos && b != std::string::npos)
                    location = resp.substr(a, b - a);
                break;
            }
        }
    }
#ifdef _WIN32
    closesocket(s);
#else
    close(s);
#endif
    if (location.empty()) return false;
    std::string host, path;
    int port;
    if (!ParseUrl(location, host, port, path)) return false;
    std::string req = "GET " + path + " HTTP/1.1\r\nHost: " + host + "\r\nConnection: close\r\n\r\n";
    std::string desc;
    if (!Http(host, port, req, desc, 1500)) return false;
    // find the WANIPConnection (or WANPPPConnection) service block
    const char* types[2] = {"urn:schemas-upnp-org:service:WANIPConnection:1",
                            "urn:schemas-upnp-org:service:WANPPPConnection:1"};
    for (int t = 0; t < 2; t++) {
        size_t at = desc.find(types[t]);
        if (at == std::string::npos) continue;
        size_t blockEnd = desc.find("</service>", at);
        std::string block = desc.substr(at, blockEnd == std::string::npos ? std::string::npos : blockEnd - at);
        std::string rel = XmlTag(block, "controlURL");
        if (rel.empty()) continue;
        serviceType = types[t];
        if (rel.compare(0, 7, "http://") == 0) { controlUrl = rel; return true; }
        if (rel[0] != '/') rel = "/" + rel;
        controlUrl = "http://" + host + ":" + std::to_string(port) + rel;
        return true;
    }
    return false;
}

// Three distinguishable SOAP outcomes (Round 6 review): a
// bare bool cannot tell "the router answered with a fault"
// from "the router could not be reached", and ownership
// decisions depend on the difference.
enum class SoapOutcome { Ok, Fault, Fail };

static SoapOutcome SoapCall(const std::string& controlUrl, const std::string& serviceType,
                            const std::string& action, const std::string& args,
                            std::string& outBody, int& faultCode) {
    faultCode = 0;
    std::string host, path;
    int port;
    if (!ParseUrl(controlUrl, host, port, path)) return SoapOutcome::Fail;
    std::string body = "<?xml version=\"1.0\"?>\r\n"
        "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
        "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
        "<s:Body><u:" + action + " xmlns:u=\"" + serviceType + "\">" + args +
        "</u:" + action + "></s:Body></s:Envelope>";
    std::string req = "POST " + path + " HTTP/1.1\r\nHost: " + host + ":" + std::to_string(port) +
        "\r\nContent-Type: text/xml; charset=\"utf-8\"\r\n"
        "SOAPAction: \"" + serviceType + "#" + action + "\"\r\n"
        "Content-Length: " + std::to_string(body.size()) + "\r\nConnection: close\r\n\r\n" + body;
    std::string resp;
    if (!Http(host, port, req, resp, 2000)) return SoapOutcome::Fail;
    outBody = resp;
    if (resp.find("200 OK") != std::string::npos) return SoapOutcome::Ok;
    std::string code = XmlTag(resp, "errorCode");
    if (!code.empty()) {
        faultCode = atoi(code.c_str());
        return SoapOutcome::Fault;
    }
    return SoapOutcome::Fail;
}

static bool Soap(const std::string& controlUrl, const std::string& serviceType,
                 const std::string& action, const std::string& args, std::string& outBody) {
    int faultCode = 0;
    return SoapCall(controlUrl, serviceType, action, args, outBody, faultCode) ==
           SoapOutcome::Ok;
}

struct Mapping {
    bool active = false;
    std::string controlUrl, serviceType;
    int externalPort = 0;
    // What the mapping forwards TO, recorded at creation: the
    // ownership identity re-verified before any deletion
    // (Round 5 review - a successful AddPortMapping alone does
    // not prove the entry did not already exist).
    std::string internalClient;
    int internalPort = 0;
    // Finite lease (Batch 1A): the mapping expires on its own
    // if the process dies without teardown - a permanent
    // (lease 0) forward must never be the crash outcome.
    // leaseSeconds 0 means the remaining lease is unknown
    // (a claimed stale entry not yet re-adopted); Staunton
    // never creates a permanent mapping (owner policy).
    int leaseSeconds = 0;
    uint64_t renewAtMs = 0;  // next renewal, on the poll clock
    // Pending cleanup: the session ended but removal could
    // not be confirmed. Retried with backoff while the app
    // runs; NEVER renewed (renewing an abandoned mapping
    // would defeat the finite lease - 1A review, blocker 1).
    bool pendingCleanup = false;
    uint64_t nextRetryMs = 0;
    uint64_t retryBackoffMs = 30000;
    // Session-unique marker placed in the entry's description
    // at creation (Round 6 review): client+port alone do not
    // uniquely identify OUR entry - another application could
    // forward to the same machine and port - so deletion also
    // requires this marker to match.
    std::string description;
    // Ambiguous re-adoption (lost response): the entry may
    // still carry the stale marker (description) or may have
    // taken this session's (altDescription). Ownership checks
    // accept either until a query resolves which is present.
    std::string altDescription;
    bool lostFlag = false;  // renewal found it replaced/disabled
    bool lostReported = false;   // the loss was surfaced; a later
    bool restoredFlag = false;   // verified renewal restores it (1B)
};
static Mapping gMapping;

bool ParseSpecificMappingEntry(const std::string& body,
                               std::string& clientOut, int& portOut,
                               std::string& descOut, bool* enabledOut) {
    clientOut = XmlTag(body, "NewInternalClient");
    std::string p = XmlTag(body, "NewInternalPort");
    descOut = XmlTag(body, "NewPortMappingDescription");
    if (enabledOut) {
        // A disabled entry forwards nothing, whatever its
        // client/port/description say (1A review).
        std::string e = XmlTag(body, "NewEnabled");
        *enabledOut = (e == "1" || e == "true");
    }
    if (clientOut.empty() || p.empty()) return false;
    portOut = atoi(p.c_str());
    return portOut > 0;
}

MappingQuery ClassifySpecificEntry(bool answered, bool ok, int faultCode,
                                   const std::string& body,
                                   std::string& clientOut, int& portOut,
                                   std::string& descOut, bool* enabledOut) {
    if (!answered) return MappingQuery::Unknown;
    if (ok)
        return ParseSpecificMappingEntry(body, clientOut, portOut, descOut,
                                         enabledOut)
                   ? MappingQuery::Found
                   : MappingQuery::Unknown;
    // NotFound is claimed ONLY for the recognised UPnP fault
    // 714 (NoSuchEntryInArray). Any other fault, and any
    // unrecognisable response, is Unknown - never evidence
    // that the port is free or the entry is gone.
    if (faultCode == 714) return MappingQuery::NotFound;
    return MappingQuery::Unknown;
}

static MappingQuery QuerySpecificMapping(const std::string& controlUrl,
                                         const std::string& serviceType,
                                         int externalPort,
                                         std::string& clientOut, int& portOut,
                                         std::string& descOut,
                                         bool* enabledOut = nullptr) {
    char args[256];
    snprintf(args, sizeof args,
             "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort>"
             "<NewProtocol>TCP</NewProtocol>", externalPort);
    std::string body;
    int faultCode = 0;
    SoapOutcome oc = SoapCall(controlUrl, serviceType,
                              "GetSpecificPortMappingEntry", args, body, faultCode);
    return ClassifySpecificEntry(oc != SoapOutcome::Fail,
                                 oc == SoapOutcome::Ok, faultCode, body,
                                 clientOut, portOut, descOut, enabledOut);
}

// Our ownership marker format: "Staunton-" + the 128-bit
// session ID as 32 hex characters. Anything else with the
// prefix is not provably ours (1A review).
static bool IsStauntonMarker(const std::string& desc) {
    if (desc.size() != 9 + 32) return false;
    if (desc.compare(0, 9, "Staunton-") != 0) return false;
    for (size_t i = 9; i < desc.size(); i++) {
        char c = desc[i];
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return false;
    }
    return true;
}

// One AddPortMapping request. Shared by creation, stale
// re-adoption and renewal so the argument shape lives once.
static SoapOutcome AddWithLease(const std::string& controlUrl,
                                const std::string& serviceType,
                                int externalPort, int internalPort,
                                const std::string& internalClient,
                                const std::string& marker, int lease,
                                int& faultOut) {
    char args[640];
    snprintf(args, sizeof args,
             "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort>"
             "<NewProtocol>TCP</NewProtocol><NewInternalPort>%d</NewInternalPort>"
             "<NewInternalClient>%s</NewInternalClient><NewEnabled>1</NewEnabled>"
             "<NewPortMappingDescription>%s</NewPortMappingDescription>"
             "<NewLeaseDuration>%d</NewLeaseDuration>",
             externalPort, internalPort, internalClient.c_str(),
             marker.c_str(), lease);
    std::string body;
    faultOut = 0;
    return SoapCall(controlUrl, serviceType, "AddPortMapping", args, body,
                    faultOut);
}

static const int kLeaseSeconds = 3600;

// Ownership match against the recorded marker(s). Empty
// strings never match: a router response omitting the
// description must not "match" an empty altDescription
// (1A review round 3, blocker).
static bool MatchesRecordedDescription(const std::string& desc) {
    return (!gMapping.description.empty() &&
            desc == gMapping.description) ||
           (!gMapping.altDescription.empty() &&
            desc == gMapping.altDescription);
}

bool RemoveMapping();  // defined below; AddMapping resolves
                       // an outstanding record through it

// Ensures a forwarding for (port -> this machine) exists.
// ownedOut is set only when THIS call created the entry and
// recorded it for later verified deletion; a pre-existing entry
// that already forwards to us is used but never claimed, and an
// entry owned by another client is never overwritten. When the
// pre-check cannot determine whether an entry exists (Unknown),
// nothing is added: the port's state was not established.
bool AddMapping(int port, std::string& externalIp, bool& ownedOut,
                const std::string& marker) {
    ownedOut = false;
    // Never overwrite an outstanding ownership record
    // (Round 7 review): a record retained after an
    // unverifiable or failed removal must be resolved before
    // a new mapping may be recorded - otherwise the original
    // entry becomes untracked and its teardown retries stop.
    // This early guard refuses before discovery; the
    // creation core enforces the same invariant at the
    // record-writing boundary itself.
    if (gMapping.active && !RemoveMapping()) return false;
    std::string controlUrl, serviceType;
    if (!DiscoverControlUrl(controlUrl, serviceType)) return false;
    std::string body;
    if (!Soap(controlUrl, serviceType, "GetExternalIPAddress", "", body)) return false;
    externalIp = XmlTag(body, "NewExternalIPAddress");
    if (externalIp.empty()) return false;
    return AddMappingAt(controlUrl, serviceType, port, ownedOut, marker);
}

// The creation core, against an already-discovered control
// URL (exposed for the suite's fake-router regression test).
bool AddMappingAt(const std::string& controlUrl, const std::string& serviceType,
                  int port, bool& ownedOut, const std::string& marker) {
    ownedOut = false;
    // The invariant is enforced HERE, at the record-writing
    // boundary (Round 9 review): this core is the record's
    // only writer besides RemoveMapping, and it refuses to
    // overwrite an unresolved record no matter who calls it -
    // production path or test seam alike.
    if (gMapping.active && !RemoveMapping()) return false;
    std::string local = LocalIp();
    std::string curClient, curDesc;
    int curPort = 0;
    bool curEnabled = false;
    MappingQuery q = QuerySpecificMapping(controlUrl, serviceType, port,
                                          curClient, curPort, curDesc,
                                          &curEnabled);
    if (q == MappingQuery::Found) {
        if (curClient != local || curPort != port)
            return false;  // someone else's entry: never claim it
        if (!IsStauntonMarker(curDesc)) {
            // A foreign entry forwarding to us: used while it
            // is enabled, never claimed; a disabled one
            // forwards nothing and is not a usable mapping.
            return curEnabled;
        }
        // Ours: a stale entry from a crashed or window-closed
        // earlier session (Batch 1A, M2). Safe to adopt
        // because HostBegin binds the listener before mapping:
        // holding the port proves no live Staunton host owns
        // this entry. Re-adopt it under THIS session's marker
        // with a fresh finite lease (1A review): the stale
        // entry's remaining lease is unknown and could lapse
        // mid-session, and a disabled stale entry must be
        // re-enabled. AddPortMapping overwriting our own
        // same-client entry is the spec's renewal operation.
        gMapping.active = true;
        gMapping.controlUrl = controlUrl;
        gMapping.serviceType = serviceType;
        gMapping.externalPort = port;
        gMapping.internalClient = local;
        gMapping.internalPort = port;
        gMapping.description = curDesc;  // until re-adoption lands
        gMapping.leaseSeconds = 0;
        gMapping.renewAtMs = 0;
        gMapping.pendingCleanup = false;
        gMapping.altDescription.clear();
        int faultCode = 0;
        SoapOutcome oc = AddWithLease(controlUrl, serviceType, port, port,
                                      local, marker, kLeaseSeconds,
                                      faultCode);
        // 725 on re-adoption: keep the claim (teardown still
        // deletes the stale entry) but never re-create it as
        // a permanent forward under the new marker.
        int leaseUsed = kLeaseSeconds;
        if (oc == SoapOutcome::Ok) {
            gMapping.description = marker;
            gMapping.altDescription.clear();
            gMapping.leaseSeconds = leaseUsed;
            gMapping.renewAtMs = 0;
            ownedOut = true;
            return true;
        }
        // Re-adoption did not provably succeed (1A review
        // round 2): an enabled stale entry is not proof. The
        // claimed record stays for teardown deletion; on an
        // ambiguous lost response either marker may be on the
        // router, so both are recorded for resolution.
        if (oc == SoapOutcome::Fail) {
            gMapping.altDescription = marker;
            gMapping.leaseSeconds = leaseUsed;
            // Resolve promptly on the first poll tick, not at
            // half-life: if the old marker remained, its
            // remaining lease is unknown (round 3).
            gMapping.renewAtMs = 1;
        }
        return false;
    }
    if (q == MappingQuery::Unknown)
        return false;      // port state not established: do not add
    // NotFound: the slot is provably free. Record ownership
    // PROVISIONALLY, before the creation request (Round 8
    // review): if the router applies the mapping but the
    // response is lost, the record must already exist so
    // teardown can resolve it - the record alone authorises
    // no deletion; RemoveMapping still verifies target and
    // marker first.
    gMapping.active = true;
    gMapping.controlUrl = controlUrl;
    gMapping.serviceType = serviceType;
    gMapping.externalPort = port;
    gMapping.internalClient = local;
    gMapping.internalPort = port;
    gMapping.description = marker;
    gMapping.pendingCleanup = false;
    gMapping.altDescription.clear();
    // Finite lease (Batch 1A): if the process dies without
    // teardown the forward expires by itself instead of
    // staying on the router forever. Renewed from OnlinePoll
    // at half-life. Permanent-only routers (fault 725) are
    // refused: manual forwarding instead (owner policy).
    int faultCode = 0;
    SoapOutcome oc = AddWithLease(controlUrl, serviceType, port, port,
                                  local, marker, kLeaseSeconds, faultCode);
    if (oc == SoapOutcome::Fault) {
        // The router explicitly refused: nothing was created.
        // Fault 725 (permanent leases only) lands here too, by
        // owner policy (10 Dec 2026): Staunton never creates a
        // permanent automatic forward - the player forwards by
        // hand instead, and the status guidance says so.
        gMapping.active = false;
        return false;
    }
    int leaseUsed = kLeaseSeconds;
    if (oc == SoapOutcome::Fail) {
        // Ambiguous: the mapping may exist with our marker.
        // Keep the provisional record (with the lease it would
        // carry) for teardown/renewal to resolve, but do not
        // report a usable mapping or established ownership.
        gMapping.leaseSeconds = leaseUsed;
        gMapping.renewAtMs = 0;
        return false;
    }
    gMapping.leaseSeconds = leaseUsed;
    gMapping.renewAtMs = 0;  // set on the first poll tick
    ownedOut = true;
    return true;
}

bool MappingRecordActive() { return gMapping.active; }

// Teardown could not confirm removal: the record becomes
// pending cleanup - retried for removal, never renewed.
bool ConsumeMappingLost() {
    bool f = gMapping.lostFlag;
    gMapping.lostFlag = false;
    if (f) gMapping.lostReported = true;
    return f;
}

bool ConsumeMappingRestored() {
    bool f = gMapping.restoredFlag;
    gMapping.restoredFlag = false;
    return f;
}

void MarkPendingCleanup() {
    if (!gMapping.active) return;
    gMapping.pendingCleanup = true;
    gMapping.nextRetryMs = 0;      // scheduled on the next poll
    gMapping.retryBackoffMs = 30000;
}

// Deletes the mapping this session created - and only that
// one. Deletion is attempted only when the verification query
// PROVES the current entry is still ours (target and marker
// match). Unknown query state means no deletion at all and
// the record is retained for a later retry; NotFound clears
// the record (nothing remains); a verified entry that no
// longer matches is not ours and is never touched.
// Accuracy note: the verification is BEST-EFFORT, not atomic.
// UPnP offers no conditional delete - DeletePortMapping is
// keyed by external port and protocol alone - so an entry
// replaced by another router client in the window between
// the verification query and the delete request could still
// be removed by that delete. The marker check narrows the
// exposure to that race window; UPnP cannot close it.
bool RemoveMapping() {
    if (!gMapping.active) return true;
    std::string curClient, curDesc;
    int curPort = 0;
    MappingQuery q = QuerySpecificMapping(gMapping.controlUrl,
                                          gMapping.serviceType,
                                          gMapping.externalPort,
                                          curClient, curPort, curDesc);
    if (q == MappingQuery::NotFound) {
        gMapping.active = false;  // the entry is already gone
        gMapping.pendingCleanup = false;
        gMapping.altDescription.clear();
        return true;
    }
    if (q == MappingQuery::Unknown)
        return false;  // ownership not established: do not
                       // delete; record retained for retry
    if (curClient != gMapping.internalClient ||
        curPort != gMapping.internalPort ||
        !MatchesRecordedDescription(curDesc)) {
        // The entry at our external port is not provably the
        // one we created (replaced, or the router does not
        // return our marker): never delete it.
        gMapping.active = false;
        gMapping.pendingCleanup = false;
        gMapping.altDescription.clear();
        return true;
    }
    char args[256];
    snprintf(args, sizeof args,
             "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort>"
             "<NewProtocol>TCP</NewProtocol>", gMapping.externalPort);
    std::string body;
    if (!Soap(gMapping.controlUrl, gMapping.serviceType,
              "DeletePortMapping", args, body))
        return false;  // record retained: retried at shutdown
                       // and at the next session teardown
    gMapping.active = false;
    gMapping.pendingCleanup = false;
        gMapping.altDescription.clear();
    return true;
}

// Renews a finite-lease mapping before it lapses (Batch 1A,
// fix round). Three gates, in order:
//  1. Entitlement: only an active host session holding its
//     listener may renew. A pending-cleanup record (teardown
//     removal failed) is NEVER renewed - that would defeat
//     the finite lease it exists to fall back on.
//  2. Ownership: the entry is re-queried and must still be
//     ours (client, port, marker, enabled) before any
//     AddPortMapping, because Add can overwrite a same-client
//     entry another application has since changed. The
//     query-to-renew race remains, as with deletion; UPnP
//     offers no conditional operation. Best-effort, stated.
//  3. Schedule: half-life renewal, one-minute retry on
//     transient failure; the hour-long lease absorbs both.
// Blocking budget, stated accurately: each SOAP stage
// (connect, send, receive) is bounded at 2 s and the timeout
// options are verified, but query+renew is two SOAP calls,
// so a black-hole router can stall one poll by up to ~12 s
// in the pathological case (once per half-life or retry).
// A single monotonic deadline or async renewal is the known
// refinement; not required for 1A.
void RenewMappingIfDue(uint64_t nowMs, bool entitled) {
    if (!gMapping.active || gMapping.leaseSeconds <= 0) return;
    if (!entitled || gMapping.pendingCleanup) return;
    if (gMapping.renewAtMs == 0) {
        // First poll tick after creation: schedule from here.
        gMapping.renewAtMs = nowMs + uint64_t(gMapping.leaseSeconds) * 500;
        return;
    }
    if (nowMs < gMapping.renewAtMs) return;
    std::string curClient, curDesc;
    int curPort = 0;
    bool curEnabled = false;
    MappingQuery q = QuerySpecificMapping(gMapping.controlUrl,
                                          gMapping.serviceType,
                                          gMapping.externalPort,
                                          curClient, curPort, curDesc,
                                          &curEnabled);
    if (q == MappingQuery::Unknown) {
        gMapping.renewAtMs = nowMs + 60000;  // do not add blind
        return;
    }
    if (q == MappingQuery::Found &&
        (curClient != gMapping.internalClient ||
         curPort != gMapping.internalPort ||
         !MatchesRecordedDescription(curDesc) || !curEnabled)) {
        // Replaced or disabled under us: not ours to overwrite
        // or renew. Drop the record; hosting continues and
        // the status surface owns telling the player.
        fprintf(stderr, "[online] UPnP mapping changed or disabled; "
                        "renewal refused\n");
        gMapping.active = false;
        gMapping.lostFlag = true;  // surfaced to the host UI
        return;
    }
    // Ambiguous re-adoption resolution: whichever marker the
    // router actually holds becomes the recorded identity;
    // if the old one remained, the renewal below re-adopts
    // under this session's marker immediately.
    // Invariant: once re-adoption has begun, every successful
    // recovery ends under THIS session's marker - old marker
    // found, new marker found, or entry gone entirely
    // (NotFound recreates under the new marker, never the
    // stale one).
    std::string renewMarker = gMapping.altDescription.empty()
                                  ? gMapping.description
                                  : gMapping.altDescription;
    // Found-and-ours renews; NotFound (lapsed) recreates -
    // both are the same AddPortMapping while entitled.
    int faultCode = 0;
    SoapOutcome oc = AddWithLease(gMapping.controlUrl, gMapping.serviceType,
                                  gMapping.externalPort,
                                  gMapping.internalPort,
                                  gMapping.internalClient,
                                  renewMarker,
                                  gMapping.leaseSeconds, faultCode);
    if (oc == SoapOutcome::Ok) {
        if (gMapping.lostReported) {
            // Forwarding verified again after a reported loss:
            // the warning describes current state, so it clears.
            gMapping.lostReported = false;
            gMapping.restoredFlag = true;
        }
        gMapping.description = renewMarker;
        gMapping.altDescription.clear();
        gMapping.renewAtMs = nowMs + uint64_t(gMapping.leaseSeconds) * 500;
    } else {
        // Confirmed absent (NotFound) and re-creation failed:
        // forwarding is lost, say so now (round 3).
        if (q == MappingQuery::NotFound) gMapping.lostFlag = true;
        gMapping.renewAtMs = nowMs + 60000;  // retry in a minute
    }
}

// Pending-cleanup removal retry (Batch 1A fix round): while
// the application runs with no session, a mapping whose
// teardown removal failed is retried with bounded backoff
// instead of waiting for the next session or process exit.
void RetryPendingRemoval(uint64_t nowMs) {
    if (!gMapping.active || !gMapping.pendingCleanup) return;
    if (gMapping.nextRetryMs == 0) {
        gMapping.nextRetryMs = nowMs + gMapping.retryBackoffMs;
        return;
    }
    if (nowMs < gMapping.nextRetryMs) return;
    if (RemoveMapping()) return;  // record cleared inside
    uint64_t doubled = gMapping.retryBackoffMs * 2;
    gMapping.retryBackoffMs = doubled < 300000 ? doubled : 300000;
    gMapping.nextRetryMs = nowMs + gMapping.retryBackoffMs;
}

bool ParseIpv4Strict(const std::string& ip, unsigned octets[4]) {
    // Exactly four decimal octets, each 0-255, no leading
    // sign, no trailing characters (Round 7 review: sscanf
    // accepted trailing junk and out-of-range octets).
    size_t pos = 0;
    for (int i = 0; i < 4; i++) {
        if (pos >= ip.size() || ip[pos] < '0' || ip[pos] > '9') return false;
        unsigned v = 0;
        int digits = 0;
        while (pos < ip.size() && ip[pos] >= '0' && ip[pos] <= '9') {
            v = v * 10 + unsigned(ip[pos] - '0');
            if (++digits > 3 || v > 255) return false;
            pos++;
        }
        octets[i] = v;
        if (i < 3) {
            if (pos >= ip.size() || ip[pos] != '.') return false;
            pos++;
        }
    }
    return pos == ip.size();
}

bool IpIsPrivateOrShared(const std::string& ip) {
    // Despite the name this is the "not globally routable"
    // test (Round 6 review): the IANA special-purpose ranges
    // are excluded positively, so link-local, documentation,
    // benchmarking, multicast and reserved space are never
    // mistaken for a public address. Input that is not a
    // strict dotted quad is not globally routable either.
    unsigned o[4];
    if (!ParseIpv4Strict(ip, o)) return true;
    unsigned a = o[0], b = o[1], c = o[2], d = o[3];
    if (a == 0) return true;                             // 0.0.0.0/8 this-host
    if (a == 10 || a == 127) return true;                // private / loopback
    if (a == 100 && b >= 64 && b <= 127) return true;    // CGNAT shared space
    if (a == 169 && b == 254) return true;               // link-local
    if (a == 172 && b >= 16 && b <= 31) return true;     // private
    if (a == 192 && b == 0 && c == 0) {
        // 192.0.0.0/24 special registry - except .9 and .10,
        // which IANA lists as globally reachable.
        if (d == 9 || d == 10) return false;
        return true;
    }
    if (a == 192 && b == 0 && c == 2) return true;       // TEST-NET-1
    if (a == 192 && b == 88 && c == 99) return true;     // 6to4 relay anycast (deprecated)
    if (a == 192 && b == 168) return true;               // private
    if (a == 198 && (b == 18 || b == 19)) return true;   // benchmarking 198.18.0.0/15
    if (a == 198 && b == 51 && c == 100) return true;    // TEST-NET-2
    if (a == 203 && b == 0 && c == 113) return true;     // TEST-NET-3
    if (a >= 224) return true;                           // multicast / reserved / broadcast
    return false;
}

} // namespace upnp

// ------------------------------------------------------------------
// Manager state
static uint8_t gSecret[32] = {};
static uint8_t gSid[16] = {};
static OnlineSock gListener = OnlineInvalidSock();
static OnlineSession* gPeer = nullptr;
static OnlineChannel* gPeerChan = nullptr;
static bool gNetReady = false;
static bool gUpnpEnabled = true;
static bool gEndSent = false;
static uint32_t gPingCorr = 0;
static uint64_t gLastPingMs = 0;
static std::string gJoinIp;
static int gJoinPort = 0;
static std::string gJoinName;
static uint32_t gRejoinPly = 0xFFFFFFFFu;

struct Pending {
    OnlineSock sock;
    OnlineSession* sess;
    OnlineChannel* chan;
    uint64_t acceptedMs;
    uint32_t ip;
    uint64_t gen;  // this connection's identity, stamped at
                   // accept time (1C): its events route to this
                   // record until promotion makes it current
};

// ---- Batch 1C peer-generation state ----
// Every connection (pending or promoted, host or joiner) owns
// a generation token assigned when the connection is created.
// Events are handled only when stamped with the CURRENT peer
// generation (or routed through their pending record before
// promotion); a queued event from a replaced generation is
// discarded, never re-stamped at dequeue time.
static uint64_t gNextGen = 1;
static uint64_t gPeerGen = 0;      // generation of gPeer (0 = none)
static uint64_t gDesyncGen = 0;    // generation the desync latch poisons
static uint64_t gNowMs = 0;        // last OnlinePoll clock
static uint64_t gAttemptStartMs = 0;  // joiner connect/reconnect start
static uint64_t gSyncDeadlineMs = 0;  // SYNC cycle deadline (0 = none)
static uint64_t gPeerSinceMs = 0;  // when gPeer authenticated
// Batch 1D preference snapshot (audit M5): tcIndex/aiEnabled
// as they were before the session took ownership, restored
// exactly once by teardown (or immediately on a failed Begin).
// boardFromOnline is the AI safeguard's board-ownership flag:
// restoring aiEnabled restores a PREFERENCE for the next local
// game, never permission to move on the online board.
bool boardFromOnline = false;
static bool gPrefHeld = false;
static int gSavedTcIndex = 0;
static bool gSavedAiEnabled = false;
static void CapturePreferences() {
    if (gPrefHeld) return;  // never stacks (cross-role Begin
                            // tears down + restores first)
    gSavedTcIndex = tcIndex;
    gSavedAiEnabled = aiEnabled;
    gPrefHeld = true;
}
static void RestorePreferences() {
    if (!gPrefHeld) return;  // no snapshot: touch nothing -
                             // never overwrite with defaults
    tcIndex = gSavedTcIndex;
    aiEnabled = gSavedAiEnabled;
    aiPending = false;
    aiAfterAnim = false;
    gPrefHeld = false;
    // boardFromOnline deliberately NOT cleared: the displayed
    // board is still the online one until a local StartGame.
}
static const uint64_t kHandshakeTimeoutMs = 10000;
static const uint64_t kSyncTimeoutMs = 10000;
static const uint64_t kStalePeerMs = 10000;  // missed-PONG threshold
static const uint64_t kPingCadenceMs = 2000;
static std::vector<Pending> gPending;
struct Attempt { uint32_t ip; uint64_t ms; };
static std::vector<Attempt> gAttempts;

static void DestroyPeer() {
    if (gPeerChan) { OnlineCloseSock(gPeerChan->sock); delete gPeerChan; gPeerChan = nullptr; }
    if (gPeer) { delete gPeer; gPeer = nullptr; }
    gPeerGen = 0;
    gSyncDeadlineMs = 0;
}

// Enter/refresh PeerGone: clocks and input freeze (peerGone),
// the session and secret survive, Reconnect/Leave are the
// exits. peerGoneSinceMs is set once per outage (HUD elapsed).
static void EnterPeerGone(OnlineStatus st, uint64_t nowMs,
                          OnlinePeerState ps = OnlinePeerState::Gone) {
    gOnline.peerGone = true;
    gOnline.sessionLive = false;
    gOnline.reconnecting = false;
    gOnline.peerState = ps;
    if (gOnline.peerGoneSinceMs == 0) gOnline.peerGoneSinceMs = nowMs ? nowMs : 1;
    // Terminal and connection state are orthogonal (1D): a
    // finished game that loses its peer is Finished+Gone,
    // never demoted to a live PeerGone.
    if (gOnline.phase != OnlinePhase::Finished)
        gOnline.phase = OnlinePhase::PeerGone;
    gOnline.status = st;
    glutPostRedisplay();
}

// Central terminal funnel (Batch 1D): every ending route -
// local/peer resignation, both draw-acceptance directions,
// board-derived endings, flag fall, terminal SYNC, host
// resignation while disconnected - lands here. Idempotent,
// session-owned only, preserves the authoritative result.
// proposalPending is deliberately NOT touched: it clears only
// on authoritative resolution or teardown (1C rule), never
// merely because the game became terminal.
static void NoteOnlineTerminal() {
    if (gOnline.role == OnlineRole::Off) return;
    if (gOnline.phase != OnlinePhase::InGame &&
        gOnline.phase != OnlinePhase::PeerGone &&
        gOnline.phase != OnlinePhase::Finished) return;
    gOnline.phase = OnlinePhase::Finished;
    drawOfferPending = false;
    resignArmed = false;
    if (gOnline.peerState == OnlinePeerState::Live) {
        gOnline.peerGone = false;
        gOnline.peerGoneSinceMs = 0;
        gOnline.status = OnlineStatus::GameFinished;
    }
    // Gone/Syncing/Failed keep their honest status (PeerGone,
    // HostEnded, PeerLeft, Syncing, Desync...): Finished says
    // the game ended, the status says where the peer is.
    glutPostRedisplay();
}

// A generation authenticated: the previous generation's desync
// latch dies with it (desync poisons the connection, not the
// session). proposalPending deliberately does NOT clear here -
// it is session-level and clears only after SYNC + ACK (1C).
static void NoteGenerationAuthenticated(uint64_t nowMs) {
    gOnline.desynced = false;
    gDesyncGen = 0;
    gPeerSinceMs = nowMs;
    gLastPingMs = nowMs;
}
static void DestroyPending(Pending& p) {
    OnlineCloseSock(p.sock);
    delete p.chan;
    delete p.sess;
}
static void SetPhase(OnlinePhase ph, OnlineStatus st) {
    gOnline.phase = ph;
    gOnline.status = st;
    glutPostRedisplay();
}

void OnlineInit() {
    if (gNetReady) return;
    gNetReady = OnlineNetInit();
}
void OnlineTestDisableUpnp() { gUpnpEnabled = false; }

void OnlineClocksMs(uint32_t& whiteMs, uint32_t& blackMs) {
    whiteMs = uint32_t(state.wc * 1000.0f);
    blackMs = uint32_t(state.bc * 1000.0f);
}

// Build the SYNC move list from the game's coordinate history
// ("e2e4", "e7e8q") - the same list DoMove maintains for live play.
static std::vector<uint8_t> SyncMovesFromHistory() {
    std::vector<uint8_t> out;
    for (const std::string& co : coordHistory) {
        if (co.size() < 4) continue;
        int ff = co[0] - 'a', fr = co[1] - '1';
        int tf = co[2] - 'a', tr = co[3] - '1';
        int from = (7 - fr) * 8 + ff, to = (7 - tr) * 8 + tf;
        int promo = 0;
        if (co.size() > 4) {
            promo = co[4] == 'q' ? QUEEN : co[4] == 'r' ? ROOK :
                    co[4] == 'b' ? BISHOP : KNIGHT;
        }
        out.push_back(uint8_t(from));
        out.push_back(uint8_t(to));
        out.push_back(uint8_t(promo));
    }
    return out;
}

static void SetupOnlineGame(int onlineTc) {
    OnlineInternalMutation internal;
    boardFromOnline = true;  // AI safeguard (1D): this board
                             // is the session's, not local
    tcIndex = kOnlineTcDefs[onlineTc].localTc;
    aiEnabled = false;
    Restart();
    if (kOnlineTcDefs[onlineTc].baseOverrideSec > 0.0f) {
        state.wc = kOnlineTcDefs[onlineTc].baseOverrideSec;
        state.bc = kOnlineTcDefs[onlineTc].baseOverrideSec;
    }
    gEndSent = false;
    gOnline.proposalPending = false;
}

// Forward declaration: the fail-closed teardown lives with the
// event handlers below, but the SYNC senders here also need it -
// an identity that cannot be computed is never sent or registered
// (Round 5 review, Blocker B: every identity call is checked).
static void FailClosedDesync(OnlineSession* sess, uint64_t nowMs);

// SYNC terminal code (Batch 1C extension, ChatGPT-approved):
// 0 live, 1 board-derived (replay must itself end the game),
// 2 draw agreement, 3 White resigned, 4 Black resigned,
// 5 reserved (never sent), 6 legacy resignation (never sent;
// receiving it fails closed), 7 flag fall. Returns false for
// endings that cannot occur online (AI draw, imported PGN
// result): the caller fails closed rather than encoding a
// meaning the payload does not carry.
static bool TerminalCode(uint8_t& out) {
    if (!gameOver) { out = 0; return true; }
    switch (gameEnd.kind) {
    case GameEndKind::FlagFall: out = 7; return true;
    case GameEndKind::Resignation:
        out = gameEnd.side == Side::White ? 3 : 4; return true;
    case GameEndKind::DrawAgreement: out = 2; return true;
    case GameEndKind::Checkmate:
    case GameEndKind::Stalemate:
    case GameEndKind::FiftyMove:
    case GameEndKind::InsufficientMaterial:
    case GameEndKind::Threefold:
        out = 1; return true;
    default: return false;  // DrawAgreementAI / ImportedResult / NoEnd
    }
}

// Draw-offer byte on the wire is ROLE-based (0 none, 1 host
// offered, 2 joiner offered); the manager's drawOfferByWhite
// stays colour-based. Translation happens exactly here and at
// the joiner's SYNC decode (Batch 1C draw-byte fix).
static uint8_t DrawOfferRoleByte() {
    if (!drawOfferPending) return 0;
    bool offererIsWhite = drawOfferByWhite;
    bool hostIsWhite = gOnline.localIsWhite;  // host side only
    return (offererIsWhite == hostIsWhite) ? 1 : 2;
}

static void SendTerminalSyncIfNeeded(uint64_t nowMs) {
    if (gOnline.role != OnlineRole::Host || !gPeer || !gameOver || gEndSent) return;
    // Only on an acknowledged live generation: during a
    // reconnect SYNC cycle HostSendSync already carries the
    // terminal state, and a second SYNC would race its ACK.
    if (!gOnline.sessionLive) return;
    uint8_t terminal = 0;
    if (!TerminalCode(terminal)) { FailClosedDesync(gPeer, nowMs); return; }
    std::vector<uint8_t> moves = SyncMovesFromHistory();
    uint32_t w, b;
    OnlineClocksMs(w, b);
    uint8_t drawByte = DrawOfferRoleByte();
    uint8_t id[32], hist[32];
    if (!OnlineStateId(state, int(moveLog.size()), positionHistory, id) ||
        !OnlineHistoryDigest(positionHistory, hist)) {
        FailClosedDesync(gPeer, nowMs);
        return;
    }
    // The terminal SYNC is acknowledged like any other
    // (Round 6 review): the expected SYNC_ACK is registered
    // before the send, exactly as in HostSendSync - the
    // joiner's handler answers every SYNC it reconstructs.
    gPeer->SeedDrawOffer(drawByte);
    gPeer->SetExpectedSyncAck(uint32_t(moveLog.size()), id, hist);
    gPeer->SendSync(moves, w, b, state.wt, drawByte, terminal,
                    uint32_t(moveLog.size()), id);
    gEndSent = true;
    gOnline.peerState = OnlinePeerState::Syncing;
    gSyncDeadlineMs = nowMs + kSyncTimeoutMs;
}

static void HostSendSync(OnlineSession* sess, uint64_t nowMs) {
    std::vector<uint8_t> moves = SyncMovesFromHistory();
    uint32_t w, b;
    OnlineClocksMs(w, b);
    uint8_t drawByte = DrawOfferRoleByte();
    uint8_t terminal = 0;
    if (!TerminalCode(terminal)) { FailClosedDesync(sess, nowMs); return; }
    uint32_t ply = uint32_t(moveLog.size());
    uint8_t id[32], hist[32];
    if (!OnlineStateId(state, int(ply), positionHistory, id) ||
        !OnlineHistoryDigest(positionHistory, hist)) {
        // A zero-filled identity is not an identity: nothing is
        // registered, nothing is sent, the session fails closed.
        FailClosedDesync(sess, nowMs);
        return;
    }
    // Seed the fresh session with the standing offer (role
    // code) so the joiner's post-reconnect accept/decline
    // validates host-side (Batch 1C).
    sess->SeedDrawOffer(drawByte);
    sess->SetExpectedSyncAck(ply, id, hist);
    sess->SendSync(moves, w, b, state.wt, drawByte, terminal, ply, id);
    if (terminal != 0) gEndSent = true;  // carried by this SYNC
    gOnline.peerState = OnlinePeerState::Syncing;
    gSyncDeadlineMs = nowMs + kSyncTimeoutMs;
}

// ------------------------------------------------------------------
OnlineStatus OnlineManualAddrStatus(bool addrPrivate, bool mapped,
                                    bool addrMatches) {
    if (addrPrivate) return OnlineStatus::CgnatWarning;
    if (!mapped) return OnlineStatus::ManualForward;
    return addrMatches ? OnlineStatus::HostingWait
                       : OnlineStatus::AddrMismatch;
}

bool OnlineValidIpv4(const std::string& s) {
    int parts = 0;
    size_t i = 0;
    while (i <= s.size()) {
        size_t dot = s.find('.', i);
        std::string part = s.substr(i, dot == std::string::npos ? dot : dot - i);
        if (part.empty() || part.size() > 3) return false;
        int v = 0;
        for (char c : part) {
            if (c < '0' || c > '9') return false;
            v = v * 10 + (c - '0');
        }
        if (v > 255) return false;
        parts++;
        if (dot == std::string::npos) break;
        i = dot + 1;
    }
    return parts == 4;
}

bool OnlineHostBegin(int colourChoice, int tcIndexOnline, int port,
                     bool publicMode, const std::string& manualIp) {
    // Validation lives at the operation boundary, not only in
    // the UI (Round 4 review): out-of-range values and an invalid
    // nonempty manual address are rejected outright - an invalid
    // manual address never silently becomes a different code.
    if (port < 1024 || port > 65535) return false;
    if (colourChoice < 0 || colourChoice > 2) return false;
    if (tcIndexOnline < 0 || tcIndexOnline >= ONLINE_TC_COUNT) return false; // same accept/reject set as the old > 3 bound
    if (!manualIp.empty() && !OnlineValidIpv4(manualIp)) return false;
    OnlineInit();
    if (!gNetReady) return false;
    OnlineShutdown();  // full teardown of any prior role (M1);
                       // restores any prior snapshot first
    CapturePreferences();  // 1D: before anything can overwrite
    if (!OnlineSession::MakeSessionParams(GameRng, gSecret, gSid)) {
        RestorePreferences();  // failed Begin holds nothing
        return false;
    }
    uint16_t bound = 0;
    gListener = OnlineListen(uint16_t(port), &bound);
    if (gListener == OnlineInvalidSock()) {
        // The secret was already generated; do not leave it in
        // the globals with no session to own it.
        CryptoBurn(gSecret, sizeof gSecret);
        CryptoBurn(gSid, sizeof gSid);
        RestorePreferences();
        return false;
    }
    gOnline = OnlineGameState{};
    gOnline.role = OnlineRole::Host;
    gOnline.port = int(bound);
    gOnline.tcIndex = tcIndexOnline;
    gOnline.colourChoice = colourChoice;
    gOnline.publicMode = publicMode;
    std::string extIp;
    bool mapped = false, owned = false;
    if (publicMode && gUpnpEnabled) {
        // Session-unique ownership marker for the mapping's
        // description: the full (non-secret) session ID in
        // hex. A later teardown deletes only an entry still
        // carrying this exact marker.
        std::string marker = "Staunton-";
        char hex[3];
        for (int i = 0; i < 16; i++) {
            snprintf(hex, sizeof hex, "%02x", gSid[i]);
            marker += hex;
        }
        mapped = upnp::AddMapping(int(bound), extIp, owned, marker);
    }
    gOnline.upnpOk = mapped;
    // The address the code carries, per Brief v3 (see header).
    std::string addr;
    OnlineStatus st;
    if (!publicMode) {
        addr = upnp::LocalIp();
        st = OnlineStatus::HostingWait;
    } else if (!manualIp.empty()) {
        // The status judges the address actually placed in the
        // code and its relationship to the mapping (Round 5
        // review): a mapping for a DIFFERENT external address
        // does not make this code reachable, and the user is
        // told so instead of seeing ordinary readiness.
        addr = manualIp;
        st = OnlineManualAddrStatus(upnp::IpIsPrivateOrShared(manualIp),
                                    mapped, mapped && extIp == manualIp);
    } else if (mapped) {
        addr = extIp;
        st = upnp::IpIsPrivateOrShared(extIp) ? OnlineStatus::CgnatWarning
                                              : OnlineStatus::HostingWait;
    } else {
        addr = upnp::LocalIp();
        st = OnlineStatus::UpnpFailed;
    }
    gOnline.externalIp = addr;
    gOnline.cgnat = st == OnlineStatus::CgnatWarning;
    gOnline.connectCode = addr + ":" + std::to_string(bound) + "#" +
                          B64UrlEncode(gSecret, 32);
    SetPhase(OnlinePhase::Hosting, st);
    return true;
}

// Overwrite a string's contents before it is released
// (defence in depth, Round 5 review): the connect code carries
// the session secret in text form, so plain string destruction
// is not enough when a session ends.
static void WipeString(std::string& s) {
    if (!s.empty()) CryptoBurn(s.data(), s.size());
    s.clear();
}

// The one teardown (Batch 1A): idempotent and
// role-independent. Every exit route lands here - Leave,
// Cancel, mode switch, cross-role Begin, window close and
// process shutdown - so no resource's cleanup depends on
// which role happens to be recorded when it runs. The
// invitation secret dies with the session (Round 4 review):
// it must not linger in the manager's globals.
static void OnlineTeardown() {
    if (gPeer) { gPeer->SendBye(OB_HOST_EXIT); if (gPeerChan) gPeerChan->Flush(0, 300); }
    DestroyPeer();
    for (auto& p : gPending) DestroyPending(p);
    gPending.clear();
    if (gListener != OnlineInvalidSock()) { OnlineCloseSock(gListener); gListener = OnlineInvalidSock(); }
    // Mapping removal is retried here, at the last moment it
    // can be: a transient router silence must not strand a
    // forward. The finite lease is the backstop if even this
    // fails (Batch 1A, M2).
    // One immediate attempt only: each SOAP stage can take
    // its full timeout against a dead router, and Leave /
    // window-close must not stall on retries the background
    // pending-cleanup path already provides (round 3).
    upnp::RemoveMapping();
    if (upnp::MappingRecordActive()) {
        // Pending cleanup (1A review): removal keeps retrying
        // with backoff while the app runs, and the record is
        // never renewed, so a finite lease really can expire.
        upnp::MarkPendingCleanup();
        fprintf(stderr, "[online] UPnP mapping removal failed; "
                        "retrying in background\n");
    }
    CryptoBurn(gSecret, sizeof gSecret);
    CryptoBurn(gSid, sizeof gSid);
    WipeString(gOnline.connectCode);
    gOnline = OnlineGameState{};
    RestorePreferences();  // 1D M5: exactly once, only if held;
                           // window-close route lands here too
    gDesyncGen = 0;
    gAttemptStartMs = 0;
    gSyncDeadlineMs = 0;
    gPeerSinceMs = 0;
    gEndSent = false;
    gRejoinPly = 0xFFFFFFFFu;
    gAttempts.clear();  // rate-limit window is per session
}

void OnlineHostCancel() { OnlineTeardown(); }

void OnlineHostStartGame() {
    if (gOnline.role != OnlineRole::Host || !gPeer) return;
    if (gOnline.phase != OnlinePhase::PeerWaiting) return;
    bool hostWhite;
    if (gOnline.colourChoice == 0) hostWhite = true;
    else if (gOnline.colourChoice == 1) hostWhite = false;
    else { uint8_t r = 0; GameRng(&r, 1); hostWhite = (r & 1) == 0; }
    gOnline.localIsWhite = hostWhite;
    SetupOnlineGame(gOnline.tcIndex);
    uint8_t id0[32];
    if (!OnlineStateId(state, 0, positionHistory, id0)) {
        // Cannot establish the initial identity: START is never
        // sent and the waiting peer is refused; hosting itself
        // stays up so the player can try again.
        gPeer->SendBye(OB_PROTOCOL);
        if (gPeerChan) gPeerChan->Flush(0, 100);
        DestroyPeer();
        SetPhase(OnlinePhase::Hosting, OnlineStatus::Desync);
        return;
    }
    gPeer->SetAuthoritativeState(0, id0);
    uint32_t w, b;
    OnlineClocksMs(w, b);
    gPeer->SendStart(hostWhite, gOnline.tcIndex, id0, w, b);
    gOnline.sessionLive = false;  // until the joiner's START_ACK
    gOnline.peerState = OnlinePeerState::Syncing;  // ack window:
    // a second candidate cannot displace it (1C D4)
    gSyncDeadlineMs = gNowMs + kSyncTimeoutMs;
    // Clock and status freeze until START_ACK verifies (1C fix
    // round): peerGone is the clock/input freeze the UI tick
    // reads, and Connected is claimed only on acknowledgement -
    // the same rule reconnect SYNC already followed. The
    // joiner, which acknowledges inside its Start handler,
    // extrapolates its display from the START snapshot; the
    // host's authoritative clock does not run against a peer
    // that has not yet confirmed the state.
    gOnline.peerGone = true;
    gOnline.peerGoneSinceMs = gNowMs ? gNowMs : 1;
    ui = UI_GAME;
    SetPhase(OnlinePhase::InGame, OnlineStatus::Syncing);
}

void OnlineHostRejectPeer() {
    if (!gPeer) return;
    gPeer->SendBye(OB_REJECTED);
    if (gPeerChan) gPeerChan->Flush(0, 300);
    DestroyPeer();
    gOnline.peerState = OnlinePeerState::NoPeer;
    SetPhase(OnlinePhase::Hosting, OnlineStatus::HostingWait);
}

// ------------------------------------------------------------------
static bool JoinConnect(uint32_t lastPly) {
    OnlineSock s = OnlineConnect(gJoinIp.c_str(), uint16_t(gJoinPort), 3000);
    if (s == OnlineInvalidSock()) return false;
    uint8_t zeroSid[16] = {};
    gPeer = new OnlineSession(false, gSecret, zeroSid, GameRng, gJoinName);
    gPeerGen = gNextGen++;  // this connection's identity (1C)
    gOnline.peerState = OnlinePeerState::Authenticating;
    gPeer->SetLastKnownPly(lastPly);
    gPeerChan = new OnlineChannel{s, gPeer};
    gPeer->BeginJoin();
    return true;
}

bool OnlineJoinBegin(const std::string& code, const std::string& name) {
    OnlineInit();
    if (!gNetReady) return false;
    ParsedCode pc;
    if (!ParseCode(code, pc)) {
        gOnline.status = OnlineStatus::BadCode;
        return false;
    }
    OnlineShutdown();  // full teardown of any prior role (M1)
    CapturePreferences();
    memcpy(gSecret, pc.secret, 32);
    CryptoBurn(pc.secret, sizeof pc.secret);  // stack copy (M4)
    gJoinIp = pc.ip;
    gJoinPort = pc.port;
    gJoinName = name;
    gRejoinPly = 0xFFFFFFFFu;
    gOnline = OnlineGameState{};
    gOnline.role = OnlineRole::Joiner;
    gOnline.port = pc.port;
    gAttemptStartMs = gNowMs ? gNowMs : uint64_t(glutGet(GLUT_ELAPSED_TIME));
    if (!JoinConnect(gRejoinPly)) {
        // The session never owned the game: restore now rather
        // than holding the snapshot in the Failed presentation
        // (1D amendment). Its later Leave teardown then has no
        // snapshot and overwrites nothing.
        RestorePreferences();
        SetPhase(OnlinePhase::Failed, OnlineStatus::ConnectFailed);
        return false;
    }
    SetPhase(OnlinePhase::Connecting, OnlineStatus::Connecting);
    return true;
}

void OnlineJoinCancel() { OnlineTeardown(); }

void OnlineReconnect() {
    if (gOnline.role != OnlineRole::Joiner) return;
    // Live PeerGone, or a terminal game still owed its SYNC
    // cycle (Finished+Gone/Failed, 1D) - but never after an
    // intentional final Leave (D4b): that session is retired.
    bool reconnectable =
        gOnline.phase == OnlinePhase::PeerGone ||
        (gOnline.phase == OnlinePhase::Finished && gOnline.peerGone &&
         (gOnline.peerState == OnlinePeerState::Gone ||
          gOnline.peerState == OnlinePeerState::Failed));
    if (!reconnectable) return;
    if (gOnline.status == OnlineStatus::HostEnded ||
        gOnline.status == OnlineStatus::PeerLeft ||
        gOnline.status == OnlineStatus::LegacySession) return;
    // LegacySession is final (1C code 6, 1D fix): unsupported
    // terminal semantics fail closed without SYNC_ACK and must
    // not invite repeated reconnects against the same peer.
    if (gOnline.reconnecting) return;  // one attempt at a time (D2):
    // a second press during the attempt (incl. its SYNC cycle)
    // is refused, never a parallel connection
    DestroyPeer();
    gRejoinPly = uint32_t(moveLog.size());
    gAttemptStartMs = gNowMs ? gNowMs : uint64_t(glutGet(GLUT_ELAPSED_TIME));
    gOnline.reconnecting = true;
    if (!JoinConnect(gRejoinPly)) {
        EnterPeerGone(OnlineStatus::ConnectFailed, gAttemptStartMs,
                      gOnline.desynced ? OnlinePeerState::Failed
                                       : OnlinePeerState::Gone);
        return;
    }
    gOnline.status = OnlineStatus::Reconnecting;
    glutPostRedisplay();
}

void OnlineShutdown() { OnlineTeardown(); }

bool OnlineSessionActive() { return gOnline.role != OnlineRole::Off; }

// Batch 1B mutation firewall gate (see online_game.h).
bool OnlineLocalMutationBlocked() {
    return OnlineSessionActive() && gInternalMutationDepth == 0;
}

// ------------------------------------------------------------------
bool OnlineActive() {
    return gOnline.role != OnlineRole::Off &&
           (gOnline.phase == OnlinePhase::InGame ||
            gOnline.phase == OnlinePhase::PeerGone ||
            gOnline.phase == OnlinePhase::Finished);
}
bool OnlineHumanTurn() {
    if (!OnlineActive() || gOnline.peerGone || gameOver) return false;
    // The host plays only once the peer has confirmed the state
    // (START_ACK / SYNC_ACK): a commit sent before that is one the
    // joiner must reject, so the move waits the few milliseconds
    // for the acknowledgement instead. The joiner needs no such
    // wait - it acknowledges inside its Start/Sync handlers,
    // before its phase ever becomes InGame.
    if (gOnline.role == OnlineRole::Host && !gOnline.sessionLive) return false;
    return state.wt == gOnline.localIsWhite;
}

bool OnlineLocalMove(int from, int to, int promo) {
    if (!OnlineActive() || !gPeer) return false;
    if (!OnlineHumanTurn()) return true;  // swallowed: not our turn
    if (gOnline.role == OnlineRole::Host) {
        GameState scratch = state;
        Move applied;
        if (!OnlineTryMove(scratch, from, to, promo, &applied)) return true;
        { OnlineInternalMutation internal; DoMove(applied, false, PAWN_SRC_PLAYER); }
        if (gameOver) NoteOnlineTerminal();  // board-derived (1D)
        uint32_t ply = uint32_t(moveLog.size());
        uint8_t id[32];
        if (!OnlineStateId(state, int(ply), positionHistory, id)) {
            FailClosedDesync(gPeer, uint64_t(glutGet(GLUT_ELAPSED_TIME)));
            return true;
        }
        gPeer->SetAuthoritativeState(ply, id);
        uint32_t w, b;
        OnlineClocksMs(w, b);
        gPeer->SendCommit(from, to, promo, ply, id, w, b);
        return true;
    }
    if (gOnline.proposalPending) return true;
    uint8_t id[32];
    if (!OnlineStateId(state, int(moveLog.size()), positionHistory, id)) {
        FailClosedDesync(gPeer, uint64_t(glutGet(GLUT_ELAPSED_TIME)));
        return true;
    }
    gPeer->SendPropose(from, to, promo, uint32_t(moveLog.size()), id);
    gOnline.proposalPending = true;
    return true;
}

// Record the local player's resignation with the LOCAL colour
// as resigner (never state.wt: online, either side may resign
// on either turn). Runs inside the internal-mutation scope:
// an explicitly permitted authoritative Online operation (1C
// D7), not a weakening of the 1B firewall.
static void RecordLocalResign() {
    OnlineInternalMutation internal;
    gameOver = true;
    gameResult = gOnline.localIsWhite ? "0-1" : "1-0";
    aiPending = false;
    aiAfterAnim = false;
    HintInvalidate();
    SetGameStatus(GS_RESIGNED);
    gameStatus.payload.side = SideOfWt(gOnline.localIsWhite);
    gameEnd.kind = GameEndKind::Resignation;
    gameEnd.side = gameStatus.payload.side;
    drawOfferPending = false;
    Snd(2);
    NoteOnlineTerminal();
    glutPostRedisplay();
}

bool OnlineLocalResign() {
    if (!OnlineActive() || gameOver) return false;
    if (gOnline.peerGone || !gPeer) {
        // Disconnected: joiner refused (nothing recorded); host
        // resignation is authoritative and retained for the
        // next terminal SYNC, independent of any peer object.
        if (gOnline.role != OnlineRole::Host) return false;
        RecordLocalResign();
        gEndSent = false;
        return true;
    }
    if (!gPeer->SendResign()) return false;  // gate refused: no record
    RecordLocalResign();
    return true;
}
bool OnlineLocalDrawOffer() {
    if (!OnlineActive() || gameOver || gOnline.peerGone || !gPeer)
        return false;  // no live peer to receive it (both roles)
    return gPeer->SendDrawOffer();
}
bool OnlineLocalDrawAnswer(bool accept) {
    if (!OnlineActive() || gameOver || gOnline.peerGone || !gPeer)
        return false;
    return accept ? gPeer->SendDrawAccept() : gPeer->SendDrawDecline();
}

// ------------------------------------------------------------------
static void EndGameByPeerResign() {
    gameOver = true;
    gameResult = gOnline.localIsWhite ? "1-0" : "0-1";
    HintInvalidate();
    SetGameStatus(GS_RESIGNED);
    gameStatus.payload.side = SideOfWt(!gOnline.localIsWhite);
    gameEnd.kind = GameEndKind::Resignation;
    gameEnd.side = gameStatus.payload.side;
    Snd(2);
    NoteOnlineTerminal();  // also clears drawOfferPending (1D)
    glutPostRedisplay();
}
static void EndGameByAgreedDraw() {
    gameOver = true;
    gameResult = "1/2-1/2";
    HintInvalidate();
    SetGameStatus(GS_DRAW_AGREED);
    gameEnd.kind = GameEndKind::DrawAgreement;
    Snd(2);
    NoteOnlineTerminal();
    glutPostRedisplay();
}

// Fail closed on a state divergence: a committed move that cannot
// be applied, a commit whose resulting identity does not match, or
// a SYNC snapshot that does not rebuild to its claimed identity.
// Batch 1C: the latch poisons THIS GENERATION only. It is set
// first so no later event from this connection - including events
// already queued in the same drain batch - is processed against a
// registration the protocol has already advanced; then the
// connection is closed with a protocol BYE and the poll loop
// tears the peer down this same tick. Recovery is a fresh
// generation: reconnect + fresh authentication + SYNC rebuild,
// whose events the old latch must not discard.
static void FailClosedDesync(OnlineSession* sess, uint64_t nowMs) {
    if (sess != gPeer) return;  // a stale generation cannot
                                // poison its successor
    gOnline.desynced = true;
    gDesyncGen = gPeerGen;
    gOnline.sessionLive = false;
    gOnline.peerGone = true;
    gOnline.peerState = OnlinePeerState::Failed;
    gOnline.status = OnlineStatus::Desync;
    sess->SendBye(OB_PROTOCOL);
    if (gPeerChan) gPeerChan->Flush(nowMs, 100);
}

// Legacy terminal semantics (pre-1C resignation code 6): fail
// closed WITHOUT a SYNC_ACK and with an honest unsupported
// status - never guess the resigning side, and never present
// it as an ordinary desync inviting endless retries (1C).
static void FailLegacyTerminal(OnlineSession* sess, uint64_t nowMs) {
    if (sess != gPeer) return;
    gOnline.desynced = true;
    gDesyncGen = gPeerGen;
    gOnline.sessionLive = false;
    gOnline.peerGone = true;
    gOnline.peerState = OnlinePeerState::Failed;
    gOnline.status = OnlineStatus::LegacySession;
    sess->SendBye(OB_PROTOCOL);
    if (gPeerChan) gPeerChan->Flush(nowMs, 100);
}

// Intentional remote Leave is final (Batch 1D, D4b - owner
// ruling: Leave means leave, both directions; no resignation
// is recorded). Two distinct operations (ChatGPT 1D review):
// (1) retire reconnectability IMMEDIATELY - peer/pending
// destroyed, listener closed, secret/SID burned, UPnP mapping
// removed, so the old code can never rejoin; (2) local
// ownership/presentation is PRESERVED - role, board, result,
// PeerLeft/HostEnded status, the 1B firewall and the held
// preference snapshot all stay until THIS player chooses
// Leave, whose teardown restores preferences. Calling the
// full OnlineTeardown here would reset the presentation and
// restore early, so it is deliberately not called.
static void RetireAfterRemoteLeave(OnlineStatus st, uint64_t nowMs) {
    DestroyPeer();
    for (auto& pd : gPending) DestroyPending(pd);
    gPending.clear();
    if (gListener != OnlineInvalidSock()) {
        OnlineCloseSock(gListener);
        gListener = OnlineInvalidSock();
    }
    upnp::RemoveMapping();
    if (upnp::MappingRecordActive()) upnp::MarkPendingCleanup();
    CryptoBurn(gSecret, sizeof gSecret);
    CryptoBurn(gSid, sizeof gSid);
    WipeString(gOnline.connectCode);
    gOnline.desynced = false;
    gDesyncGen = 0;
    gOnline.reconnecting = false;
    gOnline.sessionLive = false;
    gOnline.peerGone = true;
    gOnline.peerState = OnlinePeerState::Gone;
    if (gOnline.peerGoneSinceMs == 0)
        gOnline.peerGoneSinceMs = nowMs ? nowMs : 1;
    gAttemptStartMs = 0;
    gSyncDeadlineMs = 0;
    gEndSent = false;
    bool finished = gameOver ||
                    gOnline.phase == OnlinePhase::Finished;
    gOnline.phase = finished ? OnlinePhase::Finished
                             : OnlinePhase::Failed;
    gOnline.remoteRetired = true;  // ownership outlives phase
    gOnline.status = st;  // HostEnded (joiner) / PeerLeft (host)
    drawOfferPending = false;
    glutPostRedisplay();
}

static void HandlePeerEvent(OnlineSession* sess, uint64_t gen,
                            const OnlineEvent& e, uint64_t nowMs) {
    // Generation isolation (1C): only the current peer
    // generation's events may touch the game. An event queued
    // by a replaced connection is discarded whole - board,
    // clocks, status and the new generation's state unchanged.
    if (sess != gPeer || gen != gPeerGen) return;
    // Every mutation a peer event causes is the session's own
    // (commits, SYNC reconstruction, terminal state): the 1B
    // firewall allowance covers the whole handler.
    OnlineInternalMutation internal;
    // Desync guard, generation-scoped: once this generation
    // failed closed, no ordinary event from it may touch the
    // game again - including events queued behind the diverging
    // commit in the same drain batch. Only Closed still runs,
    // for teardown bookkeeping. A NEW generation's events are
    // not subject to the old latch (its Authenticated clears it).
    if (gOnline.desynced && gen == gDesyncGen &&
        e.kind != OnlineEventKind::Closed) return;
    switch (e.kind) {
    case OnlineEventKind::Authenticated:
        gOnline.peerName = e.peerName;  // display only; the secret
                                        // is identity, name may
                                        // change on reconnect (D5)
        NoteGenerationAuthenticated(nowMs);
        if (gOnline.role == OnlineRole::Host) {
            if (gOnline.phase == OnlinePhase::Hosting) {
                gOnline.peerState = OnlinePeerState::Live;
                SetPhase(OnlinePhase::PeerWaiting, OnlineStatus::PeerWaiting);
            } else if ((gOnline.phase == OnlinePhase::InGame ||
                        gOnline.phase == OnlinePhase::PeerGone ||
                        gOnline.phase == OnlinePhase::Finished) &&
                       e.peerLastPly != 0xFFFFFFFFu) {
                // Rejoiner: SYNC first, Connected only after the
                // ACK verifies. Until then peerGone stays true -
                // clocks frozen, input gated, status Syncing.
                // A terminal game stays Finished through the
                // whole cycle (Finished+Syncing, 1D).
                gOnline.peerGone = true;
                gOnline.sessionLive = false;
                if (gOnline.phase != OnlinePhase::Finished)
                    gOnline.phase = OnlinePhase::PeerGone;
                gOnline.status = OnlineStatus::Syncing;
                HostSendSync(sess, nowMs);
                glutPostRedisplay();
            } else {
                sess->SendBye(OB_REJECTED);  // a second fresh joiner mid-game
            }
        } else {
            if (gOnline.phase == OnlinePhase::Connecting) {
                gOnline.peerState = OnlinePeerState::Syncing;
                // No START deadline (owner directive, 13 Dec
                // 2026): waiting for the host to press Start is
                // guarded by the heartbeat, not a clock. The
                // joiner stays connected while PONGs flow and
                // may Leave at any time; only a provably stale
                // peer (host vanished) ends the wait. Bounded
                // deadlines remain where a real cycle must
                // complete: handshake, reconnect SYNC, and the
                // host's START->ACK window.
                gSyncDeadlineMs = 0;
                SetPhase(OnlinePhase::WaitingStart, OnlineStatus::WaitingStart);
            } else if (gOnline.phase == OnlinePhase::PeerGone ||
                       gOnline.phase == OnlinePhase::Finished) {
                // Reconnect authenticated; the SYNC cycle is the
                // remaining gate. Attempt stays "in progress"
                // (no duplicate Reconnect) until it resolves.
                // Finished stays Finished (1D orthogonality).
                gOnline.peerState = OnlinePeerState::Syncing;
                gOnline.status = OnlineStatus::Syncing;
                gSyncDeadlineMs = nowMs + kSyncTimeoutMs;
                glutPostRedisplay();
            }
        }
        break;
    case OnlineEventKind::AuthFailed:
        if (gOnline.role == OnlineRole::Joiner &&
            gOnline.phase == OnlinePhase::Connecting)
            SetPhase(OnlinePhase::Failed, OnlineStatus::AuthFailed);
        else if (gOnline.role == OnlineRole::Joiner &&
                 (gOnline.phase == OnlinePhase::PeerGone ||
                  gOnline.phase == OnlinePhase::Finished))
            // Stale secret / host restarted: honest failure,
            // Reconnect + Leave still offered, never a hang.
            EnterPeerGone(OnlineStatus::AuthFailed, nowMs,
                          gOnline.desynced ? OnlinePeerState::Failed
                                           : OnlinePeerState::Gone);
        break;
    case OnlineEventKind::StartReceived:
        gOnline.tcIndex = e.tcIndex;
        SetupOnlineGame(e.tcIndex);
        state.wc = e.whiteClockMs / 1000.0f;
        state.bc = e.blackClockMs / 1000.0f;
        gOnline.localIsWhite = !e.hostColourIsWhite;
        // No SetAuthoritativeState here: the protocol registered
        // the START state atomically, and this event may be
        // drained after the first commit already advanced it -
        // re-registering ply 0 would rewind the gate.
        if (!sess->SendStartAck(0, e.positionId)) {
            FailClosedDesync(sess, nowMs);
            break;
        }
        gOnline.peerGone = false;
        gOnline.peerGoneSinceMs = 0;
        gOnline.peerState = OnlinePeerState::Live;
        gSyncDeadlineMs = 0;
        ui = UI_GAME;
        SetPhase(OnlinePhase::InGame, OnlineStatus::Connected);
        break;
    case OnlineEventKind::ProposeReceived: {
        GameState scratch = state;
        Move applied;
        if (!OnlineTryMove(scratch, e.from, e.to, e.promo, &applied)) {
            sess->SendReject(OR_ILLEGAL);
            break;
        }
        DoMove(applied, false, 2);
        if (gameOver) NoteOnlineTerminal();
        uint32_t ply = uint32_t(moveLog.size());
        uint8_t id[32];
        if (!OnlineStateId(state, int(ply), positionHistory, id)) {
            FailClosedDesync(sess, nowMs);
            break;
        }
        sess->SetAuthoritativeState(ply, id);
        uint32_t w, b;
        OnlineClocksMs(w, b);
        sess->SendCommit(e.from, e.to, e.promo, ply, id, w, b);
        break;
    }
    case OnlineEventKind::MoveCommitted: {
        Move found;
        bool have = false;
        for (const Move& m : LegalMoves(state, state.wt))
            if (m.from == e.from && m.to == e.to && m.promo == e.promo) { found = m; have = true; break; }
        if (!have) { FailClosedDesync(sess, nowMs); break; }
        DoMove(found, false, 2);
        state.wc = e.whiteClockMs / 1000.0f;
        state.bc = e.blackClockMs / 1000.0f;
        uint8_t id[32];
        if (!OnlineStateId(state, int(moveLog.size()), positionHistory, id) ||
            memcmp(id, e.positionId, 32) != 0) {
            FailClosedDesync(sess, nowMs);
            break;
        }
        gOnline.proposalPending = false;
        if (gameOver) NoteOnlineTerminal();
        break;
    }
    case OnlineEventKind::MoveRejected:
        gOnline.proposalPending = false;
        break;
    case OnlineEventKind::Resigned:
        EndGameByPeerResign();
        break;
    case OnlineEventKind::DrawOffered:
        drawOfferPending = true;
        drawOfferByWhite = !gOnline.localIsWhite;
        SetGameStatus(GS_DRAW_OFFER_OPEN);
        gameStatus.payload.side = SideOfWt(gOnline.localIsWhite);
        glutPostRedisplay();
        break;
    case OnlineEventKind::DrawAccepted:
        EndGameByAgreedDraw();
        break;
    case OnlineEventKind::DrawDeclined:
        drawOfferPending = false;
        lastDrawDeclinePly = int(moveLog.size());
        SetGameStatus(GS_SIDE_TO_MOVE);
        glutPostRedisplay();
        break;
    case OnlineEventKind::ClockSnapshot:
        // Pre-game PONGs carry no meaningful clock snapshot
        // (the host only sets one in game); applying it in
        // WaitingStart would zero the display clocks until
        // START overwrites them. In-game only.
        if (gOnline.role == OnlineRole::Joiner && !gOnline.peerGone &&
            (gOnline.phase == OnlinePhase::InGame ||
             gOnline.phase == OnlinePhase::Finished)) {
            state.wc = e.whiteClockMs / 1000.0f;
            state.bc = e.blackClockMs / 1000.0f;
        }
        break;
    case OnlineEventKind::PongReceived:
        break;  // liveness timestamp lives in the session
    case OnlineEventKind::SyncReceived: {
        // Full authoritative reconstruction (1C): replay, verify
        // identity + history + terminal semantics, and only then
        // ACK. proposalPending (session-level) clears exactly
        // when the ACK has been successfully queued - the SYNC
        // move list, committed proposal or not, is the truth.
        aiEnabled = false;
        boardFromOnline = true;  // reconstructed board is the
                                 // session's (1D AI safeguard)
        Restart();
        bool okSync = e.syncMoves.size() % 3 == 0 &&
                      e.ply == e.syncMoves.size() / 3;
        for (size_t i = 0; okSync && i + 3 <= e.syncMoves.size(); i += 3) {
            int f = e.syncMoves[i], t = e.syncMoves[i + 1], pr = e.syncMoves[i + 2];
            bool applied = false;
            for (const Move& m : LegalMoves(state, state.wt))
                if (m.from == f && m.to == t && m.promo == pr) { DoMove(m, true, 2); applied = true; break; }
            if (!applied) { okSync = false; break; }
        }
        if (okSync && state.wt != e.syncWhiteToMove) okSync = false;
        // Terminal semantics: each code must reconstruct, or
        // the SYNC is refused whole (no ACK).
        bool legacy = false;
        if (okSync) {
            switch (e.syncTerminal) {
            case 0:
                if (gameOver) okSync = false;  // replay ended, code says live
                break;
            case 1:  // board-derived: replay must itself end it;
                     // a live replay is never ACKed as terminal
                if (!gameOver) okSync = false;
                break;
            case 2:
                if (gameOver) { okSync = false; break; }
                gameOver = true;
                gameResult = "1/2-1/2";
                HintInvalidate();
                SetGameStatus(GS_DRAW_AGREED);
                gameEnd.kind = GameEndKind::DrawAgreement;
                break;
            case 3: case 4: {
                if (gameOver) { okSync = false; break; }
                bool whiteResigned = e.syncTerminal == 3;
                gameOver = true;
                gameResult = whiteResigned ? "0-1" : "1-0";
                HintInvalidate();
                SetGameStatus(GS_RESIGNED);
                gameStatus.payload.side = SideOfWt(whiteResigned);
                gameEnd.kind = GameEndKind::Resignation;
                gameEnd.side = gameStatus.payload.side;
                break;
            }
            case 6:
                legacy = true;  // resigning side unknowable
                break;
            case 7: {
                // A board-derived ending from replay cannot be
                // overwritten by a flag claim (1C fix round):
                // inconsistent snapshots fail closed, no ACK.
                if (gameOver) { okSync = false; break; }
                // Exactly one expired clock; both-zero and
                // both-positive snapshots are ambiguous.
                bool wZero = e.whiteClockMs == 0, bZero = e.blackClockMs == 0;
                if (wZero == bZero) { okSync = false; break; }
                gameOver = true;
                gameResult = wZero ? "0-1" : "1-0";
                HintInvalidate();
                SetGameStatus(GS_FLAG_FALL);
                gameStatus.payload.side = wZero ? Side::Black : Side::White;
                gameEnd.kind = GameEndKind::FlagFall;
                gameEnd.side = gameStatus.payload.side;
                break;
            }
            default:
                okSync = false;  // 5 reserved / out of range
                break;
            }
        }
        state.wc = e.whiteClockMs / 1000.0f;
        state.bc = e.blackClockMs / 1000.0f;
        if (e.syncTerminal == 0) {
            // Role byte -> colour state: 1 = host offered,
            // 2 = joiner offered (1C draw-byte fix).
            bool hostIsWhite = !gOnline.localIsWhite;
            drawOfferPending = e.syncDrawOffer != 0;
            drawOfferByWhite = e.syncDrawOffer == 1 ? hostIsWhite
                               : e.syncDrawOffer == 2 ? !hostIsWhite
                                                      : drawOfferByWhite;
            if (drawOfferPending) {
                SetGameStatus(GS_DRAW_OFFER_OPEN);
                // payload.side is the RESPONDER (the side that
                // did not offer, who may accept): the display
                // string reads "Black/White: D accepts" - the
                // same convention as engine.cpp OfferDraw and
                // the DrawOffered handler above (1C fix round).
                gameStatus.payload.side =
                    SideOfWt(drawOfferByWhite != gOnline.localIsWhite
                                 ? gOnline.localIsWhite
                                 : !gOnline.localIsWhite);
            }
        } else {
            drawOfferPending = false;
        }
        uint8_t id[32], hist[32];
        bool idOk = OnlineStateId(state, int(e.ply), positionHistory, id);
        bool histOk = OnlineHistoryDigest(positionHistory, hist);
        if (legacy) {
            FailLegacyTerminal(sess, nowMs);  // no SYNC_ACK sent
        } else if (okSync && idOk && histOk &&
                   memcmp(id, e.positionId, 32) == 0) {
            // D3 ordering: the ACK enters the same ordered
            // outbound FIFO any later MOVE_PROPOSE uses, so the
            // host necessarily processes ACK before proposal.
            if (!sess->SendSyncAck(e.ply, e.positionId, hist)) {
                FailClosedDesync(sess, nowMs);
                break;
            }
            gOnline.proposalPending = false;
            gOnline.peerGone = false;
            gOnline.peerGoneSinceMs = 0;
            gOnline.reconnecting = false;
            gOnline.peerState = OnlinePeerState::Live;
            gSyncDeadlineMs = 0;
            if (gameOver) {
                // Terminal SYNC acknowledged: Finished+Live,
                // never back to InGame (1D guarantee).
                Snd(2);
                NoteOnlineTerminal();
                SetPhase(OnlinePhase::Finished,
                         OnlineStatus::GameFinished);
            } else {
                SetPhase(OnlinePhase::InGame, OnlineStatus::Connected);
            }
        } else {
            FailClosedDesync(sess, nowMs);  // no SYNC_ACK sent
        }
        glutPostRedisplay();
        break;
    }
    case OnlineEventKind::StartAcked:
        gOnline.sessionLive = true;
        gOnline.peerGone = false;
        gOnline.peerGoneSinceMs = 0;
        gOnline.peerState = OnlinePeerState::Live;
        gSyncDeadlineMs = 0;
        gOnline.status = OnlineStatus::Connected;
        glutPostRedisplay();
        break;
    case OnlineEventKind::SyncAcked:
        // The host's gate opens only here: status, clocks and
        // input were frozen through authentication and SYNC.
        gOnline.sessionLive = true;
        gOnline.peerGone = false;
        gOnline.peerGoneSinceMs = 0;
        gOnline.peerState = OnlinePeerState::Live;
        gSyncDeadlineMs = 0;
        if (gOnline.phase == OnlinePhase::Finished || gameOver) {
            // Terminal SYNC acknowledged (or a live terminal
            // SYNC): Finished+Live, status says finished, not
            // Connected - the game does not revive (1D).
            NoteOnlineTerminal();
            gOnline.phase = OnlinePhase::Finished;
            gOnline.status = OnlineStatus::GameFinished;
        } else {
            if (gOnline.phase == OnlinePhase::PeerGone)
                gOnline.phase = OnlinePhase::InGame;
            gOnline.status = OnlineStatus::Connected;
        }
        glutPostRedisplay();
        break;
    case OnlineEventKind::Closed:
        if (e.byeReason == OB_HOST_EXIT &&
            (gOnline.phase == OnlinePhase::InGame ||
             gOnline.phase == OnlinePhase::PeerGone ||
             gOnline.phase == OnlinePhase::Finished)) {
            // Intentional Leave, either direction (1D D4b):
            // BYE/OB_HOST_EXIT is sent by both roles on
            // teardown and the receiver knows its own role, so
            // host-exit vs joiner-exit needs no wire change.
            // Final: retire reconnectability now, preserve the
            // local presentation until this player's Leave.
            // (Pre-1D this branch ignored byeReason in InGame
            // and offered a Reconnect that could never work.)
            RetireAfterRemoteLeave(
                gOnline.role == OnlineRole::Host
                    ? OnlineStatus::PeerLeft
                    : OnlineStatus::HostEnded, nowMs);
        } else if (gOnline.phase == OnlinePhase::InGame ||
                   gOnline.phase == OnlinePhase::Finished) {
            // Cable drop / transport death without BYE (or a
            // protocol BYE): reconnectable, 1C behaviour.
            // Finished stays Finished (EnterPeerGone, 1D).
            EnterPeerGone(gOnline.desynced ? OnlineStatus::Desync
                                           : OnlineStatus::PeerGone,
                          nowMs,
                          gOnline.desynced ? OnlinePeerState::Failed
                                           : OnlinePeerState::Gone);
        } else if (gOnline.phase == OnlinePhase::PeerGone) {
            // A reconnect/sync attempt ended: back to a
            // reconnectable PeerGone with the honest reason.
            OnlineStatus st = gOnline.status == OnlineStatus::LegacySession
                ? OnlineStatus::LegacySession
                : gOnline.desynced ? OnlineStatus::Desync
                : e.byeReason == OB_REJECTED ? OnlineStatus::Rejected
                : e.byeReason == OB_AUTH ? OnlineStatus::AuthFailed
                                              : OnlineStatus::PeerGone;
            EnterPeerGone(st, nowMs,
                          gOnline.desynced ? OnlinePeerState::Failed
                                           : OnlinePeerState::Gone);
        } else if (gOnline.role == OnlineRole::Host && gOnline.phase == OnlinePhase::PeerWaiting) {
            // Pre-game departure: hosting continues for a new
            // joiner; no game existed to finish or leave.
            gOnline.peerState = OnlinePeerState::NoPeer;
            SetPhase(OnlinePhase::Hosting, OnlineStatus::HostingWait);
        } else if (gOnline.role == OnlineRole::Joiner && gOnline.phase == OnlinePhase::WaitingStart) {
            if (e.byeReason == OB_HOST_EXIT)
                RetireAfterRemoteLeave(OnlineStatus::HostEnded, nowMs);
            else
                SetPhase(OnlinePhase::Failed, OnlineStatus::HostEnded);
        }
        break;
    default:
        break;
    }
}

static uint32_t PeerIp(OnlineSock s) {
    sockaddr_in addr{};
#ifdef _WIN32
    int len = sizeof addr;
#else
    socklen_t len = sizeof addr;
#endif
    if (getpeername(s, (sockaddr*)&addr, &len) != 0) return 0;
    return addr.sin_addr.s_addr;
}

// Is the current peer generation provably stale? Only a valid
// PONG answering our PING proves the return path (1C); a
// successful local send, or arbitrary inbound traffic, does
// not. Before the first PONG, the authentication time is the
// baseline.
static bool PeerStale(uint64_t nowMs) {
    if (!gPeer) return true;
    uint64_t last = gPeer->LastPongMs();
    if (last == 0) last = gPeerSinceMs;
    return last != 0 && nowMs > last && nowMs - last > kStalePeerMs;
}

// Service the current peer channel: pump the socket and
// process its authenticated events. OnlinePoll calls this
// BEFORE any stale-peer, replacement or deadline decision
// (1C fix round): a valid PONG (or SYNC_ACK) already waiting
// in the receive buffer must be read before the threshold
// that would destroy the peer for not having sent it.
static void ServicePeerChannel(uint64_t nowMs) {
    if (gPeer && gPeerChan) {
        OnlineSession* sess = gPeer;
        uint64_t gen = gPeerGen;
        if (gOnline.role == OnlineRole::Host &&
            (gOnline.phase == OnlinePhase::InGame ||
             gOnline.phase == OnlinePhase::Finished))
            sess->SetClockSnapshot(uint32_t(state.wc * 1000.0f), uint32_t(state.bc * 1000.0f));
        bool alive = gPeerChan->Pump(nowMs, 0);
        for (auto& e : sess->DrainEvents()) HandlePeerEvent(sess, gen, e, nowMs);
        if (gPeer != sess) {
            // an event handler replaced the peer; skip cleanup
            // for the new session
        } else if (!alive || sess->IsClosed()) {
            DestroyPeer();
            if (gOnline.phase == OnlinePhase::InGame ||
                gOnline.phase == OnlinePhase::PeerGone ||
                gOnline.phase == OnlinePhase::Finished) {
                // Preserve the specific status the event handler
                // set (Desync/Legacy/AuthFailed/HostEnded/
                // PeerLeft/...); a bare transport drop is plain
                // PeerGone. Finished stays Finished (1D).
                OnlineStatus st = gOnline.status;
                if (st == OnlineStatus::Connected ||
                    st == OnlineStatus::Syncing ||
                    st == OnlineStatus::Reconnecting ||
                    st == OnlineStatus::GameFinished)
                    st = OnlineStatus::PeerGone;
                EnterPeerGone(st, nowMs,
                              gOnline.desynced ? OnlinePeerState::Failed
                                               : OnlinePeerState::Gone);
            } else if (gOnline.role == OnlineRole::Host && gOnline.phase == OnlinePhase::PeerWaiting) {
                gOnline.peerState = OnlinePeerState::NoPeer;
                SetPhase(OnlinePhase::Hosting, OnlineStatus::HostingWait);
            } else if (gOnline.role == OnlineRole::Joiner && gOnline.phase == OnlinePhase::WaitingStart) {
                SetPhase(OnlinePhase::Failed,
                         gOnline.desynced ? OnlineStatus::Desync
                                          : OnlineStatus::HostEnded);
            } else if (gOnline.role == OnlineRole::Joiner && gOnline.phase == OnlinePhase::Connecting) {
                SetPhase(OnlinePhase::Failed, OnlineStatus::ConnectFailed);
            }
        } else if ((gOnline.phase == OnlinePhase::InGame ||
                    gOnline.phase == OnlinePhase::Finished ||
                    gOnline.phase == OnlinePhase::PeerWaiting ||
                    gOnline.phase == OnlinePhase::WaitingStart ||
                    gOnline.peerState == OnlinePeerState::Syncing) &&
                   nowMs - gLastPingMs >= kPingCadenceMs) {
            // PINGs also flow while waiting for Start (13 Dec
            // 2026): the pre-game wait is heartbeat-guarded on
            // both sides, so the host must ping too - its
            // peerState is Live in PeerWaiting, which the old
            // condition never pinged from.
            gLastPingMs = nowMs;
            gPeer->SendPing(++gPingCorr);
        }
    }
}

void OnlinePoll(uint64_t nowMs) {
    if (!gNetReady) return;
    gNowMs = nowMs;
    // Finite-lease renewal only while this host session owns
    // its listener; pending-cleanup removal retries while no
    // session is live (Batch 1A fix round).
    bool entitled = gOnline.role == OnlineRole::Host &&
                    gListener != OnlineInvalidSock();
    upnp::RenewMappingIfDue(nowMs, entitled);
    if (!entitled) upnp::RetryPendingRemoval(nowMs);
    if (upnp::ConsumeMappingRestored()) {
        gOnline.fwdLost = false;
        gOnline.upnpOk = true;
    }
    if (upnp::ConsumeMappingLost()) {
        // Automatic forwarding is no longer verified: say so
        // on the Host page instead of only on stderr.
        gOnline.upnpOk = false;
        gOnline.fwdLost = true;
        if (gOnline.phase == OnlinePhase::Hosting ||
            gOnline.phase == OnlinePhase::PeerWaiting)
            SetPhase(gOnline.phase, OnlineStatus::UpnpFailed);
    }
    // Current peer first (1C fix round): its buffered PONG /
    // ACK is evidence in every decision below - replacement
    // eligibility, handshake/SYNC deadlines, heartbeat stale.
    ServicePeerChannel(nowMs);
    // Host pre-game stale retirement (13 Dec 2026 fix round):
    // a PeerWaiting peer whose heartbeat is provably stale is
    // retired BEFORE pending candidates are processed, so a
    // fresh joiner completing authentication on this same poll
    // sees the freed slot instead of an OB_REJECTED against a
    // peer that is already gone. ServicePeerChannel above has
    // already read any buffered PONG, so liveness evidence is
    // current. In-game replacement rules below are unchanged.
    if (gPeer && gOnline.role == OnlineRole::Host &&
        gOnline.phase == OnlinePhase::PeerWaiting &&
        PeerStale(nowMs)) {
        DestroyPeer();
        gOnline.peerState = OnlinePeerState::NoPeer;
        SetPhase(OnlinePhase::Hosting, OnlineStatus::HostingWait);
    }
    // Terminal routes that settle outside the manager (flag
    // fall in the UI tick, engine draw-acceptance) enter
    // Finished here, next poll - unless this generation failed
    // closed, whose board is not authoritative (1D).
    if (gameOver && gOnline.peerState != OnlinePeerState::Failed &&
        !gOnline.desynced)
        NoteOnlineTerminal();
    // --- host: accept + service pending connections ---
    if (gOnline.role == OnlineRole::Host && gListener != OnlineInvalidSock()) {
        for (int guard = 0; guard < 8; guard++) {
            // Always accept (within caps): a reconnect candidate
            // must be able to authenticate even while a half-open
            // peer still occupies the slot - replacement is
            // decided on authentication, by peer state (1C D4).
            OnlineSock c = OnlineAccept(gListener, 0);
            if (c == OnlineInvalidSock()) break;
            uint32_t ip = PeerIp(c);
            gAttempts.push_back({ip, nowMs});
            int recent = 0;
            for (auto& a : gAttempts) if (a.ip == ip && nowMs - a.ms < 60000) recent++;
            if ((int)gPending.size() >= 4 || recent > 5) { OnlineCloseSock(c); continue; }
            auto* sess = new OnlineSession(true, gSecret, gSid, GameRng, "Host");
            auto* chan = new OnlineChannel{c, sess};
            sess->BeginHost();
            gPending.push_back({c, sess, chan, nowMs, ip, gNextGen++});
        }
        for (size_t i = 0; i < gPending.size();) {
            Pending& p = gPending[i];
            bool alive = p.chan->Pump(nowMs, 0);
            bool promoted = false;
            for (auto& e : p.sess->DrainEvents()) {
                if (e.kind != OnlineEventKind::Authenticated) continue;
                // Replacement state machine (1C D4). The first
                // eligible candidate promoted for SYNC wins; a
                // syncing/authenticating peer is never displaced,
                // a live peer only when provably stale, a gone/
                // failed peer freely. Fresh joiners never enter
                // a started game.
                bool inGame = gOnline.phase == OnlinePhase::InGame ||
                              gOnline.phase == OnlinePhase::PeerGone ||
                              gOnline.phase == OnlinePhase::Finished;
                bool eligible = false;
                if (!gPeer) eligible = true;
                else if (inGame && e.peerLastPly != 0xFFFFFFFFu) {
                    if (gOnline.peerState == OnlinePeerState::Gone ||
                        gOnline.peerState == OnlinePeerState::Failed)
                        eligible = true;
                    else if (gOnline.peerState == OnlinePeerState::Live &&
                             PeerStale(nowMs))
                        eligible = true;
                }
                if (eligible) {
                    if (gPeer) DestroyPeer();  // stale generation:
                    // its queued events die with its token
                    gPeer = p.sess;
                    gPeerChan = p.chan;
                    gPeerGen = p.gen;
                    gPending.erase(gPending.begin() + i);
                    promoted = true;
                    HandlePeerEvent(gPeer, gPeerGen, e, nowMs);
                } else {
                    p.sess->SendBye(OB_REJECTED);
                    if (p.chan) p.chan->Flush(nowMs, 100);
                }
                break;
            }
            if (promoted) continue;
            bool expired = nowMs - p.acceptedMs > kHandshakeTimeoutMs;
            if (!alive || expired || p.sess->IsClosed()) {
                DestroyPending(p);
                gPending.erase(gPending.begin() + i);
                continue;
            }
            i++;
        }
        // prune old attempts
        gAttempts.erase(std::remove_if(gAttempts.begin(), gAttempts.end(),
                                       [&](const Attempt& a) { return nowMs - a.ms >= 60000; }),
                        gAttempts.end());
    }
    // --- deadlines: handshake, reconnect attempt, SYNC cycle ---
    // Each expiry poisons only that generation and returns both
    // sides to a reconnectable state - never a half-live game.
    if (gPeer && gOnline.role == OnlineRole::Joiner &&
        gAttemptStartMs != 0 && nowMs > gAttemptStartMs &&
        nowMs - gAttemptStartMs > kHandshakeTimeoutMs &&
        gOnline.peerState == OnlinePeerState::Authenticating) {
        bool wasReconnect = gOnline.phase == OnlinePhase::PeerGone ||
                            gOnline.phase == OnlinePhase::Finished;
        DestroyPeer();
        gAttemptStartMs = 0;
        if (wasReconnect)
            EnterPeerGone(OnlineStatus::ConnectFailed, nowMs,
                          gOnline.desynced ? OnlinePeerState::Failed
                                           : OnlinePeerState::Gone);
        else
            SetPhase(OnlinePhase::Failed, OnlineStatus::ConnectFailed);
    }
    if (gPeer && gSyncDeadlineMs != 0 && nowMs > gSyncDeadlineMs &&
        gOnline.peerState == OnlinePeerState::Syncing) {
        // SYNC/ACK (or START_ACK) never completed. Host: back to
        // PeerGone awaiting a fresh reconnect. Joiner: same.
        // A terminal SYNC to a live peer timing out likewise
        // returns to PeerGone; gEndSent clears so the terminal
        // state is re-carried by the next SYNC.
        DestroyPeer();
        gEndSent = false;
        if (gOnline.phase == OnlinePhase::InGame ||
            gOnline.phase == OnlinePhase::PeerGone ||
            gOnline.phase == OnlinePhase::Finished)
            // Finished+Gone; terminal re-carried next SYNC (1D)
            EnterPeerGone(OnlineStatus::PeerGone, nowMs);
        else if (gOnline.role == OnlineRole::Host)
            SetPhase(OnlinePhase::Hosting, OnlineStatus::HostingWait);
        else
            SetPhase(OnlinePhase::Failed, OnlineStatus::HostEnded);
    }
    // --- heartbeat: missed PONGs declare the peer gone ---
    if (gPeer && gOnline.peerState == OnlinePeerState::Live &&
        (gOnline.phase == OnlinePhase::InGame ||
         gOnline.phase == OnlinePhase::Finished) && PeerStale(nowMs)) {
        DestroyPeer();
        EnterPeerGone(OnlineStatus::PeerGone, nowMs);
    }
    // Pre-game heartbeat guard, joiner side (13 Dec 2026):
    // the wait for Start has no deadline, so staleness is
    // the only exit besides Start, Leave or a transport
    // drop. A joiner whose host vanished ends
    // Failed/HostEnded (the same landing as a pre-game
    // transport drop). The host-side PeerWaiting retirement
    // runs earlier in this poll, before pending candidates
    // are processed (see above).
    if (gPeer && gOnline.role == OnlineRole::Joiner &&
        gOnline.phase == OnlinePhase::WaitingStart &&
        PeerStale(nowMs)) {
        DestroyPeer();
        SetPhase(OnlinePhase::Failed,
                 gOnline.desynced ? OnlineStatus::Desync
                                  : OnlineStatus::HostEnded);
    }
    SendTerminalSyncIfNeeded(nowMs);
}

// ------------------------------------------------------------------
// Clipboard
bool OnlineClipboardSet(const std::string& text) {
#ifdef _WIN32
    if (!OpenClipboard(nullptr)) return false;
    EmptyClipboard();
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, text.size() + 1);
    if (!h) { CloseClipboard(); return false; }
    memcpy(GlobalLock(h), text.c_str(), text.size() + 1);
    GlobalUnlock(h);
    bool ok = SetClipboardData(CF_TEXT, h) != nullptr;
    CloseClipboard();
    return ok;
#else
    (void)text;
    return false;
#endif
}
bool OnlineClipboardGet(std::string& out) {
#ifdef _WIN32
    if (!OpenClipboard(nullptr)) return false;
    HANDLE h = GetClipboardData(CF_TEXT);
    bool ok = false;
    if (h) {
        const char* p = (const char*)GlobalLock(h);
        if (p) { out = p; GlobalUnlock(h); ok = true; }
    }
    CloseClipboard();
    return ok;
#else
    (void)out;
    return false;
#endif
}

void OnlineTestDropConnection() {
    if (gPeerChan) OnlineCloseSock(gPeerChan->sock);
    DestroyPeer();
    if (gOnline.phase == OnlinePhase::InGame ||
        gOnline.phase == OnlinePhase::PeerGone ||
        gOnline.phase == OnlinePhase::Finished)
        EnterPeerGone(OnlineStatus::PeerGone,
                      gNowMs ? gNowMs
                             : uint64_t(glutGet(GLUT_ELAPSED_TIME)));
}

void OnlineTestInjectStaleEvent() {
    if (!gPeer) return;
    OnlineEvent e;
    e.kind = OnlineEventKind::Closed;
    e.byeReason = OB_PROTOCOL;
    // Stamped with a generation that is not current, exactly as
    // a replaced connection's queued event would arrive.
    HandlePeerEvent(gPeer, gPeerGen + 1000000, e, gNowMs);
}

// Retained-event generation test (1C fix round; 1D seam
// cleanup per ChatGPT): retain ONLY (generation, event) - no
// session pointer is stored, so nothing dangles and no
// allocator address reuse is in play. Delivery passes the
// CURRENT session with the RETAINED generation, so the
// handler's generation comparison itself - not a null or
// stale-pointer check - is what discards it whole. (Mutation
// evidence in the 1D packet: delivering with the current
// generation instead produces the Closed effect.)
static uint64_t gRetainedGen = 0;
static bool gRetainedHeld = false;
static OnlineEvent gRetainedEvent;
void OnlineTestRetainPeerEvent() {
    gRetainedGen = gPeerGen;
    gRetainedHeld = gPeer != nullptr;
    gRetainedEvent = OnlineEvent{};
    gRetainedEvent.kind = OnlineEventKind::Closed;
    gRetainedEvent.byeReason = OB_PROTOCOL;
}
void OnlineTestDeliverRetainedPeerEvent() {
    if (!gRetainedHeld || !gPeer) return;
    HandlePeerEvent(gPeer, gRetainedGen, gRetainedEvent, gNowMs);
    gRetainedHeld = false;
    gRetainedGen = 0;
}
