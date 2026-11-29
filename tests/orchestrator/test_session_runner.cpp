#include "session_plan.h"
#include "session_runner.h"

#include <gtest/gtest.h>

#include <condition_variable>
#include <mutex>
#include <set>

using namespace simorch;
using namespace simcore::protocol;
using namespace std::chrono_literals;

namespace {

// Fake agents: answer start_app / stop_app immediately through runner.onAppStatus.
class FakeAgents {
public:
    std::set<std::string> online{"SERVER", "A1", "A2"};
    std::set<std::string> failing;       // apps that answer FAILED to start_app
    std::set<std::string> silentStop;    // apps that never answer stop_app
    SessionRunner* runner = nullptr;

    bool send(const std::string& machine, const OrchMessage& msg) {
        if (!online.count(machine))
            return false;
        if (const auto* s = std::get_if<StartApp>(&msg)) {
            log("start " + s->appName);
            reply(machine, s->appName, s->sessionId, AppState::Starting);
            reply(machine, s->appName, s->sessionId, failing.count(s->appName) ? AppState::Failed : AppState::Ready);
        } else if (const auto* s = std::get_if<StopApp>(&msg)) {
            log("stop " + s->appName);
            if (!silentStop.count(s->appName))
                reply(machine, s->appName, "", AppState::Stopped);  // like the agent's "not running" answer
        }
        return true;
    }

    std::vector<std::string> events() {
        std::lock_guard lock(mutex_);
        return events_;
    }

private:
    void reply(const std::string& machine, const std::string& app, const std::string& session, AppState st) {
        AppStatus s;
        s.appName = app;
        s.sessionId = session;
        s.state = st;
        runner->onAppStatus(machine, s);
    }
    void log(std::string e) {
        std::lock_guard lock(mutex_);
        events_.push_back(std::move(e));
    }
    std::mutex mutex_;
    std::vector<std::string> events_;
};

PlannedApp app(std::string machine, std::string name) {
    PlannedApp p;
    p.machine = std::move(machine);
    p.start.appName = std::move(name);
    p.start.path = "x";
    p.stopTimeoutS = 1;
    return p;
}

Plan plan(simcore::config::StartFailurePolicy policy = simcore::config::StartFailurePolicy::StopAll) {
    Plan p;
    p.sessionId = "s1";
    p.profile = "solo";
    p.onStartFailure = policy;
    p.steps = {{app("SERVER", "server")}, {app("A1", "visual"), app("A2", "sound")}, {app("A1", "host")}};
    p.steps[0][0].start.sessionId = p.sessionId;
    for (auto& step : p.steps)
        for (auto& a : step)
            a.start.sessionId = p.sessionId;
    return p;
}

struct RunnerTest : ::testing::Test {
    FakeAgents agents;
    std::mutex mutex;
    std::condition_variable cv;
    SessionRunner runner{[this](const std::string& m, const OrchMessage& msg) { return agents.send(m, msg); },
                         [this](const std::string& m) { return agents.online.count(m) > 0; },
                         [this] { cv.notify_all(); },
                         RunnerTiming{300ms, 300ms}};

    void SetUp() override { agents.runner = &runner; }

    bool waitState(SessionState st, std::chrono::milliseconds timeout = 3s) {
        std::unique_lock lock(mutex);
        return cv.wait_for(lock, timeout, [&] { return runner.snapshot().state == st && !(st != SessionState::Running && runner.active()); });
    }
};

} // namespace

TEST_F(RunnerTest, StartsInStepOrderAndStopsInReverse) {
    ASSERT_FALSE(runner.start(plan()));
    ASSERT_TRUE(waitState(SessionState::Running));
    auto snap = runner.snapshot();
    for (const auto& a : snap.apps)
        EXPECT_EQ(a.status.state, AppState::Ready) << a.app;

    EXPECT_TRUE(runner.stop("s1"));
    ASSERT_TRUE(waitState(SessionState::Stopped));
    EXPECT_EQ(agents.events(), (std::vector<std::string>{"start server", "start visual", "start sound", "start host",
                                                          "stop host", "stop visual", "stop sound", "stop server"}));
    EXPECT_FALSE(runner.active());
}

TEST_F(RunnerTest, RejectsOfflineMachinesAndSecondSession) {
    agents.online.erase("A2");
    auto err = runner.start(plan());
    ASSERT_TRUE(err);
    EXPECT_NE(err->find("A2"), std::string::npos);

    agents.online.insert("A2");
    ASSERT_FALSE(runner.start(plan()));
    ASSERT_TRUE(waitState(SessionState::Running));
    auto busy = runner.start(plan());
    ASSERT_TRUE(busy);
    EXPECT_NE(busy->find("s1"), std::string::npos);
}

