#include "simcore/discovery.h"

#include <spdlog/spdlog.h>

#include <algorithm>
#include <array>
#include <charconv>
#include <cstdio>
#include <cstring>
#include <set>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
using socket_t = SOCKET;
static constexpr socket_t kInvalidSocket = INVALID_SOCKET;
static void closeSocket(socket_t s) { closesocket(s); }
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <sys/select.h>
#include <sys/socket.h>
#include <unistd.h>
using socket_t = int;
static constexpr socket_t kInvalidSocket = -1;
static void closeSocket(socket_t s) { ::close(s); }
#endif

namespace simcore::discovery {

namespace {

constexpr std::string_view kQuery = "SIMCONTROL/1 DISCOVER";
constexpr std::string_view kReply = "SIMCONTROL/1 ORCHESTRATOR";

std::string lastSocketError() {
#ifdef _WIN32
    return "WSA error " + std::to_string(WSAGetLastError());
#else
    return std::strerror(errno);
#endif
}

bool makeSockaddr(const std::string& host, unsigned short port, sockaddr_in& out) {
    std::memset(&out, 0, sizeof(out));
    out.sin_family = AF_INET;
    out.sin_port = htons(port);
    return inet_pton(AF_INET, host.c_str(), &out.sin_addr) == 1;
}

std::string toString(const sockaddr_in& addr) {
    char buf[INET_ADDRSTRLEN] = {};
    inet_ntop(AF_INET, &addr.sin_addr, buf, sizeof(buf));
    return buf;
}

// Waits until the socket is readable or the timeout passes.
bool waitReadable(socket_t s, std::chrono::milliseconds timeout) {
    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(s, &fds);
    timeval tv{};
    tv.tv_sec = static_cast<long>(timeout.count() / 1000);
    tv.tv_usec = static_cast<long>((timeout.count() % 1000) * 1000);
    return select(static_cast<int>(s) + 1, &fds, nullptr, nullptr, &tv) > 0;
}

template <typename T>
bool parseNumber(std::string_view text, T& out) {
    auto [ptr, ec] = std::from_chars(text.data(), text.data() + text.size(), out);
    return ec == std::errc{} && ptr == text.data() + text.size();
}

} // namespace

// ------------------------------------------------------------------ wire format

std::string encodeQuery() { return std::string(kQuery); }

bool isQuery(std::string_view datagram) { return datagram == kQuery; }

std::string encodeAnnouncement(const Announcement& a) {
    // Names must not contain spaces; they are site identifiers like "site-1".
    return std::string(kReply) + " name=" + a.name + " agent_port=" + std::to_string(a.agentPort) +
           " controller_port=" + std::to_string(a.controllerPort) + " web_port=" + std::to_string(a.webPort);
}

std::optional<Announcement> parseAnnouncement(std::string_view datagram, std::string sourceHost) {
    if (!datagram.starts_with(kReply))
        return std::nullopt;
    datagram.remove_prefix(kReply.size());

    Announcement a;
    a.host = std::move(sourceHost);
    while (!datagram.empty()) {
        while (!datagram.empty() && datagram.front() == ' ')
            datagram.remove_prefix(1);
        const auto end = std::min(datagram.find(' '), datagram.size());
        const auto token = datagram.substr(0, end);
        datagram.remove_prefix(end);

        const auto eq = token.find('=');
        if (eq == std::string_view::npos)
            continue;  // ignore unknown tokens: keeps newer orchestrators compatible
        const auto key = token.substr(0, eq);
        const auto value = token.substr(eq + 1);
        if (key == "name")
            a.name = std::string(value);
        else if (key == "agent_port" && !parseNumber(value, a.agentPort))
            return std::nullopt;
        else if (key == "controller_port" && !parseNumber(value, a.controllerPort))
            return std::nullopt;
        else if (key == "web_port" && !parseNumber(value, a.webPort))
            return std::nullopt;
    }
    if (a.agentPort == 0)
        return std::nullopt;
    return a;
}

// ------------------------------------------------------------------ interfaces

std::vector<std::string> broadcastTargets() {
    std::set<std::string> targets;

#ifdef _WIN32
    ULONG size = 16 * 1024;
    std::vector<unsigned char> buf(size);
    auto* adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
    const ULONG flags = GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER;
    ULONG rc = GetAdaptersAddresses(AF_INET, flags, nullptr, adapters, &size);
    if (rc == ERROR_BUFFER_OVERFLOW) {
        buf.resize(size);
        adapters = reinterpret_cast<IP_ADAPTER_ADDRESSES*>(buf.data());
        rc = GetAdaptersAddresses(AF_INET, flags, nullptr, adapters, &size);
    }
    if (rc == NO_ERROR) {
        for (auto* a = adapters; a; a = a->Next) {
            if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
                continue;
            for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
                auto* sin = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr);
                const ULONG prefix = u->OnLinkPrefixLength;
                if (prefix == 0 || prefix > 32)
                    continue;
                const ULONG mask = prefix == 32 ? 0xFFFFFFFFu : htonl(~(0xFFFFFFFFu >> prefix));
                sockaddr_in bc = *sin;
                bc.sin_addr.s_addr = sin->sin_addr.s_addr | ~mask;
                targets.insert(toString(bc));
            }
        }
    }
