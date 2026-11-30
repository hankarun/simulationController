#include "child_process.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include <cerrno>
#include <cstdlib>
#include <cstring>

extern char** environ;

namespace simclient::process {

namespace {

// Resolves a bare program name through PATH (execve does not search). Done before fork:
// only async-signal-safe calls are allowed in the child of a multithreaded process.
std::string resolveProgram(const std::string& path) {
    if (path.find('/') != std::string::npos)
        return std::filesystem::absolute(path).string();  // relative to the agent's directory
    const char* env = std::getenv("PATH");
    std::string dirs = env ? env : "/usr/bin:/bin";
    std::size_t start = 0;
    while (start <= dirs.size()) {
        auto end = dirs.find(':', start);
        if (end == std::string::npos)
            end = dirs.size();
        auto candidate = std::filesystem::path(dirs.substr(start, end - start)) / path;
        if (::access(candidate.c_str(), X_OK) == 0)
            return candidate.string();
        start = end + 1;
    }
    return path;  // let execve report ENOENT
}

std::vector<std::string> mergedEnvironment(const std::map<std::string, std::string>& overrides) {
    std::map<std::string, std::string> env;
    for (char** e = environ; e && *e; ++e) {
        std::string_view kv(*e);
        const auto eq = kv.find('=');
        if (eq != std::string_view::npos)
            env[std::string(kv.substr(0, eq))] = std::string(kv.substr(eq + 1));
    }
    for (const auto& [k, v] : overrides)
        env[k] = v;
    std::vector<std::string> out;
    for (const auto& [k, v] : env)
        out.push_back(k + "=" + v);
    return out;
}

std::vector<char*> pointers(std::vector<std::string>& strings) {
    std::vector<char*> out;
    for (auto& s : strings)
        out.push_back(s.data());
    out.push_back(nullptr);
    return out;
}

} // namespace

bool spawn(const LaunchSpec& spec, Child& child, std::string& error) {
    const std::string program = resolveProgram(spec.path);
    std::vector<std::string> argStrings{spec.path};
    argStrings.insert(argStrings.end(), spec.args.begin(), spec.args.end());
    auto argv = pointers(argStrings);
    auto envStrings = mergedEnvironment(spec.env);
    auto envp = pointers(envStrings);

    int outFd = -1;
    if (!spec.outputFile.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(spec.outputFile.parent_path(), ec);
        outFd = ::open(spec.outputFile.c_str(), O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644);
    }
    if (outFd < 0)
        outFd = ::open("/dev/null", O_WRONLY | O_CLOEXEC);
    const int nullIn = ::open("/dev/null", O_RDONLY | O_CLOEXEC);

    // The child writes errno here if chdir/exec fails; on success exec closes it (CLOEXEC) and
    // the parent reads EOF.
    int errPipe[2];
    if (::pipe(errPipe) != 0) {
        error = std::string("pipe: ") + std::strerror(errno);
        ::close(outFd);
        ::close(nullIn);
        return false;
    }
    ::fcntl(errPipe[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(errPipe[1], F_SETFD, FD_CLOEXEC);

    const pid_t pid = ::fork();
    if (pid == 0) {
        ::setpgid(0, 0);  // own process group: stop/kill reaches the app's children too
        ::signal(SIGPIPE, SIG_DFL);
        ::dup2(nullIn, STDIN_FILENO);
        ::dup2(outFd, STDOUT_FILENO);
        ::dup2(outFd, STDERR_FILENO);
        int stage = 0;
        if (!spec.workingDir.empty() && ::chdir(spec.workingDir.c_str()) != 0) {
            stage = 1;
        } else {
            ::execve(program.c_str(), argv.data(), envp.data());
            stage = 2;
        }
        const int report[2] = {stage, errno};
        [[maybe_unused]] auto n = ::write(errPipe[1], report, sizeof(report));
        ::_exit(127);
    }

    ::close(errPipe[1]);
    ::close(outFd);
    ::close(nullIn);
    if (pid < 0) {
        error = std::string("fork: ") + std::strerror(errno);
        ::close(errPipe[0]);
        return false;
    }
    ::setpgid(pid, pid);  // also from the parent, so the group exists before we may signal it

    int report[2] = {0, 0};
    ssize_t n;
    do {
        n = ::read(errPipe[0], report, sizeof(report));
    } while (n < 0 && errno == EINTR);
    ::close(errPipe[0]);
    if (n == static_cast<ssize_t>(sizeof(report))) {
        ::waitpid(pid, nullptr, 0);
        error = (report[0] == 1 ? "cannot enter working directory " + spec.workingDir + ": "
                                : "cannot execute " + program + ": ") +
                std::strerror(report[1]);
        return false;
    }

    child.pid = static_cast<std::uint32_t>(pid);
    return true;
}

std::optional<Exit> poll(Child& child) {
    if (child.pid == 0)
        return Exit{};
    int status = 0;
    const pid_t r = ::waitpid(static_cast<pid_t>(child.pid), &status, WNOHANG);
    if (r == 0)
        return std::nullopt;
    if (r < 0)
        return Exit{-1, true};  // not our child any more (should not happen)
    if (WIFEXITED(status))
        return Exit{WEXITSTATUS(status), WEXITSTATUS(status) != 0};
    if (WIFSIGNALED(status))
        return Exit{128 + WTERMSIG(status), true};
    return Exit{-1, true};
}

void requestStop(Child& child) {
    if (child.pid)
        ::kill(-static_cast<pid_t>(child.pid), SIGTERM);
}

void kill(Child& child) {
    if (child.pid)
        ::kill(-static_cast<pid_t>(child.pid), SIGKILL);
}

void release(Child& child) {
    // The leader is reaped in poll(); make sure no grandchildren of the group linger.
    if (child.pid)
        ::kill(-static_cast<pid_t>(child.pid), SIGKILL);
    child = {};
}

bool tcpPortOpen(unsigned short port) {
    const int s = ::socket(AF_INET, SOCK_STREAM, 0);
    if (s < 0)
        return false;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const bool ok = ::connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
    ::close(s);
    return ok;
}

} // namespace simclient::process
