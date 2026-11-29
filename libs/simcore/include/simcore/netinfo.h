#pragma once

#include "simcore/protocol.h"

#include <string>
#include <vector>

namespace simcore::netinfo {

// This PC's name.
std::string hostName();

// Up, non-loopback interfaces with a MAC address, and their IPv4 addresses (for Register).
std::vector<protocol::NetworkInterface> interfaces();

// "00-1A-2B-3C-4D-01" / "001a.2b3c.4d01" / "00:1a:2b:3c:4d:01" -> "00:1a:2b:3c:4d:01". Empty if invalid.
std::string normalizeMac(std::string_view text);

} // namespace simcore::netinfo
