#include "simcore/discovery.h"

#include <gtest/gtest.h>

#include <ixwebsocket/IXNetSystem.h>

using namespace simcore::discovery;
using namespace std::chrono_literals;

TEST(Discovery, AnnouncementRoundTrip) {
    Announcement a{.host = "", .name = "site-1", .agentPort = 7000, .controllerPort = 7001, .webPort = 8080};
    auto parsed = parseAnnouncement(encodeAnnouncement(a), "10.0.0.5");
    ASSERT_TRUE(parsed);
    EXPECT_EQ(parsed->host, "10.0.0.5");
    EXPECT_EQ(parsed->name, "site-1");
    EXPECT_EQ(parsed->agentPort, 7000);
    EXPECT_EQ(parsed->controllerPort, 7001);
    EXPECT_EQ(parsed->webPort, 8080);
    EXPECT_EQ(parsed->agentEndpoint(), "10.0.0.5:7000");
}

TEST(Discovery, RejectsGarbage) {
    EXPECT_FALSE(parseAnnouncement("hello", "1.2.3.4"));
    EXPECT_FALSE(parseAnnouncement("SIMCONTROL/1 ORCHESTRATOR name=x", "1.2.3.4"));          // no port
    EXPECT_FALSE(parseAnnouncement("SIMCONTROL/1 ORCHESTRATOR agent_port=abc", "1.2.3.4"));
    EXPECT_TRUE(isQuery(encodeQuery()));
    EXPECT_FALSE(isQuery("SIMCONTROL/1 DISCOVERX"));
}

TEST(Discovery, IgnoresUnknownFields) {
    auto p = parseAnnouncement("SIMCONTROL/1 ORCHESTRATOR name=a agent_port=1 future=yes", "h");
    ASSERT_TRUE(p);
    EXPECT_EQ(p->agentPort, 1);
}

TEST(Discovery, FindsResponderOnLoopback) {
    ix::initNetSystem();
    constexpr unsigned short port = 17199;
    Responder responder({.name = "test-orch", .agentPort = 17000, .controllerPort = 17001, .webPort = 18080}, port);
    std::string error;
    ASSERT_TRUE(responder.start(&error)) << error;

    auto found = discover(500ms, port);
    ASSERT_FALSE(found.empty());
    EXPECT_EQ(found.front().name, "test-orch");
    EXPECT_EQ(found.front().agentPort, 17000);

    EXPECT_TRUE(discover(300ms, port, "other-name").empty());
    responder.stop();
}
