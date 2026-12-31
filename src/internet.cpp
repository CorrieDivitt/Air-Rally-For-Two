// SPDX-License-Identifier: GPL-3.0-or-later
#include "internet.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

// ---- codes: address (32 bits), port (16), token (7), all stirred together, and 5 bits to notice a typing mistake
namespace {
constexpr char kLetters[] = "0123456789ABCDEFGHJKMNPQRSTVWXYZ";
constexpr uint64_t kMask = (1ull << 55) - 1, kStir1 = 0x2545F4914F6CDDull, kStir2 = 0x1B873593CC9E2Dull;
constexpr uint64_t inverse(uint64_t a) {   // modulo a power of two
    uint64_t x = a;
    for (int i = 0; i < 6; ++i) x *= 2 - a * x;
    return x;
}
uint64_t stir(uint64_t x) {
    x ^= x >> 28; x = x * kStir1 & kMask;
    x ^= x >> 28; x = x * kStir2 & kMask;
    return x ^ x >> 28;
}
uint64_t unstir(uint64_t x) {
    x ^= x >> 28; x = x * inverse(kStir2) & kMask;
    x ^= x >> 28; x = x * inverse(kStir1) & kMask;
    return x ^ x >> 28;
}
unsigned check(uint64_t x) { return static_cast<unsigned>((x + 0x9E37) * 0x9E3779B97F4A7C15ull >> 59); }
}  // namespace

bool privateAddress(uint32_t ip) {
    const uint32_t a = ntohl(ip);
    return a >> 24 == 10 || a >> 24 == 127 || a >> 24 == 0 || a >> 20 == 0xAC1 || a >> 16 == 0xC0A8 || a >> 16 == 0xA9FE || a >> 22 == 0x64400000u >> 22;
}

std::string encodeCode(const Code& c) {
    const uint64_t x = stir(static_cast<uint64_t>(ntohl(c.place.ip)) << 23 | static_cast<uint64_t>(c.place.port) << 7 | (c.token & 127));
    const uint64_t all = x << 5 | check(x);
    std::string s;
    for (int i = 11; i >= 0; --i) {
        s += kLetters[all >> 5 * i & 31];
        if (i == 8 || i == 4) s += '-';
    }
    return s;
}

std::string tidyCode(const std::string& typed) {
    std::string s;
    for (char c : typed) {
        if (c >= 'a' && c <= 'z') c = static_cast<char>(c - 32);
        if (c == 'O') c = '0';
        if (c == 'I' || c == 'L') c = '1';
        if (c == 'U') c = 'V';
        if (c && std::strchr(kLetters, c) && s.size() < 12) s += c;
    }
    return s;
}

std::optional<Code> decodeCode(const std::string& typed) {
    const std::string s = tidyCode(typed);
    if (s.size() != 12) return std::nullopt;
    uint64_t all = 0;
    for (char c : s) all = all << 5 | static_cast<uint64_t>(std::strchr(kLetters, c) - kLetters);
    if (check(all >> 5) != (all & 31)) return std::nullopt;
    const uint64_t x = unstir(all >> 5);
    Code c{{htonl(static_cast<uint32_t>(x >> 23)), static_cast<uint16_t>(x >> 7)}, static_cast<uint8_t>(x & 127)};
    const uint32_t first = static_cast<uint32_t>(x >> 47);
    if (first == 0 || first >= 224 || !c.place.port) return std::nullopt;   // nobody's address
    return c;
}

std::optional<Place> parsePlace(const std::string& s) {
    const size_t colon = s.find(':');
    in_addr ip{};
    if (colon == std::string::npos || inet_pton(AF_INET, s.substr(0, colon).c_str(), &ip) != 1) return std::nullopt;
    const int port = std::atoi(s.c_str() + colon + 1);
    if (port < 1 || port > 65535) return std::nullopt;
    return Place{ip.s_addr, static_cast<uint16_t>(port)};
}