TEST_F(RunnerTest, FailureStopsAlreadyStartedApps) {
    agents.failing = {"sound"};
    ASSERT_FALSE(runner.start(plan()));
    ASSERT_TRUE(waitState(SessionState::Failed));
    const auto snap = runner.snapshot();
    EXPECT_NE(snap.message.find("sound"), std::string::npos) << snap.message;
    // host (step 3) never started; visual + server stopped in reverse order.
    EXPECT_EQ(agents.events(), (std::vector<std::string>{"start server", "start visual", "start sound",
                                                          "stop visual", "stop server"}));
}

TEST_F(RunnerTest, KeepRunningLeavesAppsUntilStop) {
    agents.failing = {"sound"};
    ASSERT_FALSE(runner.start(plan(simcore::config::StartFailurePolicy::KeepRunning)));
    {
        std::unique_lock lock(mutex);
        ASSERT_TRUE(cv.wait_for(lock, 3s, [&] { return runner.snapshot().state == SessionState::Failed; }));
    }
    EXPECT_TRUE(runner.active());  // still owns the running apps
    EXPECT_EQ(agents.events().size(), 3u);
    EXPECT_TRUE(runner.stop(""));
    ASSERT_TRUE(waitState(SessionState::Stopped));
    EXPECT_EQ(agents.events().back(), "stop server");
}

TEST_F(RunnerTest, CrashWhileRunningIsReported) {
    ASSERT_FALSE(runner.start(plan()));
    ASSERT_TRUE(waitState(SessionState::Running));
    AppStatus crash;
    crash.appName = "visual";
    crash.sessionId = "s1";
    crash.state = AppState::Crashed;
    crash.message = "exit code 3";
    runner.onAppStatus("A1", crash);
    auto snap = runner.snapshot();
    EXPECT_EQ(snap.state, SessionState::Running);
    EXPECT_NE(snap.message.find("visual"), std::string::npos);

    // Reports for another session are ignored.
    crash.appName = "sound";
    crash.sessionId = "old";
    runner.onAppStatus("A2", crash);
    for (const auto& a : runner.snapshot().apps)
        if (a.app == "sound")
            EXPECT_EQ(a.status.state, AppState::Ready);
}

TEST_F(RunnerTest, StopWithoutAnswerTimesOut) {
    agents.silentStop = {"host"};
    ASSERT_FALSE(runner.start(plan()));
    ASSERT_TRUE(waitState(SessionState::Running));
    runner.stop("s1");
    ASSERT_TRUE(waitState(SessionState::Stopped, 5s));
    for (const auto& a : runner.snapshot().apps)
        if (a.app == "host")
            EXPECT_EQ(a.status.message, "no answer to stop");
}

TEST(SessionPlan, ExpandsVariablesPerApp) {
    simcore::config::SystemConfig sys;
    sys.id = "SYS-1";
    sys.vars = {{"install_dir", "C:/Sim"}};
    simcore::config::Profile p;
    p.name = "solo";
    p.vars = {{"scenario", "city"}};
    simcore::config::AppSpec a;
    a.name = "visual";
    a.machine = "A1";
    a.path = "{install_dir}/visual.exe";
    a.args = {"--scenario", "{scenario}", "--log", "{session_id}.log"};
    a.readyAliveForS = 2;
    p.apps = {a};

    auto r = buildPlan(sys, p, "s9");
    ASSERT_TRUE(std::holds_alternative<Plan>(r)) << std::get<simcore::config::ConfigError>(r).message;
    const auto& plan = std::get<Plan>(r);
    ASSERT_EQ(plan.steps.size(), 1u);
    const auto& s = plan.steps[0][0].start;
    EXPECT_EQ(s.path, "C:/Sim/visual.exe");
    EXPECT_EQ(s.args, (std::vector<std::string>{"--scenario", "city", "--log", "s9.log"}));
    EXPECT_EQ(s.sessionId, "s9");
    EXPECT_EQ(s.ready.aliveForS, 2u);

    p.apps[0].path = "{nope}/x";
    auto bad = buildPlan(sys, p, "s9");
    ASSERT_TRUE(std::holds_alternative<simcore::config::ConfigError>(bad));
    EXPECT_NE(std::get<simcore::config::ConfigError>(bad).message.find("{nope}"), std::string::npos);
}

