#include "simcore/netinfo.h"
#include "simcore/protocol.h"

#include <gtest/gtest.h>

using namespace simcore::protocol;

TEST(Protocol, RegisterRoundTrip) {
    Register r;
    r.protocol = 1;
    r.agentVersion = "0.1.0";
    r.hostname = "SIM-A1";
    r.machine = "A1";
    r.instanceId = "abc123";
    r.interfaces = {{"eth0", "00:1a:2b:3c:4d:01", {"192.168.101.21"}}};
    r.runningApps = {{"visual", "s1", AppState::Ready, 42, 0, "", 1000}};

    auto decoded = decodeAgentMessage(encode(r));
    ASSERT_TRUE(decoded);
    const auto& d = std::get<Register>(*decoded);
    EXPECT_EQ(d.hostname, "SIM-A1");
    EXPECT_EQ(d.machine, "A1");
    EXPECT_EQ(d.instanceId, "abc123");
    ASSERT_EQ(d.interfaces.size(), 1u);
    EXPECT_EQ(d.interfaces[0].ipv4.at(0), "192.168.101.21");
    ASSERT_EQ(d.runningApps.size(), 1u);
    EXPECT_EQ(d.runningApps[0].state, AppState::Ready);
    EXPECT_EQ(d.runningApps[0].pid, 42u);
}

TEST(Protocol, AppStatusAndHeartbeat) {
    AppStatus s{"server", "s1", AppState::Crashed, 7, 139, "exit code 139", 5};
    auto d = decodeAgentMessage(encode(s));
    ASSERT_TRUE(d);
    const auto& st = std::get<AppStatus>(*d);
    EXPECT_EQ(st.state, AppState::Crashed);
    EXPECT_EQ(st.exitCode, 139);
    EXPECT_EQ(st.message, "exit code 139");

    auto h = decodeAgentMessage(encode(Heartbeat{9}));
    ASSERT_TRUE(h);
    EXPECT_EQ(std::get<Heartbeat>(*h).seq, 9u);
}

TEST(Protocol, StartStopRoundTrip) {
    StartApp s;
    s.requestId = "r1";
    s.sessionId = "s1";
    s.appName = "visual";
    s.path = "C:/Sim/visual.exe";
    s.args = {"--screen", "1"};
    s.env = {{"SIM_MODE", "train"}};
    s.ready.tcpPort = 5000;
    s.ready.timeoutS = 12;
    s.killStale = false;

    auto d = decodeOrchMessage(encode(s));
    ASSERT_TRUE(d);
    const auto& out = std::get<StartApp>(*d);
    EXPECT_EQ(out.args, s.args);
    EXPECT_EQ(out.env.at("SIM_MODE"), "train");
    EXPECT_EQ(out.ready.tcpPort, 5000);
    EXPECT_EQ(out.ready.timeoutS, 12u);
    EXPECT_FALSE(out.killStale);

    auto stop = decodeOrchMessage(encode(StopApp{"r2", "visual", 3}));
    ASSERT_TRUE(stop);
    EXPECT_EQ(std::get<StopApp>(*stop).gracefulTimeoutS, 3u);

    auto assign = decodeOrchMessage(encode(AssignIdentity{"SYS-101", "", "machine A1 is already connected"}));
    ASSERT_TRUE(assign);
    EXPECT_EQ(std::get<AssignIdentity>(*assign).reason, "machine A1 is already connected");
}

TEST(Protocol, RejectsBadMessages) {
    std::string err;
    EXPECT_FALSE(decodeAgentMessage("not json", &err));
    EXPECT_FALSE(err.empty());
    EXPECT_FALSE(decodeAgentMessage(R"({"type":"nope"})", &err));
    EXPECT_NE(err.find("nope"), std::string::npos);
    EXPECT_FALSE(decodeAgentMessage(R"({"type":"app_status","state":"WEIRD"})"));
    EXPECT_FALSE(decodeAgentMessage(R"({"type":"heartbeat","seq":"x"})"));
    EXPECT_FALSE(decodeOrchMessage(R"({"type":"start_app","app_name":"a"})"));  // no path
    EXPECT_FALSE(decodeOrchMessage(R"([1,2])"));
}

TEST(Protocol, ToleratesMissingOptionalFields) {
    auto d = decodeOrchMessage(R"({"type":"start_app","app_name":"a","path":"/bin/true"})");
    ASSERT_TRUE(d);
    EXPECT_TRUE(std::get<StartApp>(*d).killStale);
    EXPECT_EQ(std::get<StartApp>(*d).ready.timeoutS, 30u);
}

TEST(NetInfo, NormalizesMac) {
    using simcore::netinfo::normalizeMac;
    EXPECT_EQ(normalizeMac("00-1A-2B-3C-4D-01"), "00:1a:2b:3c:4d:01");
    EXPECT_EQ(normalizeMac("001a.2b3c.4d01"), "00:1a:2b:3c:4d:01");
    EXPECT_EQ(normalizeMac("00:1a:2b:3c:4d"), "");
    EXPECT_EQ(normalizeMac("zz:1a:2b:3c:4d:01"), "");
}

TEST(Protocol, PowerAndCommandResult) {
    auto p = decodeOrchMessage(encode(Power{"p1", PowerAction::Restart, 3}));
    ASSERT_TRUE(p);
    EXPECT_EQ(std::get<Power>(*p).action, PowerAction::Restart);
    EXPECT_EQ(std::get<Power>(*p).delayS, 3u);
    EXPECT_FALSE(decodeOrchMessage(R"({"type":"power","action":"explode"})"));

    auto r = decodeAgentMessage(encode(CommandResult{"p1", false, "disabled"}));
    ASSERT_TRUE(r);
    EXPECT_FALSE(std::get<CommandResult>(*r).ok);
    EXPECT_EQ(std::get<CommandResult>(*r).error, "disabled");
}

TEST(Protocol, MetricsRoundTripKeepsUnknownValues) {
    Metrics m;
    m.cpuPercent = 37.25;
    m.cpuTempC = -1;  // no sensor -> null
    m.memUsedMb = 8192;
    m.memTotalMb = 16384;
    m.diskPath = "C:\\";
    m.diskFreeGb = 120.5;
    m.diskTotalGb = 512;
    m.uptimeS = 3600;
    m.os = "Windows 11";
    m.cpuModel = "Intel Core i7";
    m.cores = 16;
    m.gpus = {{"RTX 4070", 55, 63, 2048, 12288}};

    const auto text = encode(m);
    EXPECT_NE(text.find("\"cpu_temp_c\":null"), std::string::npos);
    auto d = decodeAgentMessage(text);
    ASSERT_TRUE(d);
    const auto& r = std::get<Metrics>(*d);
    EXPECT_DOUBLE_EQ(r.cpuPercent, 37.3);  // one decimal on the wire
    EXPECT_LT(r.cpuTempC, 0);
    EXPECT_EQ(r.diskPath, "C:\\");
    EXPECT_EQ(r.uptimeS, 3600);
    EXPECT_EQ(r.cores, 16u);
    ASSERT_EQ(r.gpus.size(), 1u);
    EXPECT_EQ(r.gpus[0].name, "RTX 4070");
    EXPECT_DOUBLE_EQ(r.gpus[0].tempC, 63);
}

TEST(Protocol, EmptyMetricsDecode) {
    // Missing fields (older or minimal agents) decode as "not available".
    auto d = decodeAgentMessage(R"({"type":"metrics"})");
    ASSERT_TRUE(d);
    EXPECT_LT(std::get<Metrics>(*d).cpuPercent, 0);
    EXPECT_TRUE(std::get<Metrics>(*d).gpus.empty());
}
