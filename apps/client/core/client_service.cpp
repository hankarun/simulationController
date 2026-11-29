#include "client_service.h"

#include "power.h"

#include "simcore/discovery.h"
#include "simcore/netinfo.h"
#include "simcore/version.h"

#include <ixwebsocket/IXWebSocket.h>
#include <spdlog/spdlog.h>

#include <charconv>
#include <random>

namespace simclient {

using namespace std::chrono_literals;

const char* toString(State state) {
    switch (state) {
    case State::Stopped:     return "Stopped";
    case State::Discovering: return "Searching for orchestrator";
    case State::Connecting:  return "Connecting";
    case State::Connected:   return "Connected";
    }
    return "?";
}

namespace {

std::optional<Orchestrator> parseEndpoint(const std::string& text, unsigned short webPort) {
    const auto colon = text.rfind(':');
    if (colon == std::string::npos)
        return std::nullopt;
    Orchestrator o;
    o.host = text.substr(0, colon);
    const auto* begin = text.data() + colon + 1;
    const auto* end = text.data() + text.size();
    if (auto [p, ec] = std::from_chars(begin, end, o.agentPort); ec != std::errc{} || p != end)
        return std::nullopt;
    o.webPort = webPort;
    return o;
}

} // namespace

namespace proto = simcore::protocol;

namespace {
std::string randomId() {
    std::random_device rd;
    std::mt19937_64 gen((std::uint64_t(rd()) << 32) ^ rd());
    char buf[17];
    std::snprintf(buf, sizeof(buf), "%016llx", static_cast<unsigned long long>(gen()));
    return buf;
}
} // namespace

ClientService::ClientService(simcore::config::ClientConfig config)
    : config_(std::move(config)), instanceId_(randomId()), processes_(std::filesystem::path(config_.logDir) / "apps") {
    status_.autoDiscovery = config_.orchestrators.empty();
    processes_.setCallback([this](const proto::AppStatus& s) { send(s); });
}

ClientService::~ClientService() { stop(); }

void ClientService::setStatusCallback(StatusCallback callback) { callback_ = std::move(callback); }

void ClientService::start() {
    if (running_.exchange(true))
        return;
    thread_ = std::thread(&ClientService::run, this);
}

void ClientService::stop() {
    if (!running_)
        return;
    // Stop apps while still connected, so the orchestrator sees them go down.
    processes_.stopAll(std::chrono::seconds(5));
    if (!running_.exchange(false))
        return;
    cv_.notify_all();
    if (thread_.joinable())
        thread_.join();
    if (powerThread_.joinable())
        powerThread_.join();
}

void ClientService::reconnect() {
    {
        std::lock_guard lock(mutex_);
        reconnectRequested_ = true;
    }
    cv_.notify_all();
}

Status ClientService::status() const {
    std::lock_guard lock(mutex_);
    return status_;
}

void ClientService::publish(State state, const Orchestrator& orch) {
    Status copy;
    {
        std::lock_guard lock(mutex_);
        status_.state = state;
        status_.orchestrator = orch;
        copy = status_;
    }
    if (callback_)
        callback_(copy);
}

void ClientService::waitFor(std::chrono::milliseconds d) {
    std::unique_lock lock(mutex_);
    cv_.wait_for(lock, d, [this] { return !running_ || reconnectRequested_; });
    reconnectRequested_ = false;
}

void ClientService::run() {
    bool loggedNoAnswer = false;
    while (running_) {
        std::vector<Orchestrator> candidates;
        if (!config_.orchestrators.empty()) {
            for (const auto& addr : config_.orchestrators) {
                if (auto o = parseEndpoint(addr, config_.orchestratorWebPort))
                    candidates.push_back(*o);
                else
                    spdlog::error("invalid orchestrator address '{}', expected host:port", addr);
            }
        } else {
            publish(State::Discovering);
            for (auto& a : simcore::discovery::discover(std::chrono::milliseconds(config_.discoveryTimeoutMs),
                                                        config_.discoveryPort, config_.discoveryName))
                candidates.push_back({a.host, a.agentPort, a.webPort, a.name});

            if (candidates.empty()) {
                if (!loggedNoAnswer)
                    spdlog::info("no orchestrator answered on UDP {}, retrying every {} s",
                                 config_.discoveryPort, config_.retryIntervalS);
                loggedNoAnswer = true;
            } else {
                spdlog::info("discovered orchestrator '{}' at {}:{}", candidates.front().name,
                             candidates.front().host, candidates.front().agentPort);
                loggedNoAnswer = false;
            }
        }

        bool wasConnected = false;
        for (const auto& c : candidates) {
            if (!running_)
                break;
            if (connectTo(c)) {
                wasConnected = true;
                break;  // session ended: start over (rediscover; the orchestrator may have moved)
            }
        }
        if (running_)
            waitFor(wasConnected ? 1s : std::chrono::seconds(config_.retryIntervalS));
    }
    publish(State::Stopped);
}

bool ClientService::connectTo(const Orchestrator& orch) {
    publish(State::Connecting, orch);
    {
        std::lock_guard lock(mutex_);
        connectionEnded_ = false;
        reconnectRequested_ = false;
    }

    std::atomic<bool> opened{false};
    ix::WebSocket ws;
    ws.setUrl("ws://" + orch.host + ":" + std::to_string(orch.agentPort) + "/agent/control");
    ws.disableAutomaticReconnection();  // we handle reconnects so we can rediscover
    ws.setOnMessageCallback([&](const ix::WebSocketMessagePtr& msg) {
        switch (msg->type) {
        case ix::WebSocketMessageType::Open:
            opened = true;
            spdlog::info("connected to orchestrator {}:{}", orch.host, orch.agentPort);
            publish(State::Connected, orch);
            {
                proto::Register reg;
                reg.protocol = simcore::kProtocolMajor;
                reg.agentVersion = simcore::kVersion;
                reg.hostname = simcore::netinfo::hostName();
                reg.machine = config_.machine;
                reg.instanceId = instanceId_;
                reg.interfaces = simcore::netinfo::interfaces();
                reg.runningApps = processes_.running();
                ws.sendText(proto::encode(reg));
                std::lock_guard lock(wsMutex_);
                ws_ = &ws;
            }
            break;
        case ix::WebSocketMessageType::Message:
            handle(msg->str);
            break;
        case ix::WebSocketMessageType::Close:
        case ix::WebSocketMessageType::Error:
            if (msg->type == ix::WebSocketMessageType::Error)
                spdlog::warn("connection to {}:{} failed: {}", orch.host, orch.agentPort, msg->errorInfo.reason);
            else if (opened)
                spdlog::warn("disconnected from orchestrator ({} {})", msg->closeInfo.code, msg->closeInfo.reason);
            {
                std::lock_guard lock(wsMutex_);
                ws_ = nullptr;
            }
            {
                std::lock_guard lock(mutex_);
                connectionEnded_ = true;
            }
            cv_.notify_all();
            break;
        default:
            break;
        }
    });
    ws.start();

    std::uint64_t seq = 0;
    const auto metricsEvery = std::chrono::milliseconds(config_.metricsIntervalMs);
    auto nextMetrics = std::chrono::steady_clock::now();
    for (;;) {
        std::unique_lock lock(mutex_);
        const bool done = cv_.wait_for(lock, std::chrono::milliseconds(config_.heartbeatIntervalMs),
                                       [this] { return connectionEnded_ || !running_ || reconnectRequested_; });
        if (done) {
            if (reconnectRequested_)
                spdlog::info("reconnect requested");
            reconnectRequested_ = false;
            break;
        }
        lock.unlock();
        if (opened)
            send(proto::Heartbeat{++seq});
        // PC load for the controller's PC page (sampled here, so it is measured between reports).
        if (opened && metricsEvery.count() > 0 && std::chrono::steady_clock::now() >= nextMetrics) {
            nextMetrics = std::chrono::steady_clock::now() + metricsEvery;
            send(monitor_.sample());
        }
    }
    {
        std::lock_guard lock(wsMutex_);
        ws_ = nullptr;
    }
    ws.stop();
    {
        std::lock_guard lock(mutex_);
        status_.systemId.clear();
        status_.machineId.clear();
    }
    return opened;
}

void ClientService::send(const proto::AgentMessage& msg) {
    std::lock_guard lock(wsMutex_);
    if (ws_)
        ws_->sendText(proto::encode(msg));
}

void ClientService::handle(const std::string& text) {
    std::string error;
    auto msg = proto::decodeOrchMessage(text, &error);
    if (!msg) {
        spdlog::warn("ignoring bad message from orchestrator: {}", error);
        return;
    }
    if (const auto* a = std::get_if<proto::AssignIdentity>(&*msg)) {
        Status copy;
        {
            std::lock_guard lock(mutex_);
            status_.systemId = a->systemId;
            status_.machineId = a->machineId;
            copy = status_;
        }
        const std::string text = a->machineId.empty()
            ? "not assigned to a machine of system " + a->systemId + ": " +
                  (a->reason.empty() ? "add this PC's MAC or hostname to [machines]" : a->reason)
            : "registered as machine " + a->machineId + " of system " + a->systemId;
        if (text != lastAssignLog_) {  // reconnects repeat the same answer: log changes only
            if (a->machineId.empty())
                spdlog::warn("{}", text);
            else
                spdlog::info("{}", text);
            lastAssignLog_ = text;
        }
        if (callback_)
            callback_(copy);
    } else if (const auto* start = std::get_if<proto::StartApp>(&*msg)) {
        spdlog::info("start {}: {}", start->appName, start->path);
        processes_.start(*start);
    } else if (const auto* stop = std::get_if<proto::StopApp>(&*msg)) {
        spdlog::info("stop {}", stop->appName);
        processes_.stop(*stop);
    } else if (const auto* p = std::get_if<proto::Power>(&*msg)) {
        onPower(*p);
    }
}

void ClientService::onPower(const proto::Power& cmd) {
    const char* what = proto::toString(cmd.action);
    if (!config_.powerAllow) {
        spdlog::warn("{} requested, but power control is disabled ([power] allow = false)", what);
        send(proto::CommandResult{cmd.requestId, false, "power control is disabled on this PC ([power] allow = false)"});
        return;
    }
    if (powerPending_.exchange(true)) {
        send(proto::CommandResult{cmd.requestId, false, "a shutdown / restart is already in progress"});
        return;
    }
    spdlog::warn("{} requested by the orchestrator: stopping apps, then {} in {} s{}", what, what, cmd.delayS,
                 config_.powerSimulate ? " (simulated)" : "");
    send(proto::CommandResult{cmd.requestId, true, ""});
    if (powerThread_.joinable())
        powerThread_.join();
    powerThread_ = std::thread([this, cmd] {
        processes_.stopAll(std::chrono::seconds(10));
        for (unsigned i = 0; i < cmd.delayS * 10 && running_; ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
        if (!running_) {
            powerPending_ = false;
            return;
        }
        if (config_.powerSimulate) {
            spdlog::warn("simulated {}: [power] simulate = true, the PC stays on", proto::toString(cmd.action));
        } else if (auto err = power::execute(cmd.action)) {
            spdlog::error("{} failed: {}", proto::toString(cmd.action), *err);
            send(proto::CommandResult{cmd.requestId, false, *err});
        }
        powerPending_ = false;
    });
}

} // namespace simclient