#else
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) == 0) {
        for (auto* i = list; i; i = i->ifa_next) {
            if (!i->ifa_addr || i->ifa_addr->sa_family != AF_INET)
                continue;
            if (!(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK) || !(i->ifa_flags & IFF_BROADCAST))
                continue;
            if (i->ifa_broadaddr)
                targets.insert(toString(*reinterpret_cast<sockaddr_in*>(i->ifa_broadaddr)));
        }
        freeifaddrs(list);
    }
#endif

    targets.insert("255.255.255.255");
    targets.insert("127.0.0.1");  // orchestrator on the same PC
    return {targets.begin(), targets.end()};
}

// ------------------------------------------------------------------ wake-on-lan

bool wakeOnLan(const std::string& mac, std::string* error) {
    auto fail = [&](std::string msg) {
        if (error)
            *error = std::move(msg);
        return false;
    };
    unsigned char bytes[6];
    unsigned v[6];
    if (std::sscanf(mac.c_str(), "%2x:%2x:%2x:%2x:%2x:%2x", &v[0], &v[1], &v[2], &v[3], &v[4], &v[5]) != 6)
        return fail("invalid MAC address '" + mac + "'");
    for (int i = 0; i < 6; ++i)
        bytes[i] = static_cast<unsigned char>(v[i]);

    std::array<unsigned char, 102> packet{};
    std::fill_n(packet.begin(), 6, 0xFF);
    for (int r = 0; r < 16; ++r)
        std::memcpy(packet.data() + 6 + r * 6, bytes, 6);

    socket_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kInvalidSocket)
        return fail("socket(): " + lastSocketError());
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&yes), sizeof(yes));
    int sent = 0;
    for (const auto& target : broadcastTargets()) {
        if (target == "127.0.0.1")
            continue;
        sockaddr_in to{};
        if (!makeSockaddr(target, 9, to))
            continue;
        if (sendto(s, reinterpret_cast<const char*>(packet.data()), static_cast<int>(packet.size()), 0,
                   reinterpret_cast<sockaddr*>(&to), sizeof(to)) >= 0)
            ++sent;
    }
    closeSocket(s);
    if (sent == 0)
        return fail("could not send the wake-up packet on any interface");
    return true;
}

// ------------------------------------------------------------------ client

