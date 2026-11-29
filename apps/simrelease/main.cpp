// simrelease: builds product releases into the orchestrator's release store and checks
// install folders against them. See simcore/release.h for the manifest format.
//
//   simrelease create <dir>  --store S --version V [--product P] [--notes N] [--keep GLOB]... [--group GLOB=NAME]...
//   simrelease patch  [<dir>] --store S --base B --version V [--delete PATH]... [--notes N] [--group GLOB=NAME]...
//   simrelease list   --store S
//   simrelease show   <version> --store S [--resolved]
//   simrelease check  <install_dir> --store S --version V [--group NAME] [--kind add|update|delete]

#include "simcore/release.h"
#include "simcore/version.h"

#include <CLI/CLI.hpp>

#include <cstdio>
#include <iostream>

namespace rel = simcore::release;

namespace {

std::string human(std::uint64_t bytes) {
    const char* units[] = {"B", "KB", "MB", "GB", "TB"};
    double v = static_cast<double>(bytes);
    int u = 0;
    while (v >= 1024 && u < 4) {
        v /= 1024;
        ++u;
    }
    char buf[32];
    std::snprintf(buf, sizeof(buf), u ? "%.1f %s" : "%.0f %s", v, units[u]);
    return buf;
}

std::vector<rel::GroupRule> parseRules(const std::vector<std::string>& specs) {
    std::vector<rel::GroupRule> rules;
    for (const auto& s : specs) {
        const auto eq = s.rfind('=');
        if (eq == std::string::npos || eq == 0 || eq + 1 == s.size())
            throw CLI::ValidationError("--group", "expected GLOB=NAME, got '" + s + "'");
        rules.push_back({s.substr(0, eq), s.substr(eq + 1)});
    }
    return rules;
}

int report(const rel::Result<rel::Manifest>& r) {
    if (auto* e = std::get_if<rel::ConfigError>(&r)) {
        std::cerr << "error: " << e->message << "\n";
        return 1;
    }
    const auto& m = std::get<rel::Manifest>(r);
    std::cout << (m.kind == rel::Kind::Full ? "full release " : "patch ") << m.version
              << (m.kind == rel::Kind::Patch ? " on " + m.base : "") << ": " << m.files.size() << " files ("
              << human(m.totalSize()) << ")";
    if (m.kind == rel::Kind::Patch)
        std::cout << ", " << m.remove.size() << " deleted";
    std::cout << "\n";
    return 0;
}

} // namespace

int main(int argc, char** argv) {
    CLI::App app{"SimControl release tool", "simrelease"};
    app.set_version_flag("--version-info", simcore::kVersion);
    app.require_subcommand(1);

    std::string store, version, base, product = "sim", notes, dir, group, kind;
    std::vector<std::string> keep, groups, removes;
    bool resolved = false;

    auto* create = app.add_subcommand("create", "Import a folder as a full release");
    create->add_option("dir", dir, "Folder with the complete product files")->required()->check(CLI::ExistingDirectory);
    create->add_option("--store", store, "Release store (orchestrator data_dir/releases)")->required();
    create->add_option("--version", version, "Version, e.g. 2.4.0")->required();
    create->add_option("--product", product, "Product name")->capture_default_str();
    create->add_option("--notes", notes, "Release notes");
    create->add_option("--keep", keep, "Glob never synced on PCs, e.g. 'logs/**' (repeatable)");
    create->add_option("--group", groups, "GLOB=NAME group rule, first match wins (default: top folder)");

    auto* patch = app.add_subcommand("patch", "Import changed files as a patch on top of a release");
    patch->add_option("dir", dir, "Folder with only the new/changed files, same layout as the install")
        ->check(CLI::ExistingDirectory);
    patch->add_option("--store", store, "Release store")->required();
    patch->add_option("--base", base, "Version the patch applies to")->required();
    patch->add_option("--version", version, "New version")->required();
    patch->add_option("--delete", removes, "Path to remove from the base (repeatable)");
    patch->add_option("--notes", notes, "Release notes");
    patch->add_option("--group", groups, "GLOB=NAME group rule for the patched files");

    auto* list = app.add_subcommand("list", "List releases in the store");
    list->add_option("--store", store, "Release store")->required();

    auto* show = app.add_subcommand("show", "Print a release manifest");
    show->add_option("version", version, "Version")->required();
    show->add_option("--store", store, "Release store")->required();
    show->add_flag("--resolved", resolved, "Apply the patch chain and print the full file list");

    auto* check = app.add_subcommand("check", "Compare an install folder with a release");
    check->add_option("dir", dir, "Install folder")->required();
    check->add_option("--store", store, "Release store")->required();
    check->add_option("--version", version, "Version")->required();
    check->add_option("--group", group, "Only this group");
    check->add_option("--kind", kind, "Only add, update or delete")->check(CLI::IsMember({"add", "update", "delete"}));

    CLI11_PARSE(app, argc, argv);
    rel::Store s(store);

    try {
        if (*create) {
            rel::Manifest h;
            h.product = product;
            h.version = version;
            h.notes = notes;
            h.keep = keep;
            return report(s.importFull(dir, h, parseRules(groups)));
        }
        if (*patch) {
            rel::Manifest h;
            h.version = version;
            h.base = base;
            h.notes = notes;
            h.remove = removes;
            return report(s.importPatch(dir, h, parseRules(groups)));
        }
    } catch (const CLI::Error& e) {
        return app.exit(e);
    }

    if (*list) {
        for (const auto& m : s.list()) {
            std::printf("%-16s %-6s %-12s %6zu files  %10s  %s  %s\n", m.version.c_str(),
                        m.kind == rel::Kind::Full ? "full" : "patch", m.base.empty() ? "" : ("on " + m.base).c_str(),
                        m.files.size(), human(m.totalSize()).c_str(), m.created.c_str(), m.notes.c_str());
        }
        return 0;
    }
    if (*show) {
        auto m = resolved ? s.load(version) : s.raw(version);
        if (auto* e = std::get_if<rel::ConfigError>(&m)) {
            std::cerr << "error: " << e->message << "\n";
            return 1;
        }
        std::cout << rel::toJson(std::get<rel::Manifest>(m));
        return 0;
    }
    if (*check) {
        auto m = s.load(version);
        if (auto* e = std::get_if<rel::ConfigError>(&m)) {
            std::cerr << "error: " << e->message << "\n";
            return 1;
        }
        const auto& target = std::get<rel::Manifest>(m);
        std::vector<std::string> errors;
        const auto changes = rel::diff(target, rel::scan(dir, target.keep, nullptr, &errors));
        for (const auto& e : errors)
            std::cerr << "warning: " << e << "\n";
        std::size_t shown = 0;
        for (const auto& c : changes) {
            if ((!group.empty() && c.group != group) || (!kind.empty() && kind != rel::toString(c.kind)))
                continue;
            std::printf("%-7s %10s  %-12s %s\n", rel::toString(c.kind), human(c.size).c_str(), c.group.c_str(), c.path.c_str());
            ++shown;
        }
        std::printf("%zu change%s (%zu total) against %s\n", shown, shown == 1 ? "" : "s", changes.size(), version.c_str());
        return changes.empty() ? 0 : 2;
    }
    return 0;
}
