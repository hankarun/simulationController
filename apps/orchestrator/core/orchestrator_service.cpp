#include "orchestrator_service.h"

#include "web_assets.h"

#include "simcore/discovery.h"
#include "simcore/json.h"
#include "simcore/netinfo.h"
#include "simcore/version.h"

#include <httplib.h>
#include <ixwebsocket/IXWebSocketServer.h>
#include <nlohmann/json.hpp>
#include <spdlog/spdlog.h>

#include <algorithm>
#include <cctype>
#include <ctime>
#include <set>

namespace simorch {

namespace proto = simcore::protocol;
using nlohmann::json;
using namespace std::chrono_literals;

namespace {

bool iequals(std::string_view a, std::string_view b) {
    return a.size() == b.size() && std::equal(a.begin(), a.end(), b.begin(), [](char x, char y) {
               return std::tolower(static_cast<unsigned char>(x)) == std::tolower(static_cast<unsigned char>(y));
           });
}

std::string newSessionId() {
    static std::atomic<unsigned> counter{0};
    const auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
#ifdef _WIN32
    localtime_s(&tm, &t);
#else
    localtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y%m%d-%H%M%S", &tm);
    return std::string(buf) + "-" + std::to_string(++counter);
}

json sessionJson(const SessionSnapshot& s) {
    if (s.id.empty())
        return nullptr;
    json apps = json::array();
    for (const auto& a : s.apps) {
        apps.push_back({{"machine", a.machine},
                        {"app", a.app},
                        {"step", a.step},
                        {"state", proto::toString(a.status.state)},
                        {"pid", a.status.pid},
                        {"exit_code", a.status.exitCode},
                        {"message", a.status.message},
                        {"since_ms", a.status.sinceMs}});
    }
    return {{"id", s.id},           {"profile", s.profile}, {"station", s.station}, {"state", toString(s.state)},
            {"step", s.step},       {"total_steps", s.totalSteps},
            {"message", s.message}, {"started_ms", s.startedMs}, {"apps", apps}};
}

} // namespace

OrchestratorService::OrchestratorService(simcore::config::OrchestratorConfig config)
    : config_(std::move(config)) {
    sessions_ = std::make_unique<SessionManager>(
        [this](const std::string& m, const proto::OrchMessage& msg) { return sendTo(m, msg); },
        [this](const std::string& m) { return machineOnline(m); },
        [this] { changed(); });
}

OrchestratorService::~OrchestratorService() { stop(); }

void OrchestratorService::setEvents(Events events) { events_ = std::move(events); }

void OrchestratorService::changed() {
    {
        std::lock_guard lock(eventMutex_);
        ++version_;
    }
    eventCv_.notify_all();
}

bool OrchestratorService::start(std::string* error) {
    auto fail = [&](std::string msg) {
        spdlog::critical("{}", msg);
        if (error)
            *error = std::move(msg);
        stop();
        return false;
    };

    // ---- system config (profiles). A broken file is reported on the page, not fatal.
    if (config_.systemId.empty())
        spdlog::warn("no [system] id in orchestrator config: no session profiles");
    else if (auto err = reloadConfig())
        spdlog::error("config: {}", *err);
    {
        std::lock_guard lock(eventMutex_);
        stopping_ = false;
    }

    // ---- agent API (path ①)
    agentServer_ = std::make_unique<ix::WebSocketServer>(config_.agentPort, config_.bindAddress);
    agentServer_->setOnClientMessageCallback(
        [this](std::shared_ptr<ix::ConnectionState> state, ix::WebSocket& ws, const ix::WebSocketMessagePtr& msg) {
            switch (msg->type) {
            case ix::WebSocketMessageType::Open: {
                AgentInfo agent;
                agent.client = {state->getId(), state->getRemoteIp(), msg->openInfo.uri, std::chrono::system_clock::now()};
                agent.lastSeen = std::chrono::steady_clock::now();
                {
                    std::lock_guard lock(mutex_);
                    agents_[agent.client.id] = agent;
                    sockets_[agent.client.id] = &ws;
                }
                spdlog::info("client {} connected from {} ({})", agent.client.id, agent.client.remoteIp, agent.client.path);
                if (events_.clientConnected)
                    events_.clientConnected(agent.client);
                changed();
                break;
            }
            case ix::WebSocketMessageType::Close:
                onAgentClosed(state->getId());
                break;
            case ix::WebSocketMessageType::Message:
                onAgentMessage(state->getId(), ws, msg->str);
                break;
            default:
                break;
            }
        });
    if (auto [ok, err] = agentServer_->listen(); !ok)
        return fail("agent API: cannot listen on " + config_.bindAddress + ":" +
                    std::to_string(config_.agentPort) + ": " + err);
    agentServer_->start();
    spdlog::info("agent API listening on ws://{}:{}", config_.bindAddress, config_.agentPort);

    // ---- controller web app
    http_ = std::make_unique<httplib::Server>();
    auto serveAsset = [](const std::string& path, httplib::Response& res) {
        const auto* a = web::findAsset(path);
        if (!a) {
            res.status = 404;
            return;
        }
        res.set_content(reinterpret_cast<const char*>(a->data), a->size, a->mime);
        // Bootstrap files never change within a build; the page and app files may (dev).
        res.set_header("Cache-Control", path.starts_with("assets/bootstrap") ? "max-age=86400" : "no-cache");
    };
    http_->Get("/", [serveAsset](const httplib::Request&, httplib::Response& res) { serveAsset("index.html", res); });
    http_->Get(R"(/(assets/[A-Za-z0-9_./-]+))", [serveAsset](const httplib::Request& req, httplib::Response& res) {
        serveAsset(req.matches[1], res);
    });
    http_->Get("/api/status", [this](const httplib::Request&, httplib::Response& res) {
        res.set_content(statusJson(), "application/json");
    });
    // Live updates: one "data:" event with the full status whenever something changes
    // (and every 2 s for the log).
    http_->Get("/api/events", [this](const httplib::Request&, httplib::Response& res) {
        res.set_header("Cache-Control", "no-cache");
        res.set_chunked_content_provider(
            "text/event-stream", [this, last = std::uint64_t(-1)](std::size_t, httplib::DataSink& sink) mutable {
                {
                    std::unique_lock lock(eventMutex_);
                    eventCv_.wait_for(lock, 2s, [&] { return version_ != last || stopping_; });
                    if (stopping_)
                        return false;
                    last = version_;
                }
                const auto event = "data: " + statusJson() + "\n\n";
                return sink.write(event.data(), event.size());
            });
    });
    auto reply = [](httplib::Response& res, int status, const json& body) {
        res.status = status;
        res.set_content(body.dump(), "application/json");
    };
    http_->Post("/api/sessions", [this, reply](const httplib::Request& req, httplib::Response& res) {
        std::string profile, station;
        try {
            const auto body = json::parse(req.body);
            profile = body.value("profile", "");
            station = body.value("station", "");
        } catch (const std::exception&) {
            return reply(res, 400, {{"error", "body must be JSON: {\"profile\": \"name\", \"station\": \"trainer_a\"}"}});
        }
        std::string id;
        if (auto err = startSession(profile, station, &id))
            return reply(res, 409, {{"error", *err}});
        reply(res, 201, {{"id", id}});
    });
    http_->Delete(R"(/api/sessions/([^/]+))", [this, reply](const httplib::Request& req, httplib::Response& res) {
        if (auto err = stopSession(req.matches[1]))
            return reply(res, 404, {{"error", *err}});
        reply(res, 202, {{"id", req.matches[1]}});
    });
    // {"action": "shutdown" | "restart" | "wake", "machines": ["A1", ...] (empty = all), "force": false}
    http_->Post("/api/power", [this, reply](const httplib::Request& req, httplib::Response& res) {
        std::string action;
        std::vector<std::string> machines;
        bool force = false;
        try {
            const auto body = json::parse(req.body);
            action = body.value("action", "");
            machines = body.value("machines", std::vector<std::string>{});
            force = body.value("force", false);
        } catch (const std::exception&) {
            return reply(res, 400, {{"error", "body must be JSON: {\"action\": \"restart\", \"machines\": [\"A1\"]}"}});
        }
        if (action != "shutdown" && action != "restart" && action != "wake")
            return reply(res, 400, {{"error", "action must be shutdown, restart or wake"}});
        json results = json::array();
        bool anyOk = false;
        for (const auto& r : power(action, machines, force)) {
            results.push_back({{"machine", r.machine}, {"ok", r.ok}, {"message", r.message}});
            anyOk = anyOk || r.ok;
        }
        reply(res, anyOk || results.empty() ? 200 : 409, {{"results", results}});
    });
    http_->Post("/api/config/reload", [this, reply](const httplib::Request&, httplib::Response& res) {
        if (auto err = reloadConfig())
            return reply(res, 409, {{"error", *err}});
        reply(res, 200, {{"ok", true}});
    });
    if (!http_->bind_to_port(config_.bindAddress, config_.webPort))
        return fail("web: cannot listen on " + config_.bindAddress + ":" + std::to_string(config_.webPort));
    httpThread_ = std::thread([this] { http_->listen_after_bind(); });
    spdlog::info("controller on http://{}:{}/", config_.bindAddress, config_.webPort);

    // ---- discovery responder
    if (config_.discoveryEnabled) {
        simcore::discovery::Announcement info;
        info.name = config_.name;
        info.agentPort = config_.agentPort;
        info.controllerPort = config_.controllerPort;
        info.webPort = config_.webPort;
        responder_ = std::make_unique<simcore::discovery::Responder>(info, config_.discoveryPort, config_.bindAddress);
        std::string err;
        if (!responder_->start(&err))
            return fail("discovery: " + err);
        spdlog::info("discovery: answering on UDP {} as '{}'", config_.discoveryPort, config_.name);
    }

    {
        std::lock_guard lock(mutex_);
        running_ = true;
    }
    monitorThread_ = std::thread(&OrchestratorService::monitor, this);
    return true;
}

void OrchestratorService::stop() {
    bool wasRunning;
    {
        std::lock_guard lock(mutex_);
        wasRunning = running_;
        running_ = false;
    }
    // Stop the session while the agents are still connected.
    if (wasRunning && sessions_->anyActive()) {
        spdlog::info("stopping the running sessions before shutdown");
        sessions_->stopAllAndWait();
    }
    {
        std::lock_guard lock(eventMutex_);
        stopping_ = true;
    }
    eventCv_.notify_all();
    if (monitorThread_.joinable())
        monitorThread_.join();
    if (responder_)
        responder_->stop();
    if (http_)
        http_->stop();
    if (httpThread_.joinable())
        httpThread_.join();
    if (agentServer_)
        agentServer_->stop();
    responder_.reset();
    http_.reset();
    agentServer_.reset();
    {
        std::lock_guard lock(mutex_);
        agents_.clear();
        sockets_.clear();
    }
    if (wasRunning)
        spdlog::info("orchestrator stopped");
}

// ------------------------------------------------------------------ agents

std::string OrchestratorService::resolveMachine(const AgentInfo& agent) const {
    if (!system_)
        return {};
    if (!agent.requestedMachine.empty()) {
        if (system_->findMachine(agent.requestedMachine))
            return agent.requestedMachine;
        spdlog::warn("agent {} claims machine '{}', which is not in system {}", agent.hostname,
                     agent.requestedMachine, system_->id);
        return {};
    }
    for (const auto& m : system_->machines)
        for (const auto& i : agent.interfaces)
            if (!m.mac.empty() && m.mac == simcore::netinfo::normalizeMac(i.mac))
                return m.name;
    for (const auto& m : system_->machines)
        if (!m.hostname.empty() && iequals(m.hostname, agent.hostname))
            return m.name;
    return {};
}

void OrchestratorService::onAgentMessage(const std::string& connId, ix::WebSocket& ws, const std::string& text) {
    std::string error;
    auto msg = proto::decodeAgentMessage(text, &error);
    if (!msg) {
        spdlog::warn("client {}: bad message: {}", connId, error);
        return;
    }

    std::string machine;
    std::vector<proto::AppStatus> statuses;
    std::vector<const ix::WebSocket*> replaced;
    {
        std::lock_guard lock(mutex_);
        auto it = agents_.find(connId);
        if (it == agents_.end())
            return;
        auto& agent = it->second;
        agent.lastSeen = std::chrono::steady_clock::now();

        if (const auto* reg = std::get_if<proto::Register>(&*msg)) {
            if (reg->protocol != simcore::kProtocolMajor) {
                spdlog::error("client {} ({}) speaks protocol {}, expected {}: closing", connId, reg->hostname,
                              reg->protocol, simcore::kProtocolMajor);
                replaced.push_back(&ws);
            } else {
                agent.registered = true;
                agent.hostname = reg->hostname;
                agent.version = reg->agentVersion;
                agent.interfaces = reg->interfaces;
                agent.requestedMachine = reg->machine;
                agent.instanceId = reg->instanceId;
                for (const auto& a : reg->runningApps)
                    agent.apps[a.appName] = a;
                statuses = reg->runningApps;
                replaced = claimMachine(connId, agent);
                spdlog::info("client {}: {} (agent {}) registered as {}", connId, agent.hostname, agent.version,
                             agent.machine.empty() ? "unassigned (" + agent.unassignedReason + ")"
                                                   : "machine " + agent.machine);
                sendAssign(connId, agent);
            }
        } else if (const auto* mt = std::get_if<proto::Metrics>(&*msg)) {
            agent.metrics = *mt;
            agent.metricsAt = agent.lastSeen;
        } else if (const auto* st = std::get_if<proto::AppStatus>(&*msg)) {
            agent.apps[st->appName] = *st;
            statuses.push_back(*st);
        } else if (const auto* r = std::get_if<proto::CommandResult>(&*msg)) {
            if (auto it = pendingPower_.find(r->requestId); it != pendingPower_.end()) {
                const auto& m = it->second;
                const auto prev = powerNotes_[m].text;
                if (r->ok)
                    notePower(m, prev.substr(0, prev.find(" requested")) + " accepted: stopping apps", true);
                else
                    notePower(m, "refused: " + r->error, false);
                spdlog::log(r->ok ? spdlog::level::info : spdlog::level::warn, "machine {}: power {}", m,
                            r->ok ? "accepted" : "refused: " + r->error);
                if (!r->ok)
                    pendingPower_.erase(it);
            }
        }
        machine = agent.machine;
    }

    if (!replaced.empty())
        closeConnections(replaced, "replaced");
    if (!machine.empty())
        for (const auto& s : statuses)
            sessions_->onAppStatus(machine, s);
    // Heartbeats and metrics change nothing a client must see at once: the event stream sends
    // the full status every 2 s anyway.
    if (!std::holds_alternative<proto::Heartbeat>(*msg) && !std::holds_alternative<proto::Metrics>(*msg))
        changed();
}

std::vector<const ix::WebSocket*> OrchestratorService::claimMachine(const std::string& connId, AgentInfo& agent) {
    std::vector<const ix::WebSocket*> close;
    agent.machine.clear();
    const auto wanted = resolveMachine(agent);
    if (wanted.empty()) {
        agent.unassignedReason = !system_ ? "no system loaded"
                                 : !agent.requestedMachine.empty()
                                     ? "machine '" + agent.requestedMachine + "' is not in [machines] of system " + system_->id
                                     : "this PC's MAC addresses and hostname are not in [machines] of system " + system_->id;
        return close;
    }
    for (auto& [id, other] : agents_) {
        if (id == connId || other.machine != wanted)
            continue;
        if (!agent.instanceId.empty() && other.instanceId == agent.instanceId) {
            // Same agent process reconnected before its old connection timed out: move over.
            spdlog::info("machine {}: connection {} replaces {} (same agent)", wanted, connId, id);
            other.machine.clear();
            close.push_back(sockets_[id]);
        } else {
            // A second agent process for one machine (duplicate start, copied agent.toml):
            // keep the first, park this one until the first disconnects.
            agent.unassignedReason = "machine " + wanted + " is already connected from " + other.hostname + " (" +
                                     other.client.remoteIp + "); is a second agent running?";
            spdlog::warn("client {}: {}", connId, agent.unassignedReason);
            return close;
        }
    }
    agent.machine = wanted;
    agent.unassignedReason.clear();
    if (auto n = powerNotes_.find(wanted); n != powerNotes_.end() && n->second.text.find("went offline") != std::string::npos)
        notePower(wanted, "back online", true);
    return close;
}

void OrchestratorService::sendAssign(const std::string& connId, const AgentInfo& agent) {
    if (auto it = sockets_.find(connId); it != sockets_.end() && it->second)
        it->second->sendText(proto::encode(
            proto::AssignIdentity{system_ ? system_->id : "", agent.machine, agent.unassignedReason}));
}

void OrchestratorService::onAgentClosed(const std::string& connId) {
    std::string machine;
    std::string promoted;
    std::vector<proto::AppStatus> promotedApps;
    {
        std::lock_guard lock(mutex_);
        if (auto it = agents_.find(connId); it != agents_.end()) {
            machine = it->second.machine;
            agents_.erase(it);
        }
        sockets_.erase(connId);
        // Expected after a shutdown / restart request.
        for (auto it = pendingPower_.begin(); it != pendingPower_.end();) {
            if (it->second == machine && !machine.empty()) {
                const auto& t = powerNotes_[machine].text;
                notePower(machine, t.substr(0, t.find(' ')) + ": PC went offline", true);
                it = pendingPower_.erase(it);
            } else {
                ++it;
            }
        }
        // A parked agent waiting for this machine takes over.
        if (!machine.empty()) {
            for (auto& [id, other] : agents_) {
                if (other.registered && other.machine.empty() && resolveMachine(other) == machine) {
                    claimMachine(id, other);
                    sendAssign(id, other);
                    spdlog::info("client {} ({}) takes over machine {}", id, other.hostname, machine);
                    promoted = machine;
                    for (const auto& [n, s] : other.apps)
                        promotedApps.push_back(s);
                    break;
                }
            }
        }
    }
    spdlog::info("client {} disconnected{}", connId, machine.empty() ? "" : " (machine " + machine + ")");
    if (!machine.empty() && promoted.empty())
        sessions_->onMachineOffline(machine);
    for (const auto& s : promotedApps)
        sessions_->onAppStatus(promoted, s);
    if (events_.clientDisconnected)
        events_.clientDisconnected(connId);
    changed();
}

void OrchestratorService::closeConnections(const std::vector<const ix::WebSocket*>& sockets, const std::string& reason) {
    // Look the sockets up through the server so they stay alive while we close them
    // (the close callback takes mutex_, so it must not be held here).
    if (!agentServer_)
        return;
    for (const auto& client : agentServer_->getClients())
        if (std::find(sockets.begin(), sockets.end(), client.get()) != sockets.end())
            client->close(ix::WebSocketCloseConstants::kNormalClosureCode, reason);
}

bool OrchestratorService::sendTo(const std::string& machine, const proto::OrchMessage& msg) {
    const auto text = proto::encode(msg);
    std::lock_guard lock(mutex_);
    for (const auto& [id, agent] : agents_) {
        if (agent.machine == machine) {
            if (auto it = sockets_.find(id); it != sockets_.end() && it->second) {
                it->second->sendText(text);
                return true;
            }
        }
    }
    return false;
}

bool OrchestratorService::machineOnline(const std::string& machine) const {
    std::lock_guard lock(mutex_);
    return std::any_of(agents_.begin(), agents_.end(), [&](const auto& kv) { return kv.second.machine == machine; });
}

void OrchestratorService::monitor() {
    const auto timeout = std::chrono::milliseconds(config_.agentTimeoutMs);
    for (;;) {
        {
            std::unique_lock lock(eventMutex_);
            if (eventCv_.wait_for(lock, 500ms, [this] { return stopping_; }))
                return;
        }
        std::vector<const ix::WebSocket*> stale;
        {
            std::lock_guard lock(mutex_);
            const auto now = std::chrono::steady_clock::now();
            for (const auto& [id, agent] : agents_) {
                if (now - agent.lastSeen > timeout) {
                    spdlog::warn("client {} ({}): no heartbeat for {} ms, dropping", id, agent.hostname,
                                 config_.agentTimeoutMs);
                    stale.push_back(sockets_[id]);
                }
            }
        }
        if (!stale.empty())
            closeConnections(stale, "heartbeat timeout");
    }
}

// ------------------------------------------------------------------ sessions

std::optional<std::string> OrchestratorService::startSession(const std::string& profileName, const std::string& station,
                                                             std::string* sessionId) {
    simcore::config::Result<Plan> plan = simcore::config::ConfigError{""};
    {
        std::lock_guard lock(mutex_);
        if (!system_)
            return "no system loaded" + (systemError_.empty() ? std::string{} : ": " + systemError_);
        const auto* profile = system_->findProfile(profileName);
        if (!profile)
            return "unknown profile '" + profileName + "'";
        plan = buildPlan(*system_, *profile, newSessionId());
    }
    if (auto* err = std::get_if<simcore::config::ConfigError>(&plan))
        return "profile '" + profileName + "': " + err->message;
    auto& p = std::get<Plan>(plan);
    if (!station.empty())
        p.station = station;
    const auto id = p.sessionId;
    if (auto err = sessions_->start(std::move(p))) {
        spdlog::warn("cannot start profile '{}': {}", profileName, *err);
        return err;
    }
    if (sessionId)
        *sessionId = id;
    return std::nullopt;
}

std::optional<std::string> OrchestratorService::stopSession(const std::string& sessionId) {
    return sessions_->stop(sessionId);
}

std::optional<std::string> OrchestratorService::reloadConfig() {
    if (sessions_->anyActive())
        return std::string("cannot reload while a session is active");
    if (config_.systemId.empty())
        return std::string("no [system] id in orchestrator config");

    auto loaded = simcore::config::loadSystem(config_.configRoot, config_.systemId);
    std::optional<std::string> error;
    {
        std::lock_guard lock(mutex_);
        if (auto* err = std::get_if<simcore::config::ConfigError>(&loaded)) {
            systemError_ = err->message;
            error = err->message;
        } else {
            system_ = std::move(std::get<simcore::config::SystemConfig>(loaded));
            systemError_.clear();
            spdlog::info("system {}: {} machines, {} profiles", system_->id, system_->machines.size(),
                         system_->profiles.size());
            for (const auto& p : system_->profiles)
                if (!p.error.empty())
                    spdlog::warn("profile '{}' ({}): {}", p.name, p.source, p.error);
        }
    }
    if (!error) {
        // Match connected agents against the new [machines] and tell them their identity.
        std::lock_guard lock(mutex_);
        for (auto& [id, agent] : agents_)
            agent.machine.clear();
        for (auto& [id, agent] : agents_) {
            if (!agent.registered)
                continue;
            claimMachine(id, agent);  // first agent per machine keeps it
            sendAssign(id, agent);
        }
    }
    changed();
    return error;
}

// ------------------------------------------------------------------ power

void OrchestratorService::notePower(const std::string& machine, std::string text, bool ok) {
    powerNotes_[machine] = {std::move(text), ok, proto::nowMs()};
}

std::vector<PowerResult> OrchestratorService::power(const std::string& action, std::vector<std::string> machines,
                                                    bool force) {
    std::vector<PowerResult> out;
    std::vector<std::string> names;
    std::map<std::string, std::string> macs;
    {
        std::lock_guard lock(mutex_);
        if (!system_)
            return {{"", false, "no system loaded"}};
        for (const auto& m : system_->machines)
            macs[m.name] = m.mac;
        if (machines.empty())
            for (const auto& m : system_->machines)
                machines.push_back(m.name);
    }
    for (const auto& name : machines) {
        if (!macs.count(name)) {
            out.push_back({name, false, "not a machine of this system"});
            continue;
        }
        names.push_back(name);
    }

    for (const auto& name : names) {
        PowerResult r{name, false, ""};
        const bool online = machineOnline(name);
        if (action == "wake") {
            if (online) {
                r.ok = true;
                r.message = "already online";
            } else if (macs[name].empty()) {
                r.message = "no MAC address in [machines]: cannot send Wake-on-LAN";
            } else if (std::string err; !simcore::discovery::wakeOnLan(macs[name], &err)) {
                r.message = err;
            } else {
                r.ok = true;
                r.message = "wake-up packet sent to " + macs[name];
                spdlog::info("machine {}: Wake-on-LAN sent to {}", name, macs[name]);
                std::lock_guard lock(mutex_);
                notePower(name, "wake requested", true);
            }
            out.push_back(r);
            continue;
        }

        if (!online) {
            r.message = "offline";
            out.push_back(r);
            continue;
        }
        std::string stopped;
        if (auto h = sessions_->holder(name)) {
            if (!force) {
                r.message = "in session " + h->first + (h->second.empty() ? "" : " (" + h->second + ")") +
                            ": stop it first, or force";
                out.push_back(r);
                continue;
            }
            // Forced: end the session properly (reverse stop order) instead of leaving it
            // RUNNING with dead apps. The agent also stops its own apps before powering off.
            sessions_->stop(h->first);
            stopped = "; session " + h->first + " stopped";
        }
        proto::Power cmd;
        cmd.action = action == "shutdown" ? proto::PowerAction::Shutdown : proto::PowerAction::Restart;
        {
            std::lock_guard lock(mutex_);
            cmd.requestId = "p" + std::to_string(++powerSeq_);
            pendingPower_[cmd.requestId] = name;
            notePower(name, action + " requested", true);
        }
        if (sendTo(name, cmd)) {
            r.ok = true;
            r.message = action + " requested" + stopped;
            spdlog::warn("machine {}: {} requested{}", name, action, stopped);
        } else {
            r.message = "offline";
        }
        out.push_back(r);
    }
    changed();
    return out;
}

// ------------------------------------------------------------------ status

std::vector<AgentInfo> OrchestratorService::agents() const {
    std::lock_guard lock(mutex_);
    std::vector<AgentInfo> out;
    for (const auto& [id, a] : agents_)
        out.push_back(a);
    return out;
}

std::vector<ClientInfo> OrchestratorService::clients() const {
    std::vector<ClientInfo> out;
    for (const auto& a : agents())
        out.push_back(a.client);
    return out;
}

std::string OrchestratorService::localWebUrl() const {
    const std::string host = config_.bindAddress == "0.0.0.0" ? "localhost" : config_.bindAddress;
    return "http://" + host + ":" + std::to_string(config_.webPort) + "/";
}

std::string OrchestratorService::statusJson() const {
    const auto sessions = sessions_->sessions();

    json js;
    js["name"] = config_.name;
    js["version"] = simcore::kVersion;
    js["agentPort"] = config_.agentPort;
    js["discovery"] = config_.discoveryEnabled;
    js["discoveryPort"] = config_.discoveryPort;
    json sessionList = json::array();
    std::map<std::string, std::pair<std::string, std::string>> holders;  // machine -> {session, station}
    for (const auto& s : sessions) {
        sessionList.push_back(sessionJson(s));
        if (s.state == SessionState::Starting || s.state == SessionState::Running || s.state == SessionState::Stopping)
            for (const auto& a : s.apps)
                holders[a.machine] = {s.id, s.station};
    }
    js["sessions"] = sessionList;

    auto agentJson = [](const AgentInfo& a) {
        json apps = json::array();
        for (const auto& [name, s] : a.apps)
            apps.push_back(s);
        return json{{"id", a.client.id},
                    {"ip", a.client.remoteIp},
                    {"since", std::chrono::duration_cast<std::chrono::seconds>(a.client.since.time_since_epoch()).count()},
                    {"registered", a.registered},
                    {"hostname", a.hostname},
                    {"reason", a.unassignedReason},
                    {"version", a.version},
                    {"interfaces", a.interfaces},
                    {"apps", apps},
                    {"metrics", a.metrics ? json(*a.metrics) : json(nullptr)},
                    {"metrics_age_ms", a.metrics ? json(std::chrono::duration_cast<std::chrono::milliseconds>(
                                                            std::chrono::steady_clock::now() - a.metricsAt)
                                                            .count())
                                                 : json(nullptr)}};
    };

    std::lock_guard lock(mutex_);
    js["system"] = system_ ? json{{"id", system_->id}, {"description", system_->description}} : json(nullptr);
    js["systemError"] = systemError_;

    json profiles = json::array();
    if (system_) {
        for (const auto& p : system_->profiles) {
            json steps = json::array();
            if (auto s = simcore::config::startSteps(p); std::holds_alternative<std::vector<std::vector<const simcore::config::AppSpec*>>>(s)) {
                for (const auto& step : std::get<0>(s)) {
                    json apps = json::array();
                    for (const auto* a : step)
                        apps.push_back({{"app", a->name}, {"machine", a->machine}});
                    steps.push_back(apps);
                }
            }
            // Machines of this profile that an active session holds: Start would be refused.
            json busy = json::array();
            std::set<std::string> seen;
            for (const auto& a : p.apps) {
                if (auto h = holders.find(a.machine); h != holders.end() && seen.insert(a.machine).second)
                    busy.push_back({{"machine", a.machine}, {"session", h->second.first}, {"station", h->second.second}});
            }
            profiles.push_back({{"name", p.name}, {"description", p.description}, {"station", p.station},
                                {"error", p.error}, {"source", p.source}, {"steps", steps}, {"busy", busy}});
        }
    }
    js["profiles"] = profiles;
    std::set<std::string> stations;
    if (system_)
        for (const auto& p : system_->profiles)
            if (!p.station.empty())
                stations.insert(p.station);
    js["stations"] = stations;

    json machines = json::array();
    std::set<std::string> known;
    if (system_) {
        for (const auto& m : system_->machines) {
            known.insert(m.name);
            json entry{{"name", m.name}, {"mac", m.mac}, {"hostname", m.hostname}, {"agent", nullptr}, {"session", nullptr}, {"power", nullptr}};
            if (auto h = holders.find(m.name); h != holders.end())
                entry["session"] = {{"id", h->second.first}, {"station", h->second.second}};
            if (auto n = powerNotes_.find(m.name); n != powerNotes_.end())
                entry["power"] = {{"text", n->second.text}, {"ok", n->second.ok}, {"time_ms", n->second.timeMs}};
            for (const auto& [id, a] : agents_)
                if (a.machine == m.name)
                    entry["agent"] = agentJson(a);
            machines.push_back(entry);
        }
    }
    js["machines"] = machines;

    json unassigned = json::array();
    for (const auto& [id, a] : agents_)
        if (a.machine.empty() || !known.count(a.machine))
            unassigned.push_back(agentJson(a));
    js["unassigned"] = unassigned;
    js["clients"] = agents_.size();
    js["logs"] = json::parse(simcore::json::recentLogs());
    return js.dump();
}

} // namespace simorch