std::vector<Announcement> discover(std::chrono::milliseconds timeout, unsigned short port,
                                   std::string_view nameFilter) {
    std::vector<Announcement> found;

    socket_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kInvalidSocket) {
        spdlog::warn("discovery: socket() failed: {}", lastSocketError());
        return found;
    }
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char*>(&yes), sizeof(yes));

    sockaddr_in local{};
    local.sin_family = AF_INET;
    local.sin_addr.s_addr = htonl(INADDR_ANY);
    local.sin_port = 0;
    if (bind(s, reinterpret_cast<sockaddr*>(&local), sizeof(local)) != 0) {
        spdlog::warn("discovery: bind() failed: {}", lastSocketError());
        closeSocket(s);
        return found;
    }

    const auto query = encodeQuery();
    for (const auto& target : broadcastTargets()) {
        sockaddr_in to{};
        if (!makeSockaddr(target, port, to))
            continue;
        if (sendto(s, query.data(), static_cast<int>(query.size()), 0, reinterpret_cast<sockaddr*>(&to),
                   sizeof(to)) < 0)
            spdlog::debug("discovery: sendto {} failed: {}", target, lastSocketError());
    }

    const auto deadline = std::chrono::steady_clock::now() + timeout;
    std::set<std::string> seen;
    std::array<char, 1500> buf{};
    for (;;) {
        const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(
            deadline - std::chrono::steady_clock::now());
        if (left.count() <= 0 || !waitReadable(s, left))
            break;

        sockaddr_in from{};
        socklen_t fromLen = sizeof(from);
        const auto n = recvfrom(s, buf.data(), static_cast<int>(buf.size()), 0,
                                reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (n <= 0)
            continue;

        auto a = parseAnnouncement(std::string_view(buf.data(), static_cast<std::size_t>(n)), toString(from));
        if (!a || (!nameFilter.empty() && a->name != nameFilter))
            continue;
        // Same orchestrator may answer via several broadcast targets (e.g. LAN and loopback).
        if (seen.insert(a->name + "|" + a->agentEndpoint()).second)
            found.push_back(std::move(*a));
    }

    closeSocket(s);
    return found;
}

// ------------------------------------------------------------------ orchestrator

Responder::Responder(Announcement info, unsigned short port, std::string bindAddress)
    : info_(std::move(info)), port_(port), bindAddress_(std::move(bindAddress)) {}

Responder::~Responder() { stop(); }

bool Responder::start(std::string* error) {
    auto fail = [&](std::string msg) {
        if (error)
            *error = std::move(msg);
        return false;
    };

    socket_t s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == kInvalidSocket)
        return fail("socket(): " + lastSocketError());

    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));

    sockaddr_in addr{};
    if (!makeSockaddr(bindAddress_, port_, addr)) {
        closeSocket(s);
        return fail("invalid bind address " + bindAddress_);
    }
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0) {
        auto msg = "bind " + bindAddress_ + ":" + std::to_string(port_) + ": " + lastSocketError();
        closeSocket(s);
        return fail(std::move(msg));
    }

    socket_ = static_cast<std::intptr_t>(s);
    running_ = true;
    thread_ = std::thread(&Responder::run, this);
    return true;
}

void Responder::stop() {
    if (!running_.exchange(false))
        return;
    if (thread_.joinable())
        thread_.join();
    closeSocket(static_cast<socket_t>(socket_));
    socket_ = -1;
}

void Responder::run() {
    const auto s = static_cast<socket_t>(socket_);
    const auto reply = encodeAnnouncement(info_);
    std::array<char, 512> buf{};

    while (running_) {
        if (!waitReadable(s, std::chrono::milliseconds(200)))
            continue;  // timeout: re-check running_

        sockaddr_in from{};
        socklen_t fromLen = sizeof(from);
        const auto n = recvfrom(s, buf.data(), static_cast<int>(buf.size()), 0,
                                reinterpret_cast<sockaddr*>(&from), &fromLen);
        if (n <= 0 || !isQuery(std::string_view(buf.data(), static_cast<std::size_t>(n))))
            continue;

        spdlog::debug("discovery: query from {}:{}", toString(from), ntohs(from.sin_port));
        sendto(s, reply.data(), static_cast<int>(reply.size()), 0, reinterpret_cast<sockaddr*>(&from),
               fromLen);
    }
}

} // namespace simcore::discovery
