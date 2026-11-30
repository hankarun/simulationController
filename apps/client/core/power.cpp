#include "power.h"

#include "child_process.h"

#include <chrono>
#include <thread>

namespace simclient::power {

using simcore::protocol::PowerAction;

std::optional<std::string> execute(PowerAction action) {
    const bool off = action == PowerAction::Shutdown;
    process::LaunchSpec spec;
#if defined(_WIN32)
    spec.path = "C:/Windows/System32/shutdown.exe";
    spec.args = {off ? "/s" : "/r", "/t", "0", "/f"};  // /f: do not wait for apps that ignore WM_CLOSE
#elif defined(__APPLE__)
    // Works for the logged-in user without root (asks apps to quit like the Apple menu does).
    spec.path = "/usr/bin/osascript";
    spec.args = {"-e", std::string("tell application \"System Events\" to ") + (off ? "shut down" : "restart")};
#else
    spec.path = "systemctl";  // allowed for the active local user through polkit on most distributions
    spec.args = {off ? "poweroff" : "reboot"};
#endif
    process::Child child;
    std::string error;
    if (!process::spawn(spec, child, error))
        return error;
    for (int i = 0; i < 300; ++i) {  // 30 s
        if (auto exit = process::poll(child)) {
            process::release(child);
            if (exit->code != 0)
                return spec.path + " failed with exit code " + std::to_string(exit->code);
            return std::nullopt;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    process::release(child);
    return std::nullopt;  // still running: the OS is going down
}

} // namespace simclient::power