// ------------------------------------------------------------------ several sessions

#include "session_manager.h"

namespace {

Plan onePlan(std::string id, std::string station, std::vector<std::pair<std::string, std::string>> apps) {
    Plan p;
    p.sessionId = std::move(id);
    p.profile = "p-" + p.sessionId;
    p.station = std::move(station);
    std::vector<PlannedApp> step;
    for (auto& [m, a] : apps) {
        auto pa = app(m, a);
        pa.start.sessionId = p.sessionId;
        step.push_back(pa);
    }
    p.steps = {step};
    return p;
}

struct ManagerTest : ::testing::Test {
    FakeAgents agents;
    std::mutex mutex;
    std::condition_variable cv;
    std::unique_ptr<SessionManager> mgr;

    void SetUp() override {
        mgr = std::make_unique<SessionManager>(
            [this](const std::string& m, const OrchMessage& msg) {
                if (!agents.online.count(m))
                    return false;
                if (const auto* s = std::get_if<StartApp>(&msg)) {
                    AppStatus st{s->appName, s->sessionId, AppState::Ready, 1, 0, "", 0};
                    mgr->onAppStatus(m, st);
                } else if (const auto* s = std::get_if<StopApp>(&msg)) {
                    mgr->onAppStatus(m, AppStatus{s->appName, "", AppState::Stopped, 0, 0, "", 0});
                }
                return true;
            },
            [this](const std::string& m) { return agents.online.count(m) > 0; }, [this] { cv.notify_all(); },
            RunnerTiming{300ms, 300ms}, 2);
    }

    // Stop while `mgr` is still valid: stopping makes the fake agents call back into it.
    void TearDown() override { mgr->stopAllAndWait(); }

    bool waitFor(const std::string& id, SessionState st) {
        std::unique_lock lock(mutex);
        return cv.wait_for(lock, 3s, [&] {
            auto s = mgr->find(id);
            return s && s->state == st;
        });
    }
};

} // namespace

TEST_F(ManagerTest, ParallelSessionsOnSeparateMachines) {
    ASSERT_FALSE(mgr->start(onePlan("a", "trainer_a", {{"SERVER", "server_a"}, {"A1", "visual_a"}})));
    ASSERT_FALSE(mgr->start(onePlan("b", "trainer_b", {{"A2", "visual_b"}})));
    ASSERT_TRUE(waitFor("a", SessionState::Running));
    ASSERT_TRUE(waitFor("b", SessionState::Running));
    EXPECT_EQ(mgr->holder("A1")->first, "a");
    EXPECT_EQ(mgr->holder("A2")->second, "trainer_b");

    // Overlap with session a is refused, naming the holder.
    auto err = mgr->start(onePlan("c", "trainer_b", {{"A1", "x"}}));
    ASSERT_TRUE(err);
    EXPECT_NE(err->find("A1 is in use by session a (trainer_a)"), std::string::npos) << *err;

    // Stopping a frees its machines; b keeps running.
    ASSERT_FALSE(mgr->stop("a"));
    ASSERT_TRUE(waitFor("a", SessionState::Stopped));
    EXPECT_FALSE(mgr->holder("A1"));
    EXPECT_EQ(mgr->find("b")->state, SessionState::Running);
    ASSERT_FALSE(mgr->start(onePlan("c", "trainer_b", {{"A1", "x"}})));
    ASSERT_TRUE(waitFor("c", SessionState::Running));

    auto list = mgr->sessions();
    ASSERT_EQ(list.size(), 3u);
    EXPECT_EQ(list[0].id, "b");  // active first, in start order
    EXPECT_EQ(list[1].id, "c");
    EXPECT_EQ(list[2].id, "a");  // then finished
}

TEST_F(ManagerTest, KeepsOnlyRecentFinishedSessions) {
    for (const char* id : {"s1", "s2", "s3", "s4"}) {
        ASSERT_FALSE(mgr->start(onePlan(id, "", {{"A1", "x"}})));
        ASSERT_TRUE(waitFor(id, SessionState::Running));
        ASSERT_FALSE(mgr->stop(id));
        ASSERT_TRUE(waitFor(id, SessionState::Stopped));
    }
    ASSERT_FALSE(mgr->start(onePlan("s5", "", {{"A1", "x"}})));  // prunes on start
    auto list = mgr->sessions();
    EXPECT_EQ(list.size(), 3u);  // s5 + the 2 newest finished
    EXPECT_FALSE(mgr->find("s1"));
    EXPECT_TRUE(mgr->stop("nope").has_value());
}
