#pragma once

#include "client_service.h"

#include <memory>
#include <string>
#include <thread>

namespace httplib { class Server; }

namespace simclient {

// Small local web page (http://127.0.0.1:<port>/) showing the client's state and recent log.
// Bound to loopback only: it is for the person sitting at this PC.
class StatusPage {
public:
    StatusPage(ClientService& service, unsigned short port);
    ~StatusPage();

    bool start(std::string* error);
    void stop();
    bool running() const { return running_; }
    std::string url() const;

private:
    std::string statusJson() const;

    ClientService& service_;
    unsigned short port_;
    std::unique_ptr<httplib::Server> http_;
    std::thread thread_;
    bool running_ = false;
};

// Web UI of the orchestrator the client is connected to (empty if not connected).
std::string controllerUrl(const Status& status);

} // namespace simclient
