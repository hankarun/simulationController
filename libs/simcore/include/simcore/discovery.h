#pragma once

// LAN auto-discovery of the orchestrator over UDP (no IP needed in agent.toml).
//
//   client  --broadcast "SIMCONTROL/1 DISCOVER"-->  every IPv4 interface + 127.0.0.1, port 7099
//   orch    --unicast   "SIMCONTROL/1 ORCHESTRATOR name=.. agent_port=.. controller_port=.. web_port=.."--> client
//
// The client takes the orchestrator's IP from the reply's source address, so a multi-homed
// orchestrator automatically answers with the address that routes back to that client.
// Requires the socket subsystem to be initialised (ix::initNetSystem() on Windows).

#include <atomic>
#include <chrono>
#include <optional>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace simcore::discovery {

inline constexpr unsigned short kDefaultPort = 7099;

struct Announcement {
    std::string host;                 // filled in by the receiver from the packet source
    std::string name;
    unsigned short agentPort = 0;
    unsigned short controllerPort = 0;
    unsigned short webPort = 0;

    std::string agentEndpoint() const { return host + ":" + std::to_string(agentPort); }
};

// Wire format (exposed for tests).
std::string encodeQuery();
bool isQuery(std::string_view datagram);
std::string encodeAnnouncement(const Announcement& a);
std::optional<Announcement> parseAnnouncement(std::string_view datagram, std::string sourceHost);

// Orchestrator side: answers discovery queries on a background thread.
class Responder {
public:
    Responder(Announcement info, unsigned short port = kDefaultPort, std::string bindAddress = "0.0.0.0");
    ~Responder();
    Responder(const Responder&) = delete;
    Responder& operator=(const Responder&) = delete;

    bool start(std::string* error = nullptr);
    void stop();

private:
    void run();

    Announcement info_;
    unsigned short port_;
    std::string bindAddress_;
    std::intptr_t socket_ = -1;
    std::atomic<bool> running_{false};
    std::thread thread_;
};

// Client side: sends a query to the broadcast address of every IPv4 interface (and loopback),
// then collects replies until `timeout`. `nameFilter` empty = accept any orchestrator.
std::vector<Announcement> discover(std::chrono::milliseconds timeout,
                                   unsigned short port = kDefaultPort,
                                   std::string_view nameFilter = {});

// Wake-on-LAN: sends the magic packet for `mac` ("00:1a:...") to UDP port 9 on every broadcast
// target. The PC must have WoL enabled in BIOS/NIC settings and be on the same subnet.
bool wakeOnLan(const std::string& mac, std::string* error = nullptr);

// Broadcast targets used by discover(): per-interface directed broadcasts, 255.255.255.255, 127.0.0.1.
std::vector<std::string> broadcastTargets();

} // namespace simcore::discovery
