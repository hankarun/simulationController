#include "simcore/sessions.h"

#include "simcore/netinfo.h"
#include "toml_util.h"

#include <algorithm>
#include <set>

namespace simcore::config {

namespace {

using detail::parseToml;
using detail::readFile;
using detail::stringArray;

std::map<std::string, std::string> stringTable(const toml::node_view<const toml::node>& node) {
    std::map<std::string, std::string> out;
    if (const auto* tbl = node.as_table()) {
        for (const auto& [k, v] : *tbl) {
            if (auto s = v.value<std::string>())
                out[std::string(k.str())] = *s;
            else if (auto i = v.value<std::int64_t>())
                out[std::string(k.str())] = std::to_string(*i);
            else if (auto b = v.value<bool>())
                out[std::string(k.str())] = *b ? "true" : "false";
        }
    }
    return out;
}

AppSpec parseApp(const toml::table& t) {
    AppSpec a;
    a.name = t["name"].value_or(std::string{});
    a.machine = t["machine"].value_or(std::string{});
    a.path = t["path"].value_or(std::string{});
    a.args = stringArray(t["args"]);
    a.workingDir = t["working_dir"].value_or(std::string{});
    a.env = stringTable(t["env"]);
    a.dependsOn = stringArray(t["depends_on"]);
    a.readyAliveForS = t["ready"]["alive_for_s"].value_or(a.readyAliveForS);
    a.readyTcpPort = t["ready"]["tcp_port"].value_or(a.readyTcpPort);
    a.readyTimeoutS = t["ready"]["timeout_s"].value_or(a.readyTimeoutS);
    a.stopTimeoutS = t["stop_timeout_s"].value_or(a.stopTimeoutS);
    return a;
}

Profile parseProfile(std::string name, const toml::table& t, const std::string& source) {
    Profile p;
    p.name = std::move(name);
    p.source = source;
    p.description = t["description"].value_or(std::string{});
    p.station = t["station"].value_or(std::string{});
    p.vars = stringTable(t["vars"]);
    const auto policy = t["on_start_failure"].value_or(std::string{"stop_all"});
    if (policy == "stop_all")
        p.onStartFailure = StartFailurePolicy::StopAll;
    else if (policy == "keep_running")
        p.onStartFailure = StartFailurePolicy::KeepRunning;
    else
        p.error = "on_start_failure must be \"stop_all\" or \"keep_running\", not \"" + policy + "\"";

    if (const auto* apps = t["apps"].as_array()) {
        for (const auto& el : *apps) {
            if (const auto* at = el.as_table())
                p.apps.push_back(parseApp(*at));
            else if (p.error.empty())
                p.error = "apps must be an array of tables ([[profiles." + p.name + ".apps]])";
        }
    }
    return p;
}

// Adds/replaces profiles and vars from one layer.
void applyLayer(const toml::table& tbl, const std::string& source, SystemConfig& sys) {
    for (const auto& [k, v] : stringTable(tbl["vars"]))
        sys.vars[k] = v;
    const auto* profiles = tbl["profiles"].as_table();
    if (!profiles)
        return;
    for (const auto& [name, node] : *profiles) {
        Profile p;
        if (const auto* pt = node.as_table()) {
            p = parseProfile(std::string(name.str()), *pt, source);
        } else {
            p.name = std::string(name.str());
            p.source = source;
            p.error = "profiles." + p.name + " must be a table";
        }
        auto it = std::find_if(sys.profiles.begin(), sys.profiles.end(), [&](const Profile& x) { return x.name == p.name; });
        if (it != sys.profiles.end())
            *it = std::move(p);
        else
            sys.profiles.push_back(std::move(p));
    }
}

std::string validate(const Profile& p, const SystemConfig& sys) {
    if (p.apps.empty())
        return "profile has no apps";
    std::set<std::string> names;
    for (const auto& a : p.apps) {
        if (a.name.empty())
            return "an app has no name";
        if (!names.insert(a.name).second)
            return "app '" + a.name + "' is listed twice";
        if (a.path.empty())
            return "app '" + a.name + "' has no path";
        if (a.machine.empty())
            return "app '" + a.name + "' has no machine";
        if (!sys.findMachine(a.machine))
            return "app '" + a.name + "': machine '" + a.machine + "' is not in [machines] of system " + sys.id;
    }
    auto steps = startSteps(p);
    if (auto* err = std::get_if<ConfigError>(&steps))
        return err->message;
    return {};
}

} // namespace

const Profile* SystemConfig::findProfile(std::string_view name) const {
    for (const auto& p : profiles)
        if (p.name == name)
            return &p;
    return nullptr;
}

const Machine* SystemConfig::findMachine(std::string_view name) const {
    for (const auto& m : machines)
        if (m.name == name)
            return &m;
    return nullptr;
}

Result<SystemConfig> parseSystem(std::string_view systemToml, const std::map<std::string, std::string>& layers) {
    auto parsed = parseToml(systemToml);
    if (auto* err = std::get_if<ConfigError>(&parsed))
        return *err;
    const auto& tbl = std::get<toml::table>(parsed);

    SystemConfig sys;
    sys.id = tbl["system_id"].value_or(std::string{});
    sys.description = tbl["description"].value_or(std::string{});
    if (sys.id.empty())
        return ConfigError{"system_id is missing"};

    if (const auto* machines = tbl["machines"].as_table()) {
        for (const auto& [name, node] : *machines) {
            Machine m;
            m.name = std::string(name.str());
            if (const auto* mt = node.as_table()) {
                const auto mac = (*mt)["mac"].value_or(std::string{});
                m.mac = netinfo::normalizeMac(mac);
                if (!mac.empty() && m.mac.empty())
                    return ConfigError{"machines." + m.name + ": invalid mac '" + mac + "'"};
                m.hostname = (*mt)["hostname"].value_or(std::string{});
            }
            if (m.mac.empty() && m.hostname.empty())
                return ConfigError{"machines." + m.name + " needs mac or hostname"};
            sys.machines.push_back(std::move(m));
        }
    }

    for (const auto& layer : stringArray(tbl["extends"])) {
        auto it = layers.find(layer);
        if (it == layers.end())
            return ConfigError{"extends: layer '" + layer + "' not found"};
        auto lt = parseToml(it->second);
        if (auto* err = std::get_if<ConfigError>(&lt))
            return ConfigError{layer + ": " + err->message};
        applyLayer(std::get<toml::table>(lt), layer, sys);
    }
    applyLayer(tbl, "systems/" + sys.id, sys);
    // System vars win over layer vars, as for everything else.
    for (const auto& [k, v] : stringTable(tbl["vars"]))
        sys.vars[k] = v;

    std::sort(sys.profiles.begin(), sys.profiles.end(), [](const auto& a, const auto& b) { return a.name < b.name; });
    for (auto& p : sys.profiles)
        if (p.error.empty())
            p.error = validate(p, sys);
    return sys;
}

Result<SystemConfig> loadSystem(const std::filesystem::path& configRoot, const std::string& systemId) {
    const auto file = configRoot / "systems" / (systemId + ".toml");
    auto text = readFile(file);
    if (auto* err = std::get_if<ConfigError>(&text))
        return *err;

    // Read the layers named in extends up front, so parseSystem stays file-system free.
    auto parsed = parseToml(std::get<std::string>(text));
    if (auto* err = std::get_if<ConfigError>(&parsed))
        return ConfigError{file.string() + ": " + err->message};
    std::map<std::string, std::string> layers;
    for (const auto& layer : stringArray(std::get<toml::table>(parsed)["extends"])) {
        const auto dir = configRoot / layer;
        const auto layerFile = std::filesystem::is_directory(dir) ? dir / "sessions.toml" : configRoot / (layer + ".toml");
        auto lt = readFile(layerFile);
        if (auto* err = std::get_if<ConfigError>(&lt))
            return ConfigError{"extends '" + layer + "': " + err->message};
        layers[layer] = std::get<std::string>(lt);
    }

    auto sys = parseSystem(std::get<std::string>(text), layers);
    if (auto* err = std::get_if<ConfigError>(&sys))
        return ConfigError{file.string() + ": " + err->message};
    return sys;
}

Result<std::vector<std::vector<const AppSpec*>>> startSteps(const Profile& profile) {
    std::map<std::string, const AppSpec*> byName;
    for (const auto& a : profile.apps)
        byName[a.name] = &a;
    for (const auto& a : profile.apps)
        for (const auto& d : a.dependsOn)
            if (!byName.count(d))
                return ConfigError{"app '" + a.name + "' depends on unknown app '" + d + "'"};

    // Kahn's algorithm, one step per "layer"; apps keep their file order within a step.
    std::vector<std::vector<const AppSpec*>> steps;
    std::set<std::string> done;
    while (done.size() < profile.apps.size()) {
        std::vector<const AppSpec*> step;
        for (const auto& a : profile.apps) {
            if (done.count(a.name))
                continue;
            if (std::all_of(a.dependsOn.begin(), a.dependsOn.end(), [&](const auto& d) { return done.count(d) > 0; }))
                step.push_back(&a);
        }
        if (step.empty()) {
            std::string cycle;
            for (const auto& a : profile.apps)
                if (!done.count(a.name))
                    cycle += (cycle.empty() ? "" : ", ") + a.name;
            return ConfigError{"dependency cycle between: " + cycle};
        }
        for (const auto* a : step)
            done.insert(a->name);
        steps.push_back(std::move(step));
    }
    return steps;
}

std::string expandVars(std::string_view text, const std::map<std::string, std::string>& vars,
                       std::vector<std::string>* unknown) {
    std::string out;
    std::size_t i = 0;
    while (i < text.size()) {
        const auto open = text.find('{', i);
        if (open == std::string_view::npos)
            break;
        const auto close = text.find('}', open);
        if (close == std::string_view::npos)
            break;
        out.append(text.substr(i, open - i));
        const std::string name(text.substr(open + 1, close - open - 1));
        if (auto it = vars.find(name); it != vars.end()) {
            out += it->second;
        } else {
            out.append(text.substr(open, close - open + 1));
            if (unknown)
                unknown->push_back(name);
        }
        i = close + 1;
    }
    out.append(text.substr(i));
    return out;
}

} // namespace simcore::config