// ---- STUN (RFC 5389), only the one question
std::vector<uint8_t> stunRequest(const uint8_t id[12]) {
    std::vector<uint8_t> d{0, 1, 0, 0, 0x21, 0x12, 0xA4, 0x42};
    d.insert(d.end(), id, id + 12);
    return d;
}

std::optional<Place> stunAnswer(const std::vector<uint8_t>& d, const uint8_t id[12]) {
    static const uint8_t head[] = {0x21, 0x12, 0xA4, 0x42};
    if (d.size() < 20 || d[0] != 1 || d[1] != 1 || std::memcmp(&d[4], head, 4) || std::memcmp(&d[8], id, 12)) return std::nullopt;
    for (size_t i = 20; i + 4 <= d.size();) {
        const int type = d[i] << 8 | d[i + 1];
        const size_t length = static_cast<size_t>(d[i + 2] << 8 | d[i + 3]);
        i += 4;
        if (i + length > d.size()) break;
        if (type == 0x20 && length >= 8 && d[i + 1] == 1) {
            uint8_t ip[4];
            for (int k = 0; k < 4; ++k) ip[k] = d[i + 4 + k] ^ head[k];
            Place p;
            std::memcpy(&p.ip, ip, 4);
            p.port = static_cast<uint16_t>((d[i + 2] ^ 0x21) << 8 | (d[i + 3] ^ 0x12));
            return p;
        }
        i += (length + 3) & ~size_t(3);
    }
    return std::nullopt;
}

// ---- the router (UPnP Internet Gateway Device)
namespace {
constexpr char kName[] = "Air Rally for two";
constexpr const char* kServers[][2] = {{"stun.cloudflare.com", "3478"}, {"stun.l.google.com", "19302"}};

sockaddr_in raw(const Place& p) {
    sockaddr_in a{};
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = p.ip;
    a.sin_port = htons(p.port);
    return a;
}
std::string ipText(uint32_t ip) {
    char b[32] = "";
    in_addr a{};
    a.s_addr = ip;
    inet_ntop(AF_INET, &a, b, sizeof b);
    return b;
}
bool ready(SOCKET s, bool write, int ms) {
    fd_set f, bad;
    FD_ZERO(&f); FD_ZERO(&bad);
    FD_SET(s, &f); FD_SET(s, &bad);
    timeval t{ms / 1000, ms % 1000 * 1000};
    return select(0, write ? nullptr : &f, write ? &f : nullptr, &bad, &t) > 0 && FD_ISSET(s, &f);
}
std::string lower(std::string s) {
    for (char& c : s) if (c >= 'A' && c <= 'Z') c = static_cast<char>(c + 32);
    return s;
}
std::string header(const std::string& message, const std::string& name) {
    const std::string low = lower(message);
    size_t i = low.find("\r\n" + name + ":");
    if (i == std::string::npos) return "";
    i += name.size() + 3;
    const size_t end = message.find("\r\n", i);
    while (i < end && message[i] == ' ') ++i;
    return message.substr(i, end == std::string::npos ? end : end - i);
}
std::string between(const std::string& s, const std::string& a, const std::string& b, size_t from = 0) {
    const size_t i = s.find(a, from), j = i == std::string::npos ? i : s.find(b, i + a.size());
    return j == std::string::npos ? "" : s.substr(i + a.size(), j - i - a.size());
}

// One small HTTP exchange. Returns the body; self is set to our own address on that network.
std::optional<std::string> http(const Place& at, const std::string& request, int& status, uint32_t& self) {
    const SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET) return std::nullopt;
    u_long on = 1;
    ioctlsocket(s, FIONBIO, &on);
    const sockaddr_in a = raw(at);
    connect(s, reinterpret_cast<const sockaddr*>(&a), sizeof a);
    std::string got;
    bool whole = false;
    if (ready(s, true, 2000)) {
        sockaddr_in me{};
        int size = sizeof me;
        if (!getsockname(s, reinterpret_cast<sockaddr*>(&me), &size)) self = me.sin_addr.s_addr;
        if (send(s, request.data(), static_cast<int>(request.size()), 0) == static_cast<int>(request.size())) {
            char b[4096];
            while (got.size() < 300000 && ready(s, false, 3000)) {
                const int n = recv(s, b, sizeof b, 0);
                if (n <= 0) { whole = n == 0; break; }
                got.append(b, n);
                const size_t end = got.find("\r\n\r\n");
                const std::string length = end == std::string::npos ? "" : header(got.substr(0, end + 2), "content-length");
                if (!length.empty() && got.size() >= end + 4 + std::strtoul(length.c_str(), nullptr, 10)) { whole = true; break; }
                if (end != std::string::npos && got.size() > 5 && got.compare(got.size() - 5, 5, "0\r\n\r\n") == 0) { whole = true; break; }
            }
        }
    }
    closesocket(s);
    const size_t end = got.find("\r\n\r\n");
    if (!whole || end == std::string::npos || got.compare(0, 5, "HTTP/")) return std::nullopt;
    const size_t space = got.find(' ');
    status = std::atoi(got.c_str() + (space == std::string::npos ? 0 : space));
    std::string body = got.substr(end + 4);
    if (lower(header(got.substr(0, end + 2), "transfer-encoding")).find("chunked") != std::string::npos) {
        std::string joined;
        for (size_t i = 0; i < body.size();) {
            const size_t n = std::strtoul(body.c_str() + i, nullptr, 16), line = body.find("\r\n", i);
            if (!n || line == std::string::npos || line + 2 + n > body.size()) break;
            joined += body.substr(line + 2, n);
            i = line + 2 + n + 2;
        }
        body = joined;
    }
    return body;
}

