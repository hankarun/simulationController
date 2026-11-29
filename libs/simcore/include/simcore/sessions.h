#pragma once

// Session profiles and the system they run on (plan sections 7 and 8).
//
//   <config_root>/systems/<id>.toml   machines (by MAC or hostname), vars, extends, own profiles
//   <config_root>/base/sessions.toml  shared profiles, pulled in by extends = ["base"]
//
// Layers listed in `extends` are read in order, then the system file itself; a profile with the
// same name in a later layer replaces the earlier one. A layer "x" is read from x/sessions.toml
// if x is a directory, else from x.toml.

#include "simcore/config.h"

#include <filesystem>
#include <map>
#include <string>
#include <vector>

namespace simcore::config {

struct AppSpec {
    std::string name;                         // unique within the profile
    std::string machine;                      // machine name from [machines]
    std::string path;                         // may contain {vars}
    std::vector<std::string> args;            // may contain {vars}
    std::string workingDir;
    std::map<std::string, std::string> env;
    std::vector<std::string> dependsOn;       // app names in the same profile; started first
    unsigned readyAliveForS = 0;              // ready after alive this long (0 = immediately)
    unsigned short readyTcpPort = 0;          // or once this local port accepts connections
    unsigned readyTimeoutS = 30;
    unsigned stopTimeoutS = 10;               // graceful stop, then force kill
};

enum class StartFailurePolicy { StopAll, KeepRunning };

struct Profile {
    std::string name;
    std::string description;
    std::string station;                      // trainer station the profile belongs to (filtering; optional)
    StartFailurePolicy onStartFailure = StartFailurePolicy::StopAll;
    std::map<std::string, std::string> vars;
    std::vector<AppSpec> apps;
    std::string source;                       // file the profile came from
    std::string error;                        // non-empty: invalid, cannot be started
};

struct Machine {
    std::string name;                         // e.g. "SERVER-A"
    std::string mac;                          // normalized, may be empty
    std::string hostname;                     // alternative match, may be empty
};

struct SystemConfig {
    std::string id;
    std::string description;
    std::map<std::string, std::string> vars;
    std::vector<Machine> machines;
    std::vector<Profile> profiles;            // sorted by name

    const Profile* findProfile(std::string_view name) const;
    const Machine* findMachine(std::string_view name) const;
};

// Loads systems/<systemId>.toml and its layers. Hard errors (missing/broken files) fail the
// load; problems inside one profile only mark that profile (Profile::error).
Result<SystemConfig> loadSystem(const std::filesystem::path& configRoot, const std::string& systemId);

// Same, from TOML text (tests). `layers` maps an extends entry to its TOML text.
Result<SystemConfig> parseSystem(std::string_view systemToml, const std::map<std::string, std::string>& layers);

// Groups apps into start steps by depends_on (step 0 first). Fails on unknown dependencies or cycles.
Result<std::vector<std::vector<const AppSpec*>>> startSteps(const Profile& profile);

// Replaces {name} with vars[name]. Names that are not in `vars` are left as-is and added to `unknown`.
std::string expandVars(std::string_view text, const std::map<std::string, std::string>& vars,
                       std::vector<std::string>* unknown = nullptr);

} // namespace simcore::config
