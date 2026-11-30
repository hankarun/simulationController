#include "child_process.h"

#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>

#include <map>

namespace simclient::process {

namespace {

std::wstring widen(const std::string& s) {
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), nullptr, 0);
    std::wstring out(static_cast<std::size_t>(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), out.data(), n);
    return out;
}

std::string lastError() {
    const DWORD code = GetLastError();
    char* buf = nullptr;
    FormatMessageA(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM | FORMAT_MESSAGE_IGNORE_INSERTS,
                   nullptr, code, 0, reinterpret_cast<char*>(&buf), 0, nullptr);
    std::string msg = buf ? buf : "error " + std::to_string(code);
    LocalFree(buf);
    while (!msg.empty() && (msg.back() == '\n' || msg.back() == '\r'))
        msg.pop_back();
    return msg;
}

// Quotes one argument the way CommandLineToArgvW / the MSVC runtime parse it.
void appendQuoted(std::wstring& cmd, const std::wstring& arg) {
    if (!cmd.empty())
        cmd += L' ';
    if (!arg.empty() && arg.find_first_of(L" \t\n\v\"") == std::wstring::npos) {
        cmd += arg;
        return;
    }
    cmd += L'"';
    for (auto it = arg.begin();; ++it) {
        std::size_t backslashes = 0;
        while (it != arg.end() && *it == L'\\') {
            ++it;
            ++backslashes;
        }
        if (it == arg.end()) {
            cmd.append(backslashes * 2, L'\\');
            break;
        }
        if (*it == L'"') {
            cmd.append(backslashes * 2 + 1, L'\\');
        } else {
            cmd.append(backslashes, L'\\');
        }
        cmd += *it;
    }
    cmd += L'"';
}

// Current environment with overrides, as a sorted, double-NUL-terminated block.
std::wstring environmentBlock(const std::map<std::string, std::string>& overrides) {
    struct Less {  // environment names are case-insensitive on Windows
        bool operator()(const std::wstring& a, const std::wstring& b) const { return _wcsicmp(a.c_str(), b.c_str()) < 0; }
    };
    std::map<std::wstring, std::wstring, Less> env;
    if (wchar_t* block = GetEnvironmentStringsW()) {
        for (const wchar_t* p = block; *p; p += wcslen(p) + 1) {
            std::wstring kv(p);
            const auto eq = kv.find(L'=', 1);  // entries like "=C:=C:\" start with '='
            if (eq != std::wstring::npos)
                env[kv.substr(0, eq)] = kv.substr(eq + 1);
        }
        FreeEnvironmentStringsW(block);
    }
    for (const auto& [k, v] : overrides)
        env[widen(k)] = widen(v);
    std::wstring out;
    for (const auto& [k, v] : env) {
        out += k + L"=" + v;
        out += L'\0';
    }
    out += L'\0';
    return out;
}

BOOL CALLBACK closeWindowsOf(HWND hwnd, LPARAM pid) {
    DWORD owner = 0;
    GetWindowThreadProcessId(hwnd, &owner);
    if (owner == static_cast<DWORD>(pid) && IsWindowVisible(hwnd))
        PostMessageW(hwnd, WM_CLOSE, 0, 0);
    return TRUE;
}

} // namespace

bool spawn(const LaunchSpec& spec, Child& child, std::string& error) {
    std::wstring cmd;
    appendQuoted(cmd, widen(spec.path));
    for (const auto& a : spec.args)
        appendQuoted(cmd, widen(a));

    SECURITY_ATTRIBUTES inherit{sizeof(inherit), nullptr, TRUE};
    HANDLE out = INVALID_HANDLE_VALUE;
    if (!spec.outputFile.empty()) {
        std::error_code ec;
        std::filesystem::create_directories(spec.outputFile.parent_path(), ec);
        out = CreateFileW(spec.outputFile.wstring().c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE,
                          &inherit, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    }
    if (out == INVALID_HANDLE_VALUE)
        out = CreateFileW(L"NUL", GENERIC_WRITE, FILE_SHARE_WRITE, &inherit, OPEN_EXISTING, 0, nullptr);
    HANDLE in = CreateFileW(L"NUL", GENERIC_READ, FILE_SHARE_READ, &inherit, OPEN_EXISTING, 0, nullptr);

    STARTUPINFOW si{};
    si.cb = sizeof(si);
    si.dwFlags = STARTF_USESTDHANDLES;
    si.hStdInput = in;
    si.hStdOutput = out;
    si.hStdError = out;

    // Kill-on-close job: the app and everything it spawns die with the job (or with the agent).
    HANDLE job = CreateJobObjectW(nullptr, nullptr);
    JOBOBJECT_EXTENDED_LIMIT_INFORMATION limits{};
    limits.BasicLimitInformation.LimitFlags = JOB_OBJECT_LIMIT_KILL_ON_JOB_CLOSE;
    SetInformationJobObject(job, JobObjectExtendedLimitInformation, &limits, sizeof(limits));

    auto envBlock = environmentBlock(spec.env);
    const std::wstring cwd = widen(spec.workingDir);
    PROCESS_INFORMATION pi{};
    // Output goes to a file, so console apps get no console window of their own.
    const DWORD flags = CREATE_SUSPENDED | CREATE_UNICODE_ENVIRONMENT | CREATE_NEW_PROCESS_GROUP | CREATE_NO_WINDOW;
    const BOOL ok = CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, TRUE, flags, envBlock.data(),
                                   cwd.empty() ? nullptr : cwd.c_str(), &si, &pi);
    const std::string spawnError = ok ? std::string{} : lastError();
    CloseHandle(out);
    CloseHandle(in);
    if (!ok) {
        CloseHandle(job);
        error = "cannot start " + spec.path + ": " + spawnError;
        return false;
    }
    AssignProcessToJobObject(job, pi.hProcess);
    ResumeThread(pi.hThread);
    CloseHandle(pi.hThread);

    child.pid = pi.dwProcessId;
    child.process = reinterpret_cast<std::intptr_t>(pi.hProcess);
    child.job = reinterpret_cast<std::intptr_t>(job);
    return true;
}

std::optional<Exit> poll(Child& child) {
    auto h = reinterpret_cast<HANDLE>(child.process);
    if (!h)
        return Exit{};
    if (WaitForSingleObject(h, 0) != WAIT_OBJECT_0)
        return std::nullopt;
    DWORD code = 0;
    GetExitCodeProcess(h, &code);
    return Exit{static_cast<int>(code), code != 0};
}

void requestStop(Child& child) {
    // GUI apps: close their windows. Console apps cannot be signalled from a windowless agent;
    // they are killed when the graceful timeout passes.
    if (child.pid)
        EnumWindows(closeWindowsOf, static_cast<LPARAM>(child.pid));
}

void kill(Child& child) {
    if (child.job)
        TerminateJobObject(reinterpret_cast<HANDLE>(child.job), 1);
    else if (child.process)
        TerminateProcess(reinterpret_cast<HANDLE>(child.process), 1);
}

void release(Child& child) {
    if (child.job)
        CloseHandle(reinterpret_cast<HANDLE>(child.job));  // kill-on-close takes leftover children along
    if (child.process)
        CloseHandle(reinterpret_cast<HANDLE>(child.process));
    child = {};
}

bool tcpPortOpen(unsigned short port) {
    SOCKET s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET)
        return false;
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    const bool ok = connect(s, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) == 0;
    closesocket(s);
    return ok;
}

} // namespace simclient::process
