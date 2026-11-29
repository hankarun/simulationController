#include "simcore/shutdown.h"

#include <atomic>
#include <chrono>
#include <csignal>
#include <thread>

namespace simcore {

namespace {
std::atomic<bool> g_stop{false};
extern "C" void onSignal(int) { g_stop.store(true); }
} // namespace

void waitForShutdownSignal() {
    std::signal(SIGINT, onSignal);
    std::signal(SIGTERM, onSignal);
    while (!g_stop.load())
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
}

void requestShutdown() { g_stop.store(true); }

} // namespace simcore