// Only an address on the machine that answered: a stranger's answer must not send us elsewhere.
bool splitUrl(const std::string& url, uint32_t ip, Place& at, std::string& path) {
    if (url.compare(0, 7, "http://")) return false;
    const size_t slash = url.find('/', 7);
    std::string host = url.substr(7, slash == std::string::npos ? slash : slash - 7);
    if (host.find(':') == std::string::npos) host += ":80";
    const auto p = parsePlace(host);
    if (!p || p->ip != ip) return false;
    at = *p;
    path = slash == std::string::npos ? "/" : url.substr(slash);
    return path.find_first_of("\r\n ") == std::string::npos;
}

std::vector<uint32_t> ownAddresses() {
    std::vector<uint32_t> out;
    ULONG size = 65536;
    std::vector<uint8_t> memory(size);
    auto* list = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(memory.data());
    if (GetAdaptersAddresses(AF_INET, 0, nullptr, list, &size) != NO_ERROR) return out;
    for (; list; list = list->Next)
        if (list->OperStatus == IfOperStatusUp && list->IfType != IF_TYPE_SOFTWARE_LOOPBACK)
            for (auto* u = list->FirstUnicastAddress; u; u = u->Next) out.push_back(reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr)->sin_addr.s_addr);
    return out;
}
}  // namespace

Internet::Internet(uint16_t port, bool openRouter, Test test) : port_(port), wanted_(openRouter), test_(std::move(test)), thread_([this] { run(); }) {}

Internet::~Internet() {
    stop();
    thread_.join();
}

void Internet::stop() {
    { std::lock_guard<std::mutex> lock(mutex_); stop_ = true; }
    wake_.notify_all();
}

bool Internet::wait(int ms) {
    std::unique_lock<std::mutex> lock(mutex_);
    return wake_.wait_for(lock, std::chrono::milliseconds(ms), [this] { return stop_; });
}

std::vector<Place> Internet::servers() { std::lock_guard<std::mutex> lock(mutex_); return servers_; }
Place Internet::outside() { std::lock_guard<std::mutex> lock(mutex_); return outside_; }

