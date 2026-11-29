// Stand-in for a simulation app (plan phase 1): lets the agent and session runner be tested
// against every outcome without real simulator software.
//
//   fake_sim_app [--name N] [--run-for S] [--exit-code C] [--startup-delay S] [--port P] [--ignore-term]
//
//   --run-for S        exit by itself after S seconds (default 0 = run until stopped)
//   --exit-code C      exit code used for that exit (non-zero = "crash")
//   --startup-delay S  wait S seconds before opening --port (tests readiness checks)
//   --port P           listen on 127.0.0.1:P once started
//   --ignore-term      ignore SIGTERM / window close: forces the agent's kill path

#include <atomic>
#include <chrono>
#include <csignal>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>

#ifdef _WIN32
#include <winsock2.h>
#pragma comment(lib, "ws2_32.lib")
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <unistd.h>
#endif

namespace {
std::atomic<bool> g_stop{false};
extern "C" void onSignal(int) { g_stop = true; }

void listenOn(unsigned short port) {
#ifdef _WIN32
    WSADATA wsa;
    WSAStartup(MAKEWORD(2, 2), &wsa);
#endif
    auto s = socket(AF_INET, SOCK_STREAM, 0);
    int yes = 1;
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<const char*>(&yes), sizeof(yes));
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (bind(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 || listen(s, 4) != 0) {
        std::printf("cannot listen on port %u\n", port);
        std::exit(3);
    }
    std::printf("listening on 127.0.0.1:%u\n", port);
    // The socket stays open until the process exits; connections are never accepted.
}
} // namespace

int main(int argc, char** argv) {
    std::string name = "fake";
    double runFor = 0, startupDelay = 0;
    int exitCode = 0;
    unsigned short port = 0;
    bool ignoreTerm = false;
    for (int i = 1; i < argc; ++i) {
        auto arg = std::string(argv[i]);
        auto next = [&] { return i + 1 < argc ? argv[++i] : ""; };
        if (arg == "--name") name = next();
        else if (arg == "--run-for") runFor = std::atof(next());
        else if (arg == "--exit-code") exitCode = std::atoi(next());
        else if (arg == "--startup-delay") startupDelay = std::atof(next());
        else if (arg == "--port") port = static_cast<unsigned short>(std::atoi(next()));
        else if (arg == "--ignore-term") ignoreTerm = true;
    }
    std::setvbuf(stdout, nullptr, _IONBF, 0);

    std::signal(SIGINT, ignoreTerm ? SIG_IGN : onSignal);
    std::signal(SIGTERM, ignoreTerm ? SIG_IGN : onSignal);
    std::printf("%s: started, run-for=%g exit-code=%d\n", name.c_str(), runFor, exitCode);

    using clock = std::chrono::steady_clock;
    const auto t0 = clock::now();
    auto elapsed = [&] { return std::chrono::duration<double>(clock::now() - t0).count(); };

    while (!g_stop && elapsed() < startupDelay)
        std::this_thread::sleep_for(std::chrono::milliseconds(20));
    if (port && !g_stop)
        listenOn(port);

    int tick = 0;
    while (!g_stop && (runFor <= 0 || elapsed() < runFor)) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
        if (++tick % 40 == 0)
            std::printf("%s: frame %d\n", name.c_str(), tick);
    }
    if (g_stop) {
        std::printf("%s: stop requested, shutting down\n", name.c_str());
        return 0;
    }
    std::printf("%s: exiting with %d\n", name.c_str(), exitCode);
    return exitCode;
}
