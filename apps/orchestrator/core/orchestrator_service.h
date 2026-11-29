#pragma once

#include "session_manager.h"

#include "simcore/config.h"
#include "simcore/protocol.h"
#include "simcore/sessions.h"

#include <chrono>
#include <condition_variable>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

namespace ix { class WebSocketServer; class WebSocket; }
namespace httplib { class Server; }
namespace simcore::discovery { class Responder; }

namespace simorch {

struct ClientInfo {
    std::string id;
    std::string remoteIp;
    std::string path;
    std::chrono::system_clock::time_point since;
};

// A connected agent (one per WebSocket connection).
struct AgentInfo {
    ClientInfo client;
    bool registered = false;
    std::string hostname;
    std::string version;
    std::string machine;                                  // empty: not in the system's [machines]
    std::string requestedMachine;                         // [identity] machine from agent.toml
    std::string instanceId;                               // agent process id (see Register)
    std::string unassignedReason;                         // why machine is empty
    std::vector<simcore::protocol::NetworkInterface> interfaces;
    std::map<std::string, simcore::protocol::AppStatus> apps;
    std::chrono::steady_clock::time_point lastSeen;
    std::optional<simcore::protocol::Metrics> metrics;    // latest PC load report
    std::chrono::steady_clock::time_point metricsAt;
};

struct PowerResult {
    std::string machine;
    bool ok = false;
    std::string message;
};

// Agent WebSocket API + agent registry + sessions (several at once, machines reserved per
// session) + power control + UDP discovery responder + controller web app (HTTP + SSE). No Qt.
class OrchestratorService {
public:
    struct Events {  // called from worker threads
        std::function<void(const ClientInfo&)> clientConnected;
        std::function<void(const std::string& id)> clientDisconnected;
    };

    explicit OrchestratorService(simcore::config::OrchestratorConfig config);
    ~OrchestratorService();

    void setEvents(Events events);  // call before start()
    bool start(std::string* error);
    void stop();

    std::vector<ClientInfo> clients() const;
    std::vector<AgentInfo> agents() const;
    const simcore::config::OrchestratorConfig& config() const { return config_; }
    std::string localWebUrl() const;

    // Controller operations (also used by the web API). Return an error message on failure.
    // `station`: who starts it (trainer); empty = the profile's station.
    std::optional<std::string> startSession(const std::string& profile, const std::string& station = {},
                                            std::string* sessionId = nullptr);
    std::optional<std::string> stopSession(const std::string& sessionId);
    std::optional<std::string> reloadConfig();
    std::vector<SessionSnapshot> sessions() const { return sessions_->sessions(); }

    // action: "shutdown", "restart" or "wake". Empty `machines` = every machine of the system.
    // Machines in an active session are refused unless `force`.
    std::vector<PowerResult> power(const std::string& action, std::vector<std::string> machines, bool force);

    std::string statusJson() const;

private:
    void onAgentMessage(const std::string& connId, ix::WebSocket& ws, const std::string& text);
    void onAgentClosed(const std::string& connId);
    // Machine name for an agent: its [identity] override, else MAC, else hostname. Caller holds mutex_.
    std::string resolveMachine(const AgentInfo& agent) const;
    // Claims the resolved machine for `connId` unless another live agent process holds it.
    // Returns connections to close (an older connection of the same agent process). Caller holds mutex_.
    std::vector<const ix::WebSocket*> claimMachine(const std::string& connId, AgentInfo& agent);
    void sendAssign(const std::string& connId, const AgentInfo& agent);  // caller holds mutex_
    bool sendTo(const std::string& machine, const simcore::protocol::OrchMessage& msg);
    bool machineOnline(const std::string& machine) const;
    void closeConnections(const std::vector<const ix::WebSocket*>& sockets, const std::string& reason);
    void monitor();
    void changed();  // wakes the live page streams

    simcore::config::OrchestratorConfig config_;
    Events events_;

    std::unique_ptr<ix::WebSocketServer> agentServer_;
    std::unique_ptr<simcore::discovery::Responder> responder_;
    std::unique_ptr<httplib::Server> http_;
    std::thread httpThread_;
    std::thread monitorThread_;

    struct PowerNote {
        std::string text;
        bool ok = true;
        std::int64_t timeMs = 0;
    };
    void notePower(const std::string& machine, std::string text, bool ok);  // caller holds mutex_

    mutable std::mutex mutex_;  // never held while calling into sessions_
    std::optional<simcore::config::SystemConfig> system_;
    std::string systemError_;
    std::map<std::string, AgentInfo> agents_;            // by connection id
    std::map<std::string, ix::WebSocket*> sockets_;      // by connection id, valid until close
    std::unique_ptr<SessionManager> sessions_;
    std::map<std::string, PowerNote> powerNotes_;        // by machine: last power action / result
    std::map<std::string, std::string> pendingPower_;    // request id -> machine
    std::uint64_t powerSeq_ = 0;
    bool running_ = false;

    mutable std::mutex eventMutex_;
    std::condition_variable eventCv_;
    std::uint64_t version_ = 0;
    bool stopping_ = false;
};

} // namespace simorch