void Internet::run() {
    WSADATA w;
    if (WSAStartup(MAKEWORD(2, 2), &w)) { router_ = Router::Closed; done_ = true; return; }
    std::vector<Place> found = test_.servers;
    if (found.empty())
        for (const auto& s : kServers) {
            addrinfo hint{}, *list = nullptr;
            hint.ai_family = AF_INET;
            hint.ai_socktype = SOCK_DGRAM;
            if (getaddrinfo(s[0], s[1], &hint, &list) || !list) continue;
            const auto* a = reinterpret_cast<const sockaddr_in*>(list->ai_addr);
            found.push_back({a->sin_addr.s_addr, ntohs(a->sin_port)});
            freeaddrinfo(list);
        }
    { std::lock_guard<std::mutex> lock(mutex_); servers_ = found; }
    std::optional<Service> router;
    if (wanted_ && !test_.noRouter && !wait(0)) router = findRouter();
    const bool open = router && !wait(0) && openPort(*router);
    router_ = open ? Router::Open : Router::Closed;
    if (open) {
        while (!wait(40 * 60 * 1000)) if (ours_) openPort(*router);   // before the hour or two we asked for are over
        if (ours_) call(*router, "DeletePortMapping", "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(outside().port) + "</NewExternalPort><NewProtocol>UDP</NewProtocol>");
    }
    WSACleanup();
    done_ = true;
}

std::optional<Internet::Service> Internet::findRouter() {
    static const char* kinds[] = {"urn:schemas-upnp-org:device:InternetGatewayDevice:1", "urn:schemas-upnp-org:device:InternetGatewayDevice:2", "urn:schemas-upnp-org:service:WANIPConnection:1"};
    in_addr group{};
    inet_pton(AF_INET, "239.255.255.250", &group);
    const Place to = test_.router ? *test_.router : Place{group.s_addr, 1900};
    std::vector<SOCKET> sockets;
    for (uint32_t ip : test_.router ? std::vector<uint32_t>{INADDR_ANY} : ownAddresses()) {   // every network this PC is on
        const SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET) continue;
        const sockaddr_in a = raw({ip, 0});
        u_long on = 1;
        ioctlsocket(s, FIONBIO, &on);
        if (bind(s, reinterpret_cast<const sockaddr*>(&a), sizeof a)) { closesocket(s); continue; }
        sockets.push_back(s);
    }
    std::optional<Service> result;
    std::vector<std::string> seen;
    const sockaddr_in a = raw(to);
    for (int turn = 0; turn < 30 && !result && !wait(100); ++turn) {   // three seconds
        for (SOCKET s : sockets) {
            if (turn % 10 == 0)
                for (const char* kind : kinds) {
                    const std::string m = std::string("M-SEARCH * HTTP/1.1\r\nHOST: 239.255.255.250:1900\r\nMAN: \"ssdp:discover\"\r\nMX: 1\r\nST: ") + kind + "\r\n\r\n";
                    sendto(s, m.data(), static_cast<int>(m.size()), 0, reinterpret_cast<const sockaddr*>(&a), sizeof a);
                }
            char b[2048];
            sockaddr_in from{};
            int size = sizeof from;
            for (int n; !result && (n = recvfrom(s, b, sizeof b, 0, reinterpret_cast<sockaddr*>(&from), &size)) > 0; size = sizeof from) {
                const std::string url = header(std::string(b, n), "location");
                Service r;
                std::string path;
                if (url.empty() || std::find(seen.begin(), seen.end(), url) != seen.end() || !privateAddress(from.sin_addr.s_addr) || !splitUrl(url, from.sin_addr.s_addr, r.at, path)) continue;
                seen.push_back(url);
                int status = 0;
                const auto xml = http(r.at, "GET " + path + " HTTP/1.1\r\nHost: " + ipText(r.at.ip) + ":" + std::to_string(r.at.port) + "\r\nConnection: close\r\n\r\n", status, r.self);
                if (!xml || status != 200) continue;
                for (size_t i = 0; !result && (i = xml->find("<serviceType>", i)) != std::string::npos; ++i) {
                    r.type = between(*xml, "<serviceType>", "</serviceType>", i);
                    if (r.type.find(":WANIPConnection:") == std::string::npos && r.type.find(":WANPPPConnection:") == std::string::npos) continue;
                    if (r.type.size() > 100 || r.type.find_first_of("\r\n\"<&") != std::string::npos) continue;
                    std::string control = between(*xml, "<controlURL>", "</controlURL>", i);
                    const size_t junk = control.find_first_not_of(" \t\r\n");
                    control = junk == std::string::npos ? "" : control.substr(junk, control.find_last_not_of(" \t\r\n") - junk + 1);
                    if (control.compare(0, 7, "http://") == 0) {
                        if (!splitUrl(control, r.at.ip, r.at, r.path)) continue;
                    } else {
                        r.path = control.empty() || control[0] != '/' ? "/" + control : control;
                    }
                    if (r.path.find_first_of("\r\n ") == std::string::npos) result = r;
                }
            }
        }
    }
    for (SOCKET s : sockets) closesocket(s);
    return result;
}

