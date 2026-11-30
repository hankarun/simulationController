#pragma once

// Minimal per-platform process control used by ProcessManager.
//   POSIX:   fork/exec into a new process group; stop = SIGTERM to the group, kill = SIGKILL.
//   Windows: CreateProcess inside a Job Object (kills the whole tree); stop = WM_CLOSE to the
//            app's top-level windows, kill = TerminateJobObject.

#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <string>
#include <vector>

namespace simclient::process {

struct LaunchSpec {
    std::string path;
    std::vector<std::string> args;
    std::string workingDir;                    // empty = agent's working directory
    std::map<std::string, std::string> env;    // added to / overriding the agent's environment
    std::filesystem::path outputFile;          // stdout + stderr appended here (empty = discard)
};

struct Child {
    std::uint32_t pid = 0;
    std::intptr_t process = 0;                 // Windows: process HANDLE
    std::intptr_t job = 0;                     // Windows: job HANDLE
};

struct Exit {
    int code = 0;
    bool abnormal = false;                     // killed by a signal (POSIX) / non-zero exit
};

// Starts the process. On failure returns false and sets `error` (e.g. "No such file or directory").
bool spawn(const LaunchSpec& spec, Child& child, std::string& error);

// Non-blocking: the exit status if the process has ended (and reaps it), else nullopt.
std::optional<Exit> poll(Child& child);

void requestStop(Child& child);   // ask politely
void kill(Child& child);          // whole process tree, now
void release(Child& child);       // free handles after the process ended

// True if something accepts TCP connections on 127.0.0.1:<port>.
bool tcpPortOpen(unsigned short port);

} // namespace simclient::process
