#include "simcore/sessions.h"

#include <gtest/gtest.h>

using namespace simcore::config;

namespace {

const char* kBase = R"(
[vars]
install_dir = "C:/Sim/base"

[profiles.solo]
description = "One station"
[[profiles.solo.apps]]
name = "server"
machine = "SERVER"
path = "{install_dir}/server.exe"
ready = { tcp_port = 5000, timeout_s = 20 }
[[profiles.solo.apps]]
name = "visual"
machine = "A1"
path = "{install_dir}/visual.exe"
args = ["--server", "{server_host}"]
depends_on = ["server"]

[profiles.to_override]
[[profiles.to_override.apps]]
name = "x"
machine = "A1"
path = "x"
)";

const char* kSystem = R"(
system_id = "SYS-1"
extends = ["base"]

[vars]
install_dir = "C:/Sim/2.4.0"
server_host = "10.0.0.1"

[machines]
SERVER = { mac = "00-1A-2B-3C-4D-01" }
A1     = { hostname = "sim-a1" }

[profiles.to_override]
description = "replaced"
on_start_failure = "keep_running"
[[profiles.to_override.apps]]
name = "y"
machine = "A1"
path = "y"

[profiles.broken]
[[profiles.broken.apps]]
name = "a"
machine = "NOWHERE"
path = "a"
)";

SystemConfig load() {
    auto r = parseSystem(kSystem, {{"base", kBase}});
    if (auto* e = std::get_if<ConfigError>(&r))
        ADD_FAILURE() << e->message;
    return std::get<SystemConfig>(r);
}

} // namespace

TEST(Sessions, LoadsLayersAndMachines) {
    const auto sys = load();
    EXPECT_EQ(sys.id, "SYS-1");
    ASSERT_EQ(sys.machines.size(), 2u);
    EXPECT_EQ(sys.findMachine("SERVER")->mac, "00:1a:2b:3c:4d:01");
    EXPECT_EQ(sys.findMachine("A1")->hostname, "sim-a1");
    EXPECT_EQ(sys.vars.at("install_dir"), "C:/Sim/2.4.0");  // system wins over base

    ASSERT_EQ(sys.profiles.size(), 3u);
    EXPECT_EQ(sys.profiles[0].name, "broken");  // sorted
    const auto* solo = sys.findProfile("solo");
    ASSERT_TRUE(solo);
    EXPECT_TRUE(solo->error.empty()) << solo->error;
    EXPECT_EQ(solo->apps.size(), 2u);
    EXPECT_EQ(solo->apps[0].readyTcpPort, 5000);
    EXPECT_EQ(solo->source, "base");
}

TEST(Sessions, LaterLayerReplacesProfile) {
    const auto sys = load();
    const auto* p = sys.findProfile("to_override");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->description, "replaced");
    EXPECT_EQ(p->onStartFailure, StartFailurePolicy::KeepRunning);
    ASSERT_EQ(p->apps.size(), 1u);
    EXPECT_EQ(p->apps[0].name, "y");
}

TEST(Sessions, InvalidProfileIsMarkedNotFatal) {
    const auto sys = load();
    const auto* p = sys.findProfile("broken");
    ASSERT_TRUE(p);
    EXPECT_NE(p->error.find("NOWHERE"), std::string::npos);
}

TEST(Sessions, HardErrors) {
    EXPECT_TRUE(std::holds_alternative<ConfigError>(parseSystem("description = \"x\"", {})));     // no id
    EXPECT_TRUE(std::holds_alternative<ConfigError>(parseSystem("system_id = \"x\"\nextends = [\"nope\"]", {})));
    EXPECT_TRUE(std::holds_alternative<ConfigError>(parseSystem("system_id = \"x\"\n[machines]\nA = {}", {})));
    EXPECT_TRUE(std::holds_alternative<ConfigError>(parseSystem("system_id = \"x\"\n[machines]\nA = { mac = \"12\" }", {})));
}

TEST(Sessions, StepsFollowDependencies) {
    Profile p;
    auto app = [](std::string n, std::vector<std::string> deps) {
        AppSpec a;
        a.name = std::move(n);
        a.dependsOn = std::move(deps);
        return a;
    };
    p.apps = {app("visual", {"server", "host"}), app("server", {}), app("host", {"server"}), app("sound", {})};
    auto r = startSteps(p);
    ASSERT_TRUE((std::holds_alternative<std::vector<std::vector<const AppSpec*>>>(r)));
    const auto& steps = std::get<0>(r);
    ASSERT_EQ(steps.size(), 3u);
    ASSERT_EQ(steps[0].size(), 2u);
    EXPECT_EQ(steps[0][0]->name, "server");
    EXPECT_EQ(steps[0][1]->name, "sound");
    EXPECT_EQ(steps[1][0]->name, "host");
    EXPECT_EQ(steps[2][0]->name, "visual");
}

TEST(Sessions, DetectsCyclesAndUnknownDeps) {
    Profile p;
    p.apps.resize(2);
    p.apps[0].name = "a";
    p.apps[0].dependsOn = {"b"};
    p.apps[1].name = "b";
    p.apps[1].dependsOn = {"a"};
    auto r = startSteps(p);
    ASSERT_TRUE(std::holds_alternative<ConfigError>(r));
    EXPECT_NE(std::get<ConfigError>(r).message.find("cycle"), std::string::npos);

    p.apps[1].dependsOn = {"zzz"};
    r = startSteps(p);
    ASSERT_TRUE(std::holds_alternative<ConfigError>(r));
    EXPECT_NE(std::get<ConfigError>(r).message.find("zzz"), std::string::npos);
}

TEST(Sessions, ExpandsVars) {
    std::vector<std::string> unknown;
    EXPECT_EQ(expandVars("{a}/x/{b}{a}", {{"a", "1"}, {"b", "2"}}), "1/x/21");
    EXPECT_EQ(expandVars("{a}-{missing}", {{"a", "1"}}, &unknown), "1-{missing}");
    ASSERT_EQ(unknown.size(), 1u);
    EXPECT_EQ(unknown[0], "missing");
    EXPECT_EQ(expandVars("no vars {", {}), "no vars {");
}

// The config files shipped in the repository must load without errors.
TEST(Sessions, RepositoryConfigsAreValid) {
    for (const char* id : {"SYS-101", "dev", "BSST"}) {
        auto r = loadSystem(SIMCONTROL_CONFIG_DIR, id);
        ASSERT_TRUE(std::holds_alternative<SystemConfig>(r)) << id << ": " << std::get<ConfigError>(r).message;
        const auto& sys = std::get<SystemConfig>(r);
        EXPECT_FALSE(sys.profiles.empty()) << id;
        for (const auto& p : sys.profiles)
            EXPECT_TRUE(p.error.empty()) << id << " / " << p.name << ": " << p.error;
    }
}
