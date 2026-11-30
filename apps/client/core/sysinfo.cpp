#include "sysinfo.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <system_error>
#include <thread>
#include <vector>
#include <ctime>

#if defined(_WIN32)
#  ifndef NOMINMAX
#    define NOMINMAX
#  endif
#  include <windows.h>
#  include <pdh.h>
#  include <pdhmsg.h>
#  pragma comment(lib, "pdh.lib")
#else
#  include <dlfcn.h>
#  include <sys/utsname.h>
#endif
#if defined(__APPLE__)
#  include <mach/mach.h>
#  include <sys/sysctl.h>
#  include <sys/time.h>
#endif

namespace simclient {

namespace fs = std::filesystem;
using simcore::protocol::GpuMetrics;
using simcore::protocol::Metrics;

namespace {

std::string trim(std::string s) {
    const auto first = s.find_first_not_of(" \t\r\n");
    if (first == std::string::npos)
        return {};
    return s.substr(first, s.find_last_not_of(" \t\r\n") - first + 1);
}

// ---------------------------------------------------------------- NVML (NVIDIA GPUs)

// Minimal NVML ABI (nvml.h): every call returns 0 on success.
struct NvmlUtilization { unsigned gpu, memory; };
struct NvmlMemory { unsigned long long total, free, used; };
using NvmlDevice = void*;

class Nvml {
public:
    Nvml() {
#if defined(_WIN32)
        lib_ = LoadLibraryW(L"nvml.dll");
        if (!lib_)
            lib_ = LoadLibraryW(L"C:\\Program Files\\NVIDIA Corporation\\NVSMI\\nvml.dll");
#elif !defined(__APPLE__)
        lib_ = dlopen("libnvidia-ml.so.1", RTLD_NOW | RTLD_LOCAL);
#endif
        if (!lib_)
            return;
        init_ = sym<int (*)()>("nvmlInit_v2");
        shutdown_ = sym<int (*)()>("nvmlShutdown");
        count_ = sym<int (*)(unsigned*)>("nvmlDeviceGetCount_v2");
        handle_ = sym<int (*)(unsigned, NvmlDevice*)>("nvmlDeviceGetHandleByIndex_v2");
        name_ = sym<int (*)(NvmlDevice, char*, unsigned)>("nvmlDeviceGetName");
        temp_ = sym<int (*)(NvmlDevice, int, unsigned*)>("nvmlDeviceGetTemperature");
        util_ = sym<int (*)(NvmlDevice, NvmlUtilization*)>("nvmlDeviceGetUtilizationRates");
        mem_ = sym<int (*)(NvmlDevice, NvmlMemory*)>("nvmlDeviceGetMemoryInfo");
        ok_ = init_ && shutdown_ && count_ && handle_ && name_ && temp_ && util_ && mem_ && init_() == 0;
    }
    ~Nvml() {
        if (ok_)
            shutdown_();
#if defined(_WIN32)
        if (lib_)
            FreeLibrary(static_cast<HMODULE>(lib_));
#else
        if (lib_)
            dlclose(lib_);
#endif
    }
    Nvml(const Nvml&) = delete;
    Nvml& operator=(const Nvml&) = delete;

    std::vector<GpuMetrics> sample() const {
        std::vector<GpuMetrics> out;
        unsigned n = 0;
        if (!ok_ || count_(&n) != 0)
            return out;
        for (unsigned i = 0; i < n; ++i) {
            NvmlDevice d = nullptr;
            if (handle_(i, &d) != 0)
                continue;
            GpuMetrics g;
            char name[96] = {};
            if (name_(d, name, sizeof(name)) == 0)
                g.name = name;
            unsigned t = 0;
            if (temp_(d, 0 /* NVML_TEMPERATURE_GPU */, &t) == 0)
                g.tempC = t;
            NvmlUtilization u{};
            if (util_(d, &u) == 0)
                g.loadPercent = u.gpu;
            NvmlMemory m{};
            if (mem_(d, &m) == 0) {
                g.memUsedMb = static_cast<double>(m.used) / (1024.0 * 1024.0);
                g.memTotalMb = static_cast<double>(m.total) / (1024.0 * 1024.0);
            }
            out.push_back(std::move(g));
        }
        return out;
    }

private:
    template <typename F>
    F sym(const char* name) {
#if defined(_WIN32)
        return reinterpret_cast<F>(GetProcAddress(static_cast<HMODULE>(lib_), name));
#else
        return reinterpret_cast<F>(dlsym(lib_, name));
#endif
    }