std::optional<std::string> Internet::call(const Service& s, const char* action, const std::string& arguments, int* status) {
    const std::string body = "<?xml version=\"1.0\"?>\r\n<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\"><s:Body><u:" +
        std::string(action) + " xmlns:u=\"" + s.type + "\">" + arguments + "</u:" + action + "></s:Body></s:Envelope>\r\n";
    int code = 0;
    uint32_t self = 0;
    const auto answer = http(s.at, "POST " + s.path + " HTTP/1.1\r\nHost: " + ipText(s.at.ip) + ":" + std::to_string(s.at.port) +
        "\r\nContent-Type: text/xml; charset=\"utf-8\"\r\nSOAPAction: \"" + s.type + "#" + action + "\"\r\nConnection: close\r\nContent-Length: " + std::to_string(body.size()) + "\r\n\r\n" + body, code, self);
    if (status) *status = code == 200 ? 200 : answer ? std::atoi(between(*answer, "<errorCode>", "</errorCode>").c_str()) : 0;
    return code == 200 ? answer : std::nullopt;
}

bool Internet::openPort(const Service& s) {
    const auto outer = call(s, "GetExternalIPAddress", "");
    in_addr ip{};
    if (!outer || inet_pton(AF_INET, between(*outer, "<NewExternalIPAddress>", "</NewExternalIPAddress>").c_str(), &ip) != 1) return false;
    const std::string me = ipText(s.self);
    const uint16_t first = outside().port ? outside().port : port_;
    for (int i = 0; i < 4 && !wait(0); ++i) {
        const uint16_t port = static_cast<uint16_t>(first + i);
        const std::string which = "<NewRemoteHost></NewRemoteHost><NewExternalPort>" + std::to_string(port) + "</NewExternalPort><NewProtocol>UDP</NewProtocol>";
        bool open = false, ours = false;
        if (const auto there = call(s, "GetSpecificPortMappingEntry", which)) {
            const bool here = between(*there, "<NewInternalClient>", "</NewInternalClient>") == me && between(*there, "<NewInternalPort>", "</NewInternalPort>") == std::to_string(port_);
            if (!here) continue;                                     // another PC in this house uses it
            ours = between(*there, "<NewPortMappingDescription>", "</NewPortMappingDescription>") == kName;
            open = !ours;                                            // the owner has set it up by hand: leave it alone
        }
        for (const char* lease : {"7200", "0"}) {                    // some routers only know "until further notice"
            if (open) break;
            int status = 0;
            call(s, "AddPortMapping", which + "<NewInternalPort>" + std::to_string(port_) + "</NewInternalPort><NewInternalClient>" + me +
                 "</NewInternalClient><NewEnabled>1</NewEnabled><NewPortMappingDescription>" + kName + "</NewPortMappingDescription><NewLeaseDuration>" + lease + "</NewLeaseDuration>", &status);
            open = ours = status == 200;
            if (status != 725 && status != 402) break;
        }
        if (!open) continue;
        std::lock_guard<std::mutex> lock(mutex_);
        outside_ = {ip.s_addr, port};
        ours_ = ours;
        return true;
    }
    return false;
}
