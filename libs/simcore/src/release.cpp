#include "simcore/release.h"

#include "simcore/sha256.h"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <ctime>
#include <fstream>
#include <set>
#include <sstream>

namespace simcore::release {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

Result<std::string> readText(const fs::path& file) {
    std::ifstream in(file, std::ios::binary);
    if (!in)
        return ConfigError{"cannot open " + file.string()};
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

bool writeTextAtomic(const fs::path& file, const std::string& text) {
    std::error_code ec;
    fs::create_directories(file.parent_path(), ec);
    const auto tmp = fs::path(file.string() + ".tmp");
    {
        std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
        if (!out)
            return false;
        out << text;
        if (!out)
            return false;
    }
    fs::rename(tmp, file, ec);
    return !ec;
}

std::string relativeSlash(const fs::path& p) { return p.generic_string(); }

std::int64_t mtimeOf(const fs::directory_entry& e) {
    std::error_code ec;
    return static_cast<std::int64_t>(e.last_write_time(ec).time_since_epoch().count());
}

json entryJson(const FileEntry& f) {
    return {{"path", f.path}, {"size", f.size}, {"sha256", f.sha256}, {"group", f.group}};
}

bool isHex64(std::string_view s) {
    return s.size() == 64 && std::all_of(s.begin(), s.end(), [](char c) { return std::isxdigit(static_cast<unsigned char>(c)) && !std::isupper(static_cast<unsigned char>(c)); });
}

} // namespace

// ------------------------------------------------------------------ manifest

const FileEntry* Manifest::find(std::string_view path) const {
    auto it = std::lower_bound(files.begin(), files.end(), path, [](const FileEntry& f, std::string_view p) { return f.path < p; });
    return it != files.end() && it->path == path ? &*it : nullptr;
}

std::uint64_t Manifest::totalSize() const {
    std::uint64_t n = 0;
    for (const auto& f : files)
        n += f.size;
    return n;
}

std::string toJson(const Manifest& m) {
    json head{{"format", kFormat},
              {"product", m.product},
              {"version", m.version},
              {"kind", m.kind == Kind::Full ? "full" : "patch"}};
    if (m.kind == Kind::Patch)
        head["base"] = m.base;
    head["created"] = m.created;
    head["notes"] = m.notes;
    head["keep"] = m.keep;

    // Header via nlohmann, then the lists with one entry per line so manifests diff well in git.
    std::string out = head.dump(2);
    out.erase(out.size() - 2);  // drop "\n}"
    out += ",\n  \"files\": [";
    for (std::size_t i = 0; i < m.files.size(); ++i)
        out += (i ? ",\n    " : "\n    ") + entryJson(m.files[i]).dump();
    out += m.files.empty() ? "]" : "\n  ]";
    if (m.kind == Kind::Patch) {
        out += ",\n  \"delete\": [";
        for (std::size_t i = 0; i < m.remove.size(); ++i)
            out += (i ? ",\n    " : "\n    ") + json(m.remove[i]).dump();
        out += m.remove.empty() ? "]" : "\n  ]";
    }
    return out + "\n}\n";
}

Result<Manifest> parseManifest(std::string_view text) {
    try {
        const auto j = json::parse(text);
        if (j.value("format", "") != kFormat)
            return ConfigError{"not a " + std::string(kFormat) + " manifest"};
        Manifest m;
        m.product = j.value("product", "");
        m.version = j.value("version", "");
        const auto kind = j.value("kind", "full");
        if (kind == "full")
            m.kind = Kind::Full;
        else if (kind == "patch")
            m.kind = Kind::Patch;
        else
            return ConfigError{"kind must be \"full\" or \"patch\""};
        m.base = j.value("base", "");
        m.created = j.value("created", "");
        m.notes = j.value("notes", "");
        m.keep = j.value("keep", std::vector<std::string>{});
        if (m.version.empty())
            return ConfigError{"version is missing"};
        if (m.kind == Kind::Patch && m.base.empty())
            return ConfigError{"patch needs a base version"};

        std::set<std::string> seen;
        for (const auto& f : j.value("files", json::array())) {
            FileEntry e{f.at("path").get<std::string>(), f.at("size").get<std::uint64_t>(),
                        f.at("sha256").get<std::string>(), f.value("group", "")};
            if (auto err = checkPath(e.path))
                return ConfigError{"files: " + *err};
            if (!isHex64(e.sha256))
                return ConfigError{"files: " + e.path + ": sha256 must be 64 lower-case hex digits"};
            if (!seen.insert(e.path).second)
                return ConfigError{"files: " + e.path + " is listed twice"};
            m.files.push_back(std::move(e));
        }
        for (const auto& p : j.value("delete", std::vector<std::string>{})) {
            if (auto err = checkPath(p))
                return ConfigError{"delete: " + *err};
            m.remove.push_back(p);
        }
        std::sort(m.files.begin(), m.files.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
        return m;
    } catch (const std::exception& e) {
        return ConfigError{e.what()};
    }
}

std::optional<std::string> checkPath(std::string_view path) {
    if (path.empty())
        return std::string("empty path");
    if (path.find('\\') != std::string_view::npos || path.find(':') != std::string_view::npos || path.front() == '/')
        return "'" + std::string(path) + "' must be relative and use '/'";
    std::size_t start = 0;
    while (start <= path.size()) {
        const auto end = std::min(path.find('/', start), path.size());
        const auto part = path.substr(start, end - start);
        if (part.empty() || part == "." || part == "..")
            return "'" + std::string(path) + "' contains an empty, '.' or '..' part";
        if (start == 0 && part == kStateDir)
            return "'" + std::string(path) + "' is inside the reserved " + std::string(kStateDir) + " folder";
        start = end + 1;
    }
    return std::nullopt;
}

bool globMatch(std::string_view pattern, std::string_view path) {
    // "**" matches across "/", "*" and "?" stay within one path part.
    if (pattern.empty())
        return path.empty();
    if (pattern.starts_with("**")) {
        auto rest = pattern.substr(2);
        if (rest.starts_with('/'))
            rest.remove_prefix(1);
        for (std::size_t i = 0; i <= path.size(); ++i)
            if ((i == 0 || path[i - 1] == '/' || rest.empty()) && globMatch(rest, path.substr(i)))
                return true;
        return false;
    }
    if (pattern.front() == '*') {
        for (std::size_t i = 0; i <= path.size(); ++i) {
            if (globMatch(pattern.substr(1), path.substr(i)))
                return true;
            if (i < path.size() && path[i] == '/')
                break;
        }
        return false;
    }
    if (path.empty())
        return false;
    if (pattern.front() == '?' ? path.front() != '/' : pattern.front() == path.front())
        return globMatch(pattern.substr(1), path.substr(1));
    return false;
}

bool isKept(const std::vector<std::string>& keep, std::string_view path) {
    return std::any_of(keep.begin(), keep.end(), [&](const auto& p) { return globMatch(p, path); });
}

Manifest applyPatch(const Manifest& base, const Manifest& patch) {
    Manifest out = patch;
    out.kind = Kind::Full;
    out.base.clear();
    out.remove.clear();
    if (out.keep.empty())
        out.keep = base.keep;
    if (out.product.empty())
        out.product = base.product;

    std::map<std::string, FileEntry> files;
    for (const auto& f : base.files)
        files[f.path] = f;
    for (const auto& r : patch.remove)
        files.erase(r);
    for (const auto& f : patch.files)
        files[f.path] = f;
    out.files.clear();
    for (auto& [p, f] : files)
        out.files.push_back(std::move(f));
    return out;
}

// ------------------------------------------------------------------ installed files

void HashCache::load(const fs::path& file) {
    items_.clear();
    auto text = readText(file);
    if (std::holds_alternative<ConfigError>(text))
        return;
    try {
        for (const auto& [path, v] : json::parse(std::get<std::string>(text)).items())
            items_[path] = {v.at(0).get<std::uint64_t>(), v.at(1).get<std::int64_t>(), v.at(2).get<std::string>()};
    } catch (const std::exception&) {
        items_.clear();  // corrupt cache: rehash everything
    }
}

void HashCache::save(const fs::path& file) const {
    json j = json::object();
    for (const auto& [path, it] : items_)
        j[path] = json::array({it.size, it.mtime, it.sha256});
    writeTextAtomic(file, j.dump());
}

std::optional<std::string> HashCache::get(const std::string& path, std::uint64_t size, std::int64_t mtime) const {
    auto it = items_.find(path);
    if (it == items_.end() || it->second.size != size || it->second.mtime != mtime)
        return std::nullopt;
    return it->second.sha256;
}

void HashCache::put(const std::string& path, std::uint64_t size, std::int64_t mtime, std::string sha) {
    items_[path] = {size, mtime, std::move(sha)};
}

void HashCache::prune(const std::vector<FileEntry>& present) {
    std::set<std::string> keepPaths;
    for (const auto& f : present)
        keepPaths.insert(f.path);
    std::erase_if(items_, [&](const auto& kv) { return !keepPaths.count(kv.first); });
}

std::vector<FileEntry> scan(const fs::path& root, const std::vector<std::string>& keep, HashCache* cache,
                            std::vector<std::string>* errors) {
    std::vector<FileEntry> out;
    std::error_code ec;
    if (!fs::is_directory(root, ec))
        return out;

    fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
    for (; it != end; it.increment(ec)) {
        if (ec) {
            if (errors)
                errors->push_back(ec.message());
            ec.clear();
            continue;
        }
        const auto rel = relativeSlash(fs::relative(it->path(), root, ec));
        if (it.depth() == 0 && it->path().filename() == kStateDir) {
            it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(ec) || isKept(keep, rel))
            continue;

        FileEntry f;
        f.path = rel;
        f.size = it->file_size(ec);
        const auto mtime = mtimeOf(*it);
        if (auto cached = cache ? cache->get(rel, f.size, mtime) : std::nullopt) {
            f.sha256 = *cached;
        } else if (auto h = sha256File(it->path())) {
            f.sha256 = *h;
            if (cache)
                cache->put(rel, f.size, mtime, f.sha256);
        } else {
            if (errors)
                errors->push_back("cannot read " + rel);
            continue;
        }
        out.push_back(std::move(f));
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
    if (cache)
        cache->prune(out);
    return out;
}

const char* toString(ChangeKind kind) {
    switch (kind) {
    case ChangeKind::Add:    return "add";
    case ChangeKind::Update: return "update";
    case ChangeKind::Delete: return "delete";
    }
    return "?";
}

std::optional<ChangeKind> parseChangeKind(std::string_view text) {
    if (text == "add") return ChangeKind::Add;
    if (text == "update") return ChangeKind::Update;
    if (text == "delete") return ChangeKind::Delete;
    return std::nullopt;
}

std::vector<Change> diff(const Manifest& target, const std::vector<FileEntry>& local) {
    std::vector<Change> out;
    std::map<std::string_view, const FileEntry*> have;
    for (const auto& f : local)
        if (!isKept(target.keep, f.path))
            have[f.path] = &f;

    for (const auto& f : target.files) {
        if (isKept(target.keep, f.path))
            continue;
        auto it = have.find(f.path);
        if (it == have.end())
            out.push_back({f.path, ChangeKind::Add, f.size, f.sha256, f.group});
        else if (it->second->sha256 != f.sha256)
            out.push_back({f.path, ChangeKind::Update, f.size, f.sha256, f.group});
        if (it != have.end())
            have.erase(it);
    }
    for (const auto& [path, f] : have) {
        const auto slash = path.find('/');
        out.push_back({f->path, ChangeKind::Delete, f->size, "",
                       slash == std::string_view::npos ? "(root)" : std::string(path.substr(0, slash))});
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
    return out;
}

// ------------------------------------------------------------------ store

std::string groupFor(std::string_view path, const std::vector<GroupRule>& rules) {
    for (const auto& r : rules)
        if (globMatch(r.pattern, path))
            return r.group;
    const auto slash = path.find('/');
    return slash == std::string_view::npos ? "(root)" : std::string(path.substr(0, slash));
}

std::string nowIso8601() {
    const auto t = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm tm{};
#ifdef _WIN32
    gmtime_s(&tm, &t);
#else
    gmtime_r(&t, &tm);
#endif
    char buf[32];
    std::strftime(buf, sizeof(buf), "%Y-%m-%dT%H:%M:%SZ", &tm);
    return buf;
}

Store::Store(fs::path root) : root_(std::move(root)) {}

fs::path Store::objectPath(std::string_view sha) const {
    return root_ / "objects" / std::string(sha.substr(0, 2)) / std::string(sha);
}

std::vector<Manifest> Store::list() const {
    std::vector<Manifest> out;
    std::error_code ec;
    for (const auto& e : fs::directory_iterator(root_, ec)) {
        if (!e.is_directory() || e.path().filename() == "objects")
            continue;
        if (auto m = raw(e.path().filename().string()); std::holds_alternative<Manifest>(m))
            out.push_back(std::move(std::get<Manifest>(m)));
    }
    std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.created > b.created; });
    return out;
}

std::optional<std::string> checkVersion(std::string_view version) {
    if (version.empty() || version.size() > 64)
        return std::string("version must be 1-64 characters");
    for (char c : version)
        if (!std::isalnum(static_cast<unsigned char>(c)) && c != '.' && c != '-' && c != '_' && c != '+')
            return "invalid version '" + std::string(version) + "': use letters, digits and . - _ +";
    if (version == "objects" || version.front() == '.')
        return "invalid version '" + std::string(version) + "'";
    return std::nullopt;
}

Result<Manifest> Store::raw(const std::string& version) const {
    if (auto err = checkVersion(version))
        return ConfigError{*err};
    auto text = readText(root_ / version / "manifest.json");
    if (auto* e = std::get_if<ConfigError>(&text))
        return ConfigError{"release " + version + ": " + e->message};
    auto m = parseManifest(std::get<std::string>(text));
    if (auto* e = std::get_if<ConfigError>(&m))
        return ConfigError{"release " + version + ": " + e->message};
    return m;
}

Result<Manifest> Store::load(const std::string& version) const {
    std::vector<Manifest> chain;
    std::set<std::string> seen;
    std::string v = version;
    for (;;) {
        if (!seen.insert(v).second)
            return ConfigError{"release " + version + ": patch chain loops at " + v};
        auto m = raw(v);
        if (auto* e = std::get_if<ConfigError>(&m))
            return *e;
        chain.push_back(std::move(std::get<Manifest>(m)));
        if (chain.back().kind == Kind::Full)
            break;
        v = chain.back().base;
    }
    Manifest full = std::move(chain.back());
    for (auto it = std::next(chain.rbegin()); it != chain.rend(); ++it)
        full = applyPatch(full, *it);
    return full;
}

Result<std::vector<FileEntry>> Store::importFiles(const fs::path& dir, const std::vector<GroupRule>& rules,
                                                  const Manifest* base) {
    std::vector<std::string> errors;
    auto files = scan(dir, {}, nullptr, &errors);
    if (!errors.empty())
        return ConfigError{errors.front()};
    for (auto& f : files) {
        if (auto err = checkPath(f.path))
            return ConfigError{*err};
        // A patched file keeps its group unless a rule says otherwise.
        const FileEntry* old = base ? base->find(f.path) : nullptr;
        f.group = old && rules.empty() ? old->group : groupFor(f.path, rules);

        const auto obj = objectPath(f.sha256);
        std::error_code ec;
        if (fs::exists(obj, ec))
            continue;
        fs::create_directories(obj.parent_path(), ec);
        const auto tmp = fs::path(obj.string() + ".tmp");
        fs::copy_file(dir / fs::path(f.path), tmp, fs::copy_options::overwrite_existing, ec);
        if (!ec)
            fs::rename(tmp, obj, ec);
        if (ec)
            return ConfigError{"cannot store " + f.path + ": " + ec.message()};
    }
    return files;
}

Result<Manifest> Store::save(Manifest m) {
    const auto dir = root_ / m.version;
    if (m.created.empty())
        m.created = nowIso8601();
    if (!writeTextAtomic(dir / "manifest.json", toJson(m)))
        return ConfigError{"cannot write " + (dir / "manifest.json").string()};
    return m;
}

Result<Manifest> Store::importFull(const fs::path& dir, Manifest header, const std::vector<GroupRule>& rules) {
    if (std::error_code ec; !fs::is_directory(dir, ec))
        return ConfigError{dir.string() + " is not a directory"};
    if (auto err = checkVersion(header.version))
        return ConfigError{*err};
    if (std::holds_alternative<Manifest>(raw(header.version)))
        return ConfigError{"release " + header.version + " already exists"};
    auto files = importFiles(dir, rules, nullptr);
    if (auto* e = std::get_if<ConfigError>(&files))
        return *e;
    header.kind = Kind::Full;
    header.base.clear();
    header.remove.clear();
    header.files = std::move(std::get<std::vector<FileEntry>>(files));
    std::erase_if(header.files, [&](const FileEntry& f) { return isKept(header.keep, f.path); });
    return save(std::move(header));
}

Result<Manifest> Store::importPatch(const fs::path& dir, Manifest header, const std::vector<GroupRule>& rules) {
    if (auto err = checkVersion(header.version))
        return ConfigError{*err};
    if (std::holds_alternative<Manifest>(raw(header.version)))
        return ConfigError{"release " + header.version + " already exists"};
    auto base = load(header.base);
    if (auto* e = std::get_if<ConfigError>(&base))
        return ConfigError{"base: " + e->message};
    const auto& b = std::get<Manifest>(base);
    for (const auto& r : header.remove) {
        if (auto err = checkPath(r))
            return ConfigError{"delete: " + *err};
        if (!b.find(r))
            return ConfigError{"delete: " + r + " is not in release " + header.base};
    }

    std::vector<FileEntry> files;
    if (std::error_code ec; !dir.empty() && fs::is_directory(dir, ec)) {
        auto imported = importFiles(dir, rules, &b);
        if (auto* e = std::get_if<ConfigError>(&imported))
            return *e;
        files = std::move(std::get<std::vector<FileEntry>>(imported));
        // Files identical to the base are no change: leave them out of the patch.
        std::erase_if(files, [&](const FileEntry& f) {
            const auto* old = b.find(f.path);
            return old && old->sha256 == f.sha256;
        });
    }
    if (files.empty() && header.remove.empty())
        return ConfigError{"patch changes nothing compared to " + header.base};
    header.kind = Kind::Patch;
    if (header.product.empty())
        header.product = b.product;
    if (header.keep.empty())
        header.keep = b.keep;
    header.files = std::move(files);
    return save(std::move(header));
}

} // namespace simcore::release
