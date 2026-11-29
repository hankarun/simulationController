#include "process_manager.h"
#include "sysinfo.h"

#include <gtest/gtest.h>

#include <condition_variable>
#include <mutex>

using namespace simcore::protocol;
using simclient::ProcessManager;
using namespace std::chrono_literals;

namespace {

// Collects the status reports of one ProcessManager and lets tests wait for a state.
class Recorder {
public:
    void operator()(const AppStatus& s) {
        std::lock_guard lock(mutex_);
        history_.push_back(s);
        cv_.notify_all();
    }

    // Waits until `app` reports `state`; returns that report.
    std::optional<AppStatus> waitFor(const std::string& app, AppState state, std::chrono::milliseconds timeout = 5s) {
        std::unique_lock lock(mutex_);
        std::optional<AppStatus> found;
        cv_.wait_for(lock, timeout, [&] {
            for (const auto& s : history_)
                if (s.appName == app && s.state == state)
                    found = s;
            return found.has_value();
        });
        return found;
    }

    std::vector<AppState> states(const std::string& app) {
        std::lock_guard lock(mutex_);
        std::vector<AppState> out;
        for (const auto& s : history_)
            if (s.appName == app)
                out.push_back(s.state);
        return out;
    }

private:
    std::mutex mutex_;
    std::condition_variable cv_;
    std::vector<AppStatus> history_;
};

StartApp fake(const std::string& name, std::vector<std::string> args = {}) {
    StartApp s;
    s.sessionId = "test";
    s.appName = name;
    s.path = FAKE_SIM_APP;
    s.args = std::move(args);
    s.args.insert(s.args.begin(), {"--name", name});
    return s;
}

struct ProcessManagerTest : ::testing::Test {
    Recorder rec;
    ProcessManager pm{std::filesystem::path(testing::TempDir()) / "simcontrol-pm"};
    void SetUp() override {
        pm.setCallback([this](const AppStatus& s) { rec(s); });
    }
};

} // namespace

TEST_F(ProcessManagerTest, StartsAndStopsGracefully) {
    pm.start(fake("a"));
    auto ready = rec.waitFor("a", AppState::Ready);
    ASSERT_TRUE(ready);
    EXPECT_GT(ready->pid, 0u);
    EXPECT_EQ(pm.running().size(), 1u);

    pm.stop({"r", "a", 5});
    auto stopped = rec.waitFor("a", AppState::Stopped);
    ASSERT_TRUE(stopped);
    EXPECT_EQ(stopped->message, "");  // ended by itself after SIGTERM, not killed
    EXPECT_EQ(rec.states("a"),
              (std::vector{AppState::Starting, AppState::Ready, AppState::Stopping, AppState::Stopped}));
    EXPECT_TRUE(pm.running().empty());
}

TEST_F(ProcessManagerTest, ReportsExitAndCrash) {
    pm.start(fake("ok", {"--run-for", "0.2"}));
    pm.start(fake("bad", {"--run-for", "0.2", "--exit-code", "3"}));
    auto exited = rec.waitFor("ok", AppState::Exited);
    auto crashed = rec.waitFor("bad", AppState::Crashed);
    ASSERT_TRUE(exited);
    ASSERT_TRUE(crashed);
    EXPECT_EQ(crashed->exitCode, 3);
}

TEST_F(ProcessManagerTest, FailsForMissingProgram) {
    auto s = fake("missing");
    s.path = "/nonexistent/simapp";
    pm.start(s);
    auto failed = rec.waitFor("missing", AppState::Failed);
    ASSERT_TRUE(failed);
    EXPECT_NE(failed->message.find("simapp"), std::string::npos) << failed->message;
}

TEST_F(ProcessManagerTest, WaitsForTcpPort) {
    auto s = fake("srv", {"--startup-delay", "0.5", "--port", "17391"});
    s.ready.tcpPort = 17391;
    s.ready.timeoutS = 5;
    const auto t0 = std::chrono::steady_clock::now();
    pm.start(s);
    ASSERT_TRUE(rec.waitFor("srv", AppState::Ready));
    EXPECT_GE(std::chrono::steady_clock::now() - t0, 400ms);
}

TEST_F(ProcessManagerTest, ReadinessTimeoutFails) {
    auto s = fake("slow");
    s.ready.tcpPort = 17392;  // never opened
    s.ready.timeoutS = 1;
    pm.start(s);
    auto failed = rec.waitFor("slow", AppState::Failed, 4s);
    ASSERT_TRUE(failed);
    EXPECT_NE(failed->message.find("17392"), std::string::npos);
    std::this_thread::sleep_for(300ms);
    EXPECT_TRUE(pm.running().empty());  // killed, and stays FAILED
    EXPECT_EQ(rec.states("slow").back(), AppState::Failed);
}

TEST_F(ProcessManagerTest, KillsAfterGracefulTimeout) {
    auto s = fake("stubborn", {"--ignore-term"});
    s.ready.aliveForS = 1;  // let it install its SIGTERM handler first
    pm.start(s);
    ASSERT_TRUE(rec.waitFor("stubborn", AppState::Ready));
    pm.stop({"r", "stubborn", 1});
    auto stopped = rec.waitFor("stubborn", AppState::Stopped, 4s);
    ASSERT_TRUE(stopped);
    EXPECT_NE(stopped->message.find("killed"), std::string::npos);
}

TEST_F(ProcessManagerTest, ReplacesStaleInstance) {
    pm.start(fake("dup"));
    auto first = rec.waitFor("dup", AppState::Ready);
    ASSERT_TRUE(first);
    pm.start(fake("dup"));
    std::this_thread::sleep_for(200ms);
    auto running = pm.running();
    ASSERT_EQ(running.size(), 1u);
    EXPECT_NE(running[0].pid, first->pid);
}

TEST_F(ProcessManagerTest, StopUnknownAppStillAnswers) {
    pm.stop({"r", "ghost", 1});
    EXPECT_TRUE(rec.waitFor("ghost", AppState::Stopped, 1s));
}

TEST_F(ProcessManagerTest, StopAllEndsEverything) {
    pm.start(fake("x"));
    auto y = fake("y", {"--ignore-term"});
    y.ready.aliveForS = 1;
    pm.start(y);
    ASSERT_TRUE(rec.waitFor("x", AppState::Ready));
    ASSERT_TRUE(rec.waitFor("y", AppState::Ready));
    pm.stopAll(500ms);
    EXPECT_TRUE(pm.running().empty());
}

TEST(SystemMonitor, ReportsLoadMemoryAndDisk) {
    simclient::SystemMonitor monitor;
    std::this_thread::sleep_for(std::chrono::milliseconds(200));
    const auto m = monitor.sample();
    EXPECT_GE(m.cpuPercent, 0);  // measured since the constructor
    EXPECT_LE(m.cpuPercent, 100);
    EXPECT_GT(m.memTotalMb, 0);
    EXPECT_GT(m.memUsedMb, 0);
    EXPECT_GT(m.diskTotalGb, 0);
    EXPECT_GT(m.uptimeS, 0);
    EXPECT_GT(m.cores, 0u);
    EXPECT_FALSE(m.os.empty());
}
