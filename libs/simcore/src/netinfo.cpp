#include "simcore/netinfo.h"

#include <cctype>
#include <cstdio>
#include <map>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <iphlpapi.h>
#else
#include <arpa/inet.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <netinet/in.h>
#include <unistd.h>
#if defined(__APPLE__)
#include <net/if_dl.h>
#else
#include <netpacket/packet.h>
#endif
#endif

namespace simcore::netinfo {

namespace {

std::string formatMac(const unsigned char* bytes, std::size_t len) {
    if (len != 6)
        return {};
    bool allZero = true;
    for (std::size_t i = 0; i < len; ++i)
        allZero = allZero && bytes[i] == 0;
    if (allZero)
        return {};
    char buf[18];
    std::snprintf(buf, sizeof(buf), "%02x:%02x:%02x:%02x:%02x:%02x", bytes[0], bytes[1], bytes[2], bytes[3],
                  bytes[4], bytes[5]);
    return buf;
}

} // namespace

std::string hostName() {
    char buf[256] = {};
    if (gethostname(buf, sizeof(buf) - 1) != 0)
        return "unknown";
    return buf;
}

std::string normalizeMac(std::string_view text) {
    std::string hex;
    for (char c : text) {
        if (std::isxdigit(static_cast<unsigned char>(c)))
            hex += static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
        else if (c != ':' && c != '-' && c != '.')
            return {};
    }
    if (hex.size() != 12)
        return {};
    std::string out;
    for (std::size_t i = 0; i < 12; i += 2) {
        if (!out.empty())
            out += ':';
        out += hex.substr(i, 2);
    }
    return out;
}

std::vector<protocol::NetworkInterface> interfaces() {
    std::vector<protocol::NetworkInterface> out;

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
    if (rc != NO_ERROR)
        return out;
    for (auto* a = adapters; a; a = a->Next) {
        if (a->OperStatus != IfOperStatusUp || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK)
            continue;
        protocol::NetworkInterface ni;
        ni.mac = formatMac(a->PhysicalAddress, a->PhysicalAddressLength);
        if (ni.mac.empty())
            continue;
        char name[256] = {};
        WideCharToMultiByte(CP_UTF8, 0, a->FriendlyName, -1, name, sizeof(name) - 1, nullptr, nullptr);
        ni.name = name;
        for (auto* u = a->FirstUnicastAddress; u; u = u->Next) {
            char ip[INET_ADDRSTRLEN] = {};
            auto* sin = reinterpret_cast<sockaddr_in*>(u->Address.lpSockaddr);
            inet_ntop(AF_INET, &sin->sin_addr, ip, sizeof(ip));
            ni.ipv4.push_back(ip);
        }
        out.push_back(std::move(ni));
    }
#else
    ifaddrs* list = nullptr;
    if (getifaddrs(&list) != 0)
        return out;
    std::map<std::string, protocol::NetworkInterface> byName;  // getifaddrs lists one entry per address
    for (auto* i = list; i; i = i->ifa_next) {
        if (!i->ifa_addr || !(i->ifa_flags & IFF_UP) || (i->ifa_flags & IFF_LOOPBACK))
            continue;
        auto& ni = byName[i->ifa_name];
        ni.name = i->ifa_name;
        const int family = i->ifa_addr->sa_family;
        if (family == AF_INET) {
            char ip[INET_ADDRSTRLEN] = {};
            inet_ntop(AF_INET, &reinterpret_cast<sockaddr_in*>(i->ifa_addr)->sin_addr, ip, sizeof(ip));
            ni.ipv4.push_back(ip);
        }
#if defined(__APPLE__)
        else if (family == AF_LINK) {
            const auto* sdl = reinterpret_cast<const sockaddr_dl*>(i->ifa_addr);
            ni.mac = formatMac(reinterpret_cast<const unsigned char*>(LLADDR(sdl)), sdl->sdl_alen);
        }
#else
        else if (family == AF_PACKET) {
            const auto* sll = reinterpret_cast<const sockaddr_ll*>(i->ifa_addr);
            ni.mac = formatMac(sll->sll_addr, sll->sll_halen);
        }
#endif
    }
    freeifaddrs(list);
    for (auto& [name, ni] : byName) {
        if (!ni.mac.empty() && !ni.ipv4.empty())  // skip virtual/unused links without an address
            out.push_back(std::move(ni));
    }
#endif
    return out;
}

} // namespace simcore::netinfo
