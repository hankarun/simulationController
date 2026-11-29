#pragma once

#include "simcore/protocol.h"

#include <memory>

namespace simclient {

// Samples PC load and temperatures for the orchestrator's PC page.
//   CPU load      Windows GetSystemTimes · Linux /proc/stat · macOS host_statistics
//   CPU temp      Windows PDH "Thermal Zone Information" · Linux hwmon / thermal zones · macOS: n/a
//   memory        GlobalMemoryStatusEx · /proc/meminfo · host_statistics64
//   NVIDIA GPUs   NVML (nvml.dll / libnvidia-ml.so.1), loaded at run time if the driver has it
// Readings that are not available stay negative (sent as null).
class SystemMonitor {
public:
    SystemMonitor();
    ~SystemMonitor();
    SystemMonitor(const SystemMonitor&) = delete;
    SystemMonitor& operator=(const SystemMonitor&) = delete;

    // CPU load is measured between two calls; the first call has none.
    simcore::protocol::Metrics sample();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace simclient
