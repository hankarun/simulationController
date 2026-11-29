#pragma once

#include "simcore/protocol.h"

#include <optional>
#include <string>

namespace simclient::power {

// Shuts down / restarts this PC with the OS tool (Windows: shutdown.exe, macOS: System Events,
// Linux: systemctl). Returns an error text if the command could not be run or failed.
std::optional<std::string> execute(simcore::protocol::PowerAction action);

} // namespace simclient::power
