#pragma once

// Product releases: manifest format, release store, and local install checking (plan phase 7).
//
// A release is described by a manifest (JSON, "simcontrol-release/1"):
//
//   {
//     "format":  "simcontrol-release/1",
//     "product": "sim",
//     "version": "2.4.1",
//     "kind":    "patch",                 // "full": complete file list | "patch": changes on top of "base"
//     "base":    "2.4.0",                 // patch only
//     "created": "2026-11-28T10:15:00Z",
//     "notes":   "Visual hotfix",
//     "keep":    ["logs/**", "config/local/**"],   // never compared, overwritten or deleted on PCs
//     "files": [                          // sorted by path; "/" separators, relative to the install dir
//       {"path": "bin/visual.exe", "size": 18874368, "sha256": "9f2c…", "group": "bin"}
//     ],
//     "delete": ["bin/old_shader.dll"]    // patch only: removed from the base's file list
//   }
//
// The store (on the orchestrator) keeps every file once, under its hash:
//
//   <store>/<version>/manifest.json
//   <store>/objects/<first 2 hex>/<sha256>
//
// A patch is resolved by applying it to its (resolved) base, so a PC is always synced to a
// complete file list: files to add, files to update (hash differs), files to delete (not in the
// release). The PC keeps <install>/.simcontrol/ for its hash cache and installed version.

#include "simcore/config.h"

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace simcore::release {

inline constexpr std::string_view kFormat = "simcontrol-release/1";
inline constexpr std::string_view kStateDir = ".simcontrol";   // per install dir, never synced

using config::ConfigError;
using config::Result;

struct FileEntry {
    std::string path;      // relative, "/" separated, validated by checkPath()
    std::uint64_t size = 0;
    std::string sha256;
    std::string group;     // for filtering / patching a group of files; default: top-level folder
};

enum class Kind { Full, Patch };

struct Manifest {
    std::string product;
    std::string version;
    Kind kind = Kind::Full;
    std::string base;                  // patch: version it applies to
    std::string created;               // ISO 8601 UTC
    std::string notes;
    std::vector<std::string> keep;     // glob patterns ("*" within a folder, "**" across folders)
    std::vector<FileEntry> files;      // sorted by path
    std::vector<std::string> remove;   // patch: paths deleted from the base ("delete" in JSON)

    const FileEntry* find(std::string_view path) const;
    std::uint64_t totalSize() const;
};

std::string toJson(const Manifest& m);  // one file per line, diff-friendly
Result<Manifest> parseManifest(std::string_view json);

// Error text if `path` is not a safe relative path (absolute, "..", "\\", empty parts, state dir).
std::optional<std::string> checkPath(std::string_view path);
bool globMatch(std::string_view pattern, std::string_view path);
bool isKept(const std::vector<std::string>& keep, std::string_view path);

// Full manifest of `patch` applied on top of the full manifest `base`.
Manifest applyPatch(const Manifest& base, const Manifest& patch);

// ---------------------------------------------------------------- installed files on a PC

// Remembers hashes by (size, mtime) so a re-check only hashes files that changed.
class HashCache {
public:
    void load(const std::filesystem::path& file);
    void save(const std::filesystem::path& file) const;
    std::optional<std::string> get(const std::string& path, std::uint64_t size, std::int64_t mtime) const;
    void put(const std::string& path, std::uint64_t size, std::int64_t mtime, std::string sha256);
    void prune(const std::vector<FileEntry>& present);  // forget files that are gone

private:
    struct Item { std::uint64_t size; std::int64_t mtime; std::string sha256; };
    std::map<std::string, Item> items_;
};

// Hashes every file under `root` (except .simcontrol/ and `keep` matches). A missing root is
// an empty install. Unreadable files are reported in `errors`.
std::vector<FileEntry> scan(const std::filesystem::path& root, const std::vector<std::string>& keep,
                            HashCache* cache = nullptr, std::vector<std::string>* errors = nullptr);

enum class ChangeKind { Add, Update, Delete };
const char* toString(ChangeKind kind);  // "add", "update", "delete"
std::optional<ChangeKind> parseChangeKind(std::string_view text);

struct Change {
    std::string path;
    ChangeKind kind = ChangeKind::Add;
    std::uint64_t size = 0;            // target size (add/update), local size (delete)
    std::string sha256;                // target hash; empty for delete
    std::string group;
};

// What has to happen to `local` to match the full manifest `target`, sorted by path.
std::vector<Change> diff(const Manifest& target, const std::vector<FileEntry>& local);

// ---------------------------------------------------------------- release store (orchestrator)

struct GroupRule {
    std::string pattern;   // glob on the path
    std::string group;
};

class Store {
public:
    explicit Store(std::filesystem::path root);

    const std::filesystem::path& root() const { return root_; }
    std::filesystem::path objectPath(std::string_view sha256) const;

    // Manifests as stored (patches unresolved), newest "created" first.
    std::vector<Manifest> list() const;
    // Stored manifest of one version (unresolved).
    Result<Manifest> raw(const std::string& version) const;
    // Full file list of a version (patch chain resolved).
    Result<Manifest> load(const std::string& version) const;

    // Imports every file under `dir` as a full release. Header fields (product, version, notes,
    // keep) come from `header`. Fails if the version exists.
    Result<Manifest> importFull(const std::filesystem::path& dir, Manifest header,
                                const std::vector<GroupRule>& rules = {});
    // Imports the files under `dir` as changes on top of header.base, and deletes `remove`.
    Result<Manifest> importPatch(const std::filesystem::path& dir, Manifest header,
                                 const std::vector<GroupRule>& rules = {});

private:
    Result<std::vector<FileEntry>> importFiles(const std::filesystem::path& dir, const std::vector<GroupRule>& rules,
                                               const Manifest* base);
    Result<Manifest> save(Manifest m);

    std::filesystem::path root_;
};

// Error text if `version` is not usable as a store folder name (letters, digits, . - _ +).
std::optional<std::string> checkVersion(std::string_view version);
std::string groupFor(std::string_view path, const std::vector<GroupRule>& rules);
std::string nowIso8601();

} // namespace simcore::release
