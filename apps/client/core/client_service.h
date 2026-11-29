#pragma once

#include "process_manager.h"
#include "sysinfo.h"

#include "simcore/config.h"
#include "simcore/protocol.h"

#include <atomic>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <string>
#include <thread>

namespace ix { class WebSocket; }

namespace simclient {

enum class State { Stopped, Discovering, Connecting, Connected };
const char* toString(State state);

struct Orchestrator {
    std::string host;
    unsigned short agentPort = 0;
    unsigned short webPort = 0;
    std::string name;
};

struct Status {
    State state = State::Stopped;
    bool autoDiscovery = true;
    Orchestrator orchestrator;  // valid in Connecting / Connected
    std::string systemId;       // assigned by the orchestrator after register
    std::string machineId;      // empty: not part of the orchestrator's system
};

// Finds the orchestrator (static list or UDP discovery), keeps the control connection open,
// and rediscovers when it drops. On the connection: sends register + heartbeats, runs
// start_app / stop_app through the ProcessManager and reports every app_status back.
// Apps keep running while disconnected and are listed in the next register.
// No Qt: the UI observes it through the status callback.
class ClientService {
public:
    using StatusCallback = std::function<void(const Status&)>;  // called from a worker thread

    explicit ClientService(simcore::config::ClientConfig config);
    ~ClientService();

    void setStatusCallback(StatusCallback callback);  // call before start()
    void start();
    void stop();       // stops all apps (graceful, then kill), then disconnects
    void reconnect();  // drop the current connection and search again

    Status status() const;
    std::vector<simcore::protocol::AppStatus> apps() const { return processes_.list(); }

private:
    void run();
    bool connectTo(const Orchestrator& orch);   // returns true if the connection was established
    void waitFor(std::chrono::milliseconds d);
    void publish(State state, const Orchestrator& orch = {});
    void handle(const std::string& text);
    void onPower(const simcore::protocol::Power& cmd);
    void send(const simcore::protocol::AgentMessage& msg);

    simcore::config::ClientConfig config_;
    StatusCallback callback_;

    mutable std::mutex mutex_;
    std::condition_variable cv_;
    Status status_;
    bool connectionEnded_ = false;
    bool reconnectRequested_ = false;
    std::atomic<bool> running_{false};
    std::thread thread_;
    const std::string instanceId_;     // random, fixed for this process
    std::string lastAssignLog_;
    std::thread powerThread_;          // stops apps, then shuts down / restarts
    std::atomic<bool> powerPending_{false};        // avoids repeating the same identity warning on every reconnect

    std::mutex wsMutex_;
    ix::WebSocket* ws_ = nullptr;  // current connection once open, guarded by wsMutex_
    ProcessManager processes_;
    SystemMonitor monitor_;            // used by the connection thread only
};

} // namespace simclient