    void* lib_ = nullptr;
    bool ok_ = false;
    int (*init_)() = nullptr;
    int (*shutdown_)() = nullptr;
    int (*count_)(unsigned*) = nullptr;
    int (*handle_)(unsigned, NvmlDevice*) = nullptr;
    int (*name_)(NvmlDevice, char*, unsigned) = nullptr;
    int (*temp_)(NvmlDevice, int, unsigned*) = nullptr;
    int (*util_)(NvmlDevice, NvmlUtilization*) = nullptr;
    int (*mem_)(NvmlDevice, NvmlMemory*) = nullptr;
};

// ---------------------------------------------------------------- platform readings

struct CpuTimes {
    std::uint64_t busy = 0, total = 0;
};

#if defined(_WIN32)

std::uint64_t fileTime(const FILETIME& f) { return (std::uint64_t(f.dwHighDateTime) << 32) | f.dwLowDateTime; }

bool cpuTimes(CpuTimes& t) {
    FILETIME idle, kernel, user;
    if (!GetSystemTimes(&idle, &kernel, &user))
        return false;
    t.total = fileTime(kernel) + fileTime(user);  // kernel time includes idle time
    t.busy = t.total - fileTime(idle);
    return true;
}

void memory(Metrics& m) {
    MEMORYSTATUSEX s{};
    s.dwLength = sizeof(s);
    if (GlobalMemoryStatusEx(&s)) {
        m.memTotalMb = double(s.ullTotalPhys) / (1024.0 * 1024.0);
        m.memUsedMb = double(s.ullTotalPhys - s.ullAvailPhys) / (1024.0 * 1024.0);
    }
}

std::int64_t uptimeS() { return static_cast<std::int64_t>(GetTickCount64() / 1000); }

std::string narrow(const std::wstring& w) {
    if (w.empty())
        return {};
    const int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string regString(const wchar_t* key, const wchar_t* value) {
    wchar_t buf[256] = {};
    DWORD size = sizeof(buf);
    if (RegGetValueW(HKEY_LOCAL_MACHINE, key, value, RRF_RT_REG_SZ, nullptr, buf, &size) != ERROR_SUCCESS)
        return {};
    return narrow(buf);
}

std::string cpuModel() {
    return trim(regString(L"HARDWARE\\DESCRIPTION\\System\\CentralProcessor\\0", L"ProcessorNameString"));
}

std::string osName() {
    const wchar_t* key = L"SOFTWARE\\Microsoft\\Windows NT\\CurrentVersion";
    auto name = regString(key, L"ProductName");        // says "Windows 10" on Windows 11 too
    const auto build = regString(key, L"CurrentBuildNumber");
    if (!build.empty() && std::atoi(build.c_str()) >= 22000) {
        if (const auto pos = name.find("Windows 10"); pos != std::string::npos)
            name.replace(pos, 10, "Windows 11");
    }
    const auto display = regString(key, L"DisplayVersion");  // "23H2"
    return trim(name + (display.empty() ? "" : " " + display) + (build.empty() ? "" : " (build " + build + ")"));
}

// ACPI thermal zones through performance counters: readable without admin rights. Not every
// board exposes a CPU zone; then the temperature stays unknown.
class ThermalZones {
public:
    ThermalZones() {
        if (PdhOpenQueryW(nullptr, 0, &query_) != ERROR_SUCCESS)
            return;
        // Tenths of Kelvin (newer Windows 10/11), else whole Kelvin.
        if (PdhAddEnglishCounterW(query_, L"\\Thermal Zone Information(*)\\High Precision Temperature", 0,
                                  &counter_) == ERROR_SUCCESS) {
            scale_ = 10.0;
        } else if (PdhAddEnglishCounterW(query_, L"\\Thermal Zone Information(*)\\Temperature", 0, &counter_) !=
                   ERROR_SUCCESS) {
            counter_ = nullptr;
        }
    }
    ~ThermalZones() {
        if (query_)
            PdhCloseQuery(query_);
    }
    ThermalZones(const ThermalZones&) = delete;
    ThermalZones& operator=(const ThermalZones&) = delete;

    double hottestC() {
        if (!counter_ || PdhCollectQueryData(query_) != ERROR_SUCCESS)
            return -1;
        DWORD bytes = 0, count = 0;
        if (PdhGetFormattedCounterArrayW(counter_, PDH_FMT_DOUBLE, &bytes, &count, nullptr) != PDH_MORE_DATA)
            return -1;
        std::vector<unsigned char> buf(bytes);
        auto* items = reinterpret_cast<PDH_FMT_COUNTERVALUE_ITEM_W*>(buf.data());
        if (PdhGetFormattedCounterArrayW(counter_, PDH_FMT_DOUBLE, &bytes, &count, items) != ERROR_SUCCESS)
            return -1;
        double best = -1;
        for (DWORD i = 0; i < count; ++i) {
            const double c = items[i].FmtValue.doubleValue / scale_ - 273.15;
            if (c > 0 && c < 150)
                best = std::max(best, c);
        }
        return best;
    }

private:
    PDH_HQUERY query_ = nullptr;
    PDH_HCOUNTER counter_ = nullptr;
    double scale_ = 1.0;
};

#elif defined(__APPLE__)

bool cpuTimes(CpuTimes& t) {
    host_cpu_load_info_data_t info{};
    mach_msg_type_number_t count = HOST_CPU_LOAD_INFO_COUNT;
    if (host_statistics(mach_host_self(), HOST_CPU_LOAD_INFO, reinterpret_cast<host_info_t>(&info), &count) !=
        KERN_SUCCESS)
        return false;
    const auto& c = info.cpu_ticks;
    t.busy = std::uint64_t(c[CPU_STATE_USER]) + c[CPU_STATE_SYSTEM] + c[CPU_STATE_NICE];
    t.total = t.busy + c[CPU_STATE_IDLE];
    return true;
}

void memory(Metrics& m) {
    std::uint64_t total = 0;
    size_t len = sizeof(total);
    if (sysctlbyname("hw.memsize", &total, &len, nullptr, 0) == 0)
        m.memTotalMb = double(total) / (1024.0 * 1024.0);
    vm_statistics64_data_t vm{};
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    vm_size_t page = 0;
    if (host_page_size(mach_host_self(), &page) == KERN_SUCCESS &&
        host_statistics64(mach_host_self(), HOST_VM_INFO64, reinterpret_cast<host_info64_t>(&vm), &count) ==
            KERN_SUCCESS) {
        // Like Activity Monitor's "Memory Used": app memory + wired + compressed.
        const std::uint64_t pages =
            vm.internal_page_count - vm.purgeable_count + vm.wire_count + vm.compressor_page_count;
        m.memUsedMb = double(pages) * double(page) / (1024.0 * 1024.0);
    }
}

std::int64_t uptimeS() {
    timeval boot{};
    size_t len = sizeof(boot);
    int mib[2] = {CTL_KERN, KERN_BOOTTIME};
    if (sysctl(mib, 2, &boot, &len, nullptr, 0) != 0)
        return -1;
    return static_cast<std::int64_t>(time(nullptr) - boot.tv_sec);
}

std::string cpuModel() {
    char buf[256] = {};
    size_t len = sizeof(buf);
    if (sysctlbyname("machdep.cpu.brand_string", buf, &len, nullptr, 0) != 0)
        return {};
    return trim(buf);
}

std::string osName() {
    char buf[64] = {};
    size_t len = sizeof(buf);
    if (sysctlbyname("kern.osproductversion", buf, &len, nullptr, 0) == 0)
        return std::string("macOS ") + buf;
    return "macOS";
}

#else  // Linux

bool cpuTimes(CpuTimes& t) {
    std::ifstream in("/proc/stat");
    std::string cpu;
    std::uint64_t user = 0, nice = 0, system = 0, idle = 0, iowait = 0, irq = 0, softirq = 0, steal = 0;
    if (!(in >> cpu >> user >> nice >> system >> idle >> iowait >> irq >> softirq >> steal) || cpu != "cpu")
        return false;
    const std::uint64_t idleAll = idle + iowait;
    t.total = user + nice + system + idleAll + irq + softirq + steal;
    t.busy = t.total - idleAll;
    return true;
}

void memory(Metrics& m) {
    std::ifstream in("/proc/meminfo");
    std::string key, unit;
    std::uint64_t value = 0, total = 0, available = 0;
    while (in >> key >> value >> unit) {
        if (key == "MemTotal:")
            total = value;
        else if (key == "MemAvailable:")
            available = value;
    }
    if (total) {
        m.memTotalMb = double(total) / 1024.0;
        m.memUsedMb = double(total - available) / 1024.0;
    }
}

std::int64_t uptimeS() {
    std::ifstream in("/proc/uptime");
    double s = -1;
    in >> s;
    return static_cast<std::int64_t>(s);
}

std::string cpuModel() {
    std::ifstream in("/proc/cpuinfo");
    for (std::string line; std::getline(in, line);)
        if (line.rfind("model name", 0) == 0)
            if (const auto colon = line.find(':'); colon != std::string::npos)
                return trim(line.substr(colon + 1));
    return {};
}

std::string osName() {
    std::ifstream in("/etc/os-release");
    for (std::string line; std::getline(in, line);) {
        if (line.rfind("PRETTY_NAME=", 0) == 0) {
            auto v = line.substr(12);
            v.erase(std::remove(v.begin(), v.end(), '"'), v.end());
            return v;
        }
    }
    utsname u{};
    return uname(&u) == 0 ? std::string(u.sysname) + " " + u.release : "Linux";
}

double readMilliC(const fs::path& file) {
    std::ifstream in(file);
    double v = 0;
    return (in >> v) ? v / 1000.0 : -1;
}

// CPU sensors from hwmon drivers (coretemp, k10temp, ...); else the hottest thermal zone.
double cpuTempC() {
    double best = -1;
    std::error_code ec;
    for (const auto& dir : fs::directory_iterator("/sys/class/hwmon", ec)) {
        std::ifstream nameFile(dir.path() / "name");
        std::string name;
        nameFile >> name;
        if (name != "coretemp" && name != "k10temp" && name != "zenpower" && name != "cpu_thermal")
            continue;
        for (const auto& f : fs::directory_iterator(dir.path(), ec)) {
            const auto file = f.path().filename().string();
            if (file.rfind("temp", 0) == 0 && file.size() > 6 && file.substr(file.size() - 6) == "_input")
                best = std::max(best, readMilliC(f.path()));
        }
    }
    if (best > 0)
        return best;
    for (const auto& zone : fs::directory_iterator("/sys/class/thermal", ec))
        if (zone.path().filename().string().rfind("thermal_zone", 0) == 0)
            best = std::max(best, readMilliC(zone.path() / "temp"));
    return best > 0 && best < 150 ? best : -1;
}

#endif

} // namespace

// ---------------------------------------------------------------- SystemMonitor

struct SystemMonitor::Impl {
    Nvml nvml;
#if defined(_WIN32)
    ThermalZones thermal;
#endif
    CpuTimes previous;
    bool havePrevious = false;
    std::string cpuModel = simclient::cpuModel();
    std::string os = osName();
};

SystemMonitor::SystemMonitor() : impl_(std::make_unique<Impl>()) {
    impl_->havePrevious = cpuTimes(impl_->previous);
}

SystemMonitor::~SystemMonitor() = default;

Metrics SystemMonitor::sample() {
    Metrics m;
    CpuTimes now;
    if (cpuTimes(now)) {
        if (impl_->havePrevious && now.total > impl_->previous.total) {
            const double busy = double(now.busy - impl_->previous.busy);
            const double total = double(now.total - impl_->previous.total);
            m.cpuPercent = std::clamp(100.0 * busy / total, 0.0, 100.0);
        }
        impl_->previous = now;
        impl_->havePrevious = true;
    }
#if defined(_WIN32)
    m.cpuTempC = impl_->thermal.hottestC();
#elif !defined(__APPLE__)
    m.cpuTempC = cpuTempC();
#endif
    memory(m);

    std::error_code ec;
    const auto root = fs::current_path(ec).root_path();
    if (!ec) {
        if (const auto space = fs::space(root, ec); !ec) {
            m.diskPath = root.string();
            m.diskTotalGb = double(space.capacity) / 1e9;
            m.diskFreeGb = double(space.available) / 1e9;
        }
    }
    m.uptimeS = uptimeS();
    m.os = impl_->os;
    m.cpuModel = impl_->cpuModel;
    m.cores = std::thread::hardware_concurrency();
    m.gpus = impl_->nvml.sample();
    return m;
}

} // namespace simclient
