# SimControl – Development Plan

**Distributed simulation orchestration system**
Agent · Orchestrator · Qt Controller · Web Interface · CLI

| | |
|---|---|
| Technology | C++20, Qt 6.8 LTS, Protocol Buffers (Qt Protobuf) over Qt WebSockets, CMake. gRPC optional (see 4.3) |
| Target OS | Windows 10/11 (Linux support optional for server/orchestrator) |
| Status | Draft v0.1 |

---

## Table of contents

1. [Goals and scope](#1-goals-and-scope)
2. [System overview](#2-system-overview)
3. [Components](#3-components)
4. [Technology stack](#4-technology-stack)
5. [Repository structure](#5-repository-structure)
6. [Communication design (gRPC)](#6-communication-design-grpc)
7. [Configuration design](#7-configuration-design)
8. [Core concepts and runtime behaviour](#8-core-concepts-and-runtime-behaviour)
9. [Web interface design](#9-web-interface-design)
10. [Development phases](#10-development-phases)
11. [Testing strategy](#11-testing-strategy)
12. [Deployment and installation](#12-deployment-and-installation)
13. [Security](#13-security)
14. [Risks and mitigations](#14-risks-and-mitigations)
15. [Open questions](#15-open-questions)
16. [Glossary](#16-glossary)

---

## 1. Goals and scope

### 1.1 Goals

- Start and stop all simulation applications across a distributed simulator (server, trainer stations, multi-PC driver units) from **one button**.
- Support **flexible session profiles**: independent training per station, joint scenarios where one trainer controls several driver units, observer mode.
- Prevent conflicts with **unit reservations** (two trainers can never control the same driver unit).
- Collect **live logs**, **log files** and **PC status/load** (CPU, RAM, GPU, disk, network, temperatures) from every machine.
- Support a **test bench** where many systems with **different configurations and software versions** are installed and tested in parallel.
- Provide a **Qt desktop controller** for trainers and a **web interface** for technicians and remote access.
- Leave the **existing simulation applications and their network traffic unchanged**.

### 1.2 Non-goals (v1)

- Replacing or proxying the simulation's own real-time traffic (SimHost ↔ Visuals).
- Remote desktop / screen streaming.
- Leader election / automatic orchestrator failover (a manual cold backup is used instead).
- Operating-system installation / imaging of PCs.

---

## 2. System overview

### 2.1 Physical layout (per system)

```
                    ┌────────────────────────┐
                    │     ORCHESTRATOR       │  one per site (or one bench orchestrator
                    │  + Web interface       │  for many systems)
                    └───────────┬────────────┘
          ┌─────────────────────┴─────────────────────┐
┌─────────┴──────────────┐              ┌─────────────┴──────────┐
│  STATION A             │              │  STATION B             │
│  Server A  (SimHost)   │              │  Server B  (SimHost)   │
│  Trainer A (Controller)│              │  Trainer B (Controller)│
│  Driver A: A1 A2 A3    │              │  Driver B: B1 B2 B3    │
│  Agent on every PC     │              │  Agent on every PC     │
└────────────────────────┘              └────────────────────────┘
```

### 2.2 Communication paths

| # | Path | Participants | Content | Owner |
|---|---|---|---|---|
| ① | Agent API | Agent ↔ Orchestrator | Registration, commands, app status, logs, metrics, files | SimControl |
| ② | Local process control | Agent ↔ simulation app (same PC) | Launch, stdout/stderr, exit code, graceful close | SimControl |
| ③ | Simulation traffic | SimHost ↔ Visuals / IO / Instructor | Real-time simulation data | Existing sim (untouched) |
| ④ | Controller API | Qt Controller / CLI ↔ Orchestrator | Sessions, status, subscriptions, files | SimControl |
| ⑤ | Web API | Browser ↔ Orchestrator | Same as ④ via REST + WebSocket | SimControl |

**Design rule:** if the orchestrator fails, paths ② and ③ keep running and the simulation is not interrupted. Agents reconnect and re-report state when the orchestrator returns.

---

## 3. Components

### 3.1 Agent (`simagent.exe`)

Identical binary on every PC. Headless.

Responsibilities:
- Connect to the orchestrator (outbound), register with machine identity (MAC addresses, hostname, hardware info, installed software versions, network interfaces).
- Start applications with given path/arguments/working directory/environment.
- Supervise processes: running / exited / crashed, exit code, PID.
- Stop applications gracefully (`WM_CLOSE` → `CTRL_BREAK` → terminate after timeout); kill whole process tree via **Windows Job Objects**.
- Kill stale instances of an app before start.
- Readiness checks: TCP port open, log line match, window appeared, process alive for N seconds.
- Capture stdout/stderr; tail configured log files.
- Sample system metrics (CPU, RAM, GPU, disk, network, uptime, per-process stats).
- Serve whitelisted file listing and chunked file download.
- Install software packages (phase 7): download, verify SHA-256, extract to versioned folder.
- Execute power commands: shutdown, reboot.
- Buffer logs locally while disconnected and flush on reconnect.
- Optional local IPC endpoint (`localhost` / named pipe) for simulation apps to report ready/progress/FPS (phase 8+).

### 3.2 Orchestrator (`simorchestrator.exe`)

Headless service with embedded web server.

Responsibilities:
- Load and merge layered configuration; validate against schema.
- Maintain agent registry (online/offline, heartbeat, identity → machine mapping).
- Maintain unit reservations and sessions.
- Expand session profiles + templates into a concrete **start plan**; execute in dependency order; stop in reverse order.
- Aggregate and store logs per date/system/session/machine/app.
- Hold latest metrics per machine; evaluate alert rules.
- Relay file requests between controllers and agents.
- Wake-on-LAN for system power-on.
- Serve Controller API (gRPC) and Web API (REST + WebSocket) + static web UI.
- Test bench: multi-system management, MAC assignment, software deployment, acceptance test runner and reports.
- Persist state (sessions, reservations) to disk so restart does not lose track of running sessions.

### 3.3 Qt Controller (`simcontroller.exe`)

Desktop application on trainer PCs. Started at user login.

Responsibilities:
- Identify its station (via local agent or local config).
- Show system overview: units, PCs, apps, states, load.
- Start/stop sessions by profile; show progress per step.
- Show alerts and filtered live logs.
- PC detail view with metrics graphs.
- File browser / download for whitelisted folders.
- Kiosk/fullscreen mode option.

### 3.4 Web interface

Single-page application served by the orchestrator. Same functions as the Qt controller plus technician functions (bench management, PC assignment, deployments, test reports). See [section 9](#9-web-interface-design).

### 3.5 CLI (`simctl.exe`)

Command-line client for developers, technicians and automation (CI on the test bench).

```
simctl status [SYSTEM]
simctl config show SYSTEM
simctl config validate [PATH]
simctl plan SYSTEM --profile PROFILE [--as STATION]
simctl start SYSTEM --profile PROFILE [--as STATION]
simctl stop SYSTEM SESSION_ID
simctl logs SYSTEM [--machine M] [--app A] [--level error] [--follow]
simctl metrics SYSTEM [--machine M]
simctl files list SYSTEM MACHINE DIR
simctl files get SYSTEM MACHINE PATH [-o OUT]
simctl wake SYSTEM
simctl shutdown SYSTEM
simctl deploy SYSTEM --release VERSION
simctl test SYSTEM... --test NAME
```

### 3.6 Shared library (`libsimcore`)

Code shared by all components: generated Qt Protobuf code, the RPC layer (`simcore/rpc`), config model and merge logic, logging, utilities, version info.

---

## 4. Technology stack and libraries

**Requirement:** keep dependencies simple. Google's gRPC C++ library (`grpc++`) is **not mandatory**; prefer Qt-native libraries.

### 4.1 The RPC question: what exists without Google's grpc++

| Library | Client | Server | Bidi streaming | Notes |
|---|---|---|---|---|
| **Google grpc++** | ✓ | ✓ | ✓ | Reference implementation. Large build (abseil, re2, c-ares, openssl/boringssl), complex async API |
| **Qt GRPC** (Qt 6.5+, mature since 6.8) | ✓ | **✗** | ✓ | Qt signals/slots API, uses Qt Network's own HTTP/2. **Client-side only**: it cannot be used for the orchestrator server |
| **Qt Protobuf** | — | — | — | Qt-native protobuf message classes and serializers (binary + JSON). No Google protobuf *runtime* needed; `protoc` is needed only at **build time** to run the Qt generator plugin |
| grpcxx (C++20) | ✗ | ✓ | unclear | Small, young project (v0.x, no packages). Not suitable for production yet |
| Qt Remote Objects | ✓ | ✓ | ✓ (signals) | Simple Qt-to-Qt RPC, but not usable from a browser or non-Qt code |
| Cap'n Proto RPC | ✓ | ✓ | ✓ | Mature, no Google dependency, but a different IDL and a second ecosystem to learn |

**Conclusion:** there is no mature, simple, non-Google C++ **gRPC server**. That leaves two practical setups:

### 4.2 Option A (recommended): Protobuf messages over Qt WebSockets ("gRPC-style", all Qt)

- Keep the **same `.proto` files** (section 6). Services become message envelopes (`oneof`) instead of gRPC `rpc` methods.
- Transport: **Qt WebSockets** (`QWebSocketServer` / `QWebSocket`), with TLS via `wss://`.
- Serialization: **Qt Protobuf** binary for agents/controller/CLI; **Qt Protobuf JSON** for the browser.
- One transport for **everything**: agents, Qt controller, CLI and the web interface all use WebSockets. The web needs no separate gateway or proxy.
- WebSockets give full-duplex messaging, which covers bidirectional streaming. Separate connections per agent are used for control / logs / files (same rule as before: logs never block commands).
- Request/response correlation (`request_id`) and stream semantics are implemented in a small in-house layer (`simcore/rpc`, ≈ 1–2k lines).

| Pros | Cons |
|---|---|
| Only Qt + protoc (build-time) | No standard gRPC tooling (grpcurl, generated stubs in other languages) |
| Same code path for web and native clients | In-house RPC layer to write and test (~2–3 weeks) |
| Event-loop based, no thread juggling | |
| Easy to debug (JSON mode, browser devtools) | |

### 4.3 Option B: real gRPC, Google library only in the orchestrator

- Agent, Qt controller and CLI use **Qt GRPC** (client) + **Qt Protobuf**, so no Google runtime is needed there.
- Orchestrator uses **grpc++** (server), because no simple alternative exists. Wrap it once behind an internal interface (e.g. with **asio-grpc** or grpc++'s callback API).
- The web interface needs a separate REST/WebSocket gateway in the orchestrator (`QHttpServer` + `QWebSocketServer`), or gRPC-Web via an Envoy proxy.

| Pros | Cons |
|---|---|
| Standard gRPC wire protocol: any language/tool can connect later | Google grpc++ still needed (one component, but a heavy build) |
| Streaming/deadlines/status codes built in | Two transports (gRPC + web gateway) |
| | Mixing grpc++ threads with the Qt event loop in the orchestrator |

**Decision for this plan: Option A.** Option B stays possible later because the `.proto` contracts are shared. Phase 0 includes a 3-day spike to confirm Option A (throughput, TLS, reconnect). If the spike fails, switch to Option B before phase 1.

> Choose Option B instead if you **must** be gRPC-compatible with external systems (e.g. a customer's tool, or a non-C++ service connecting to the orchestrator).

### 4.4 Final library list (Option A)

| Area | Library | Used in | License | Notes |
|---|---|---|---|---|
| Language | C++20 | all | — | MSVC 2022 |
| Build | CMake ≥ 3.25 + presets | all | BSD | |
| Packages | vcpkg (manifest) or Conan | all | MIT | Only for non-Qt libs below |
| Framework | **Qt 6.8 LTS** (Core, Network) | all | LGPLv3 / commercial | Event loop, timers, processes, files |
| Messaging | **Qt WebSockets** | all | LGPLv3 / commercial | Agent/controller/web transport |
| Serialization | **Qt Protobuf** (+ `protoc` at build time) | all | LGPLv3 / commercial | Binary + JSON serializers |
| HTTP | **Qt HttpServer** (`QHttpServer`) | orchestrator | GPLv3 / commercial in some Qt versions; **verify for your Qt version** | Serves the SPA, REST, file download, release packages. Alternative if licensing is a problem: **cpp-httplib** (MIT, header-only) |
| GUI | **Qt Widgets** or **Qt Quick** | controller | LGPLv3 / commercial | |
| Charts | **Qt Graphs** (or Qt Charts) | controller | GPLv3 / commercial; **verify** | Alternative: **QCustomPlot** (GPL/commercial) or draw simple graphs with QPainter |
| Config | **toml++** | simcore | MIT | Header-only |
| Logging | **spdlog** (or Qt's `QLoggingCategory` + file handler) | all | MIT | Rotating files |
| CLI parsing | **QCommandLineParser** (Qt) or **CLI11** | simctl, agent | Qt / BSD | |
| Hashing | **QCryptographicHash** (SHA-256) | agent, orchestrator | Qt | File/package verification |
| Archives | **Qt's QZipReader** (private API) or **minizip-ng** / **libarchive** | agent | zlib / BSD | Package extraction |
| TLS | Qt Network + **OpenSSL 3** (or Schannel backend on Windows) | all | Apache 2.0 | `wss://`, `https://` |
| Windows metrics | **PDH**, `GlobalMemoryStatusEx`, `GetDiskFreeSpaceEx`, **IP Helper API** | agent | Windows SDK | |
| GPU metrics | **NVML** (`nvml.h`, ships with the NVIDIA driver; load dynamically) | agent | NVIDIA | Fallback: PDH "GPU Engine" counters |
| Process control | Win32 `CreateProcess`, **Job Objects**, `EnumWindows` + `WM_CLOSE` (or `QProcess` + Job Object) | agent | Windows SDK | `QProcess` alone can't kill process trees reliably |
| Wake-on-LAN | `QUdpSocket` (magic packet) | orchestrator | Qt | |
| Unit tests | **Qt Test** or **GoogleTest** | all | Qt / BSD | |
| Web UI | **TypeScript** + **Vue 3** (or React) + **Vite**; charts: **Apache ECharts** or **Chart.js** | web | MIT / Apache | Compiled to static files, served by orchestrator |
| Browser protobuf (optional) | none needed: browser uses JSON mode | web | — | |
| Installer | **WiX Toolset** or **Qt Installer Framework** | all | MS-RL / GPL tool (output unrestricted) | |
| CI | GitLab CI / GitHub Actions / Jenkins | — | — | Windows runners |

> **Licensing note:** Qt Core, Network, WebSockets, Protobuf and GRPC are available under LGPLv3 or commercial. Some add-on modules (historically Qt HttpServer, Qt Charts/Graphs) are GPLv3 or commercial only. If you use the open-source license for a closed product, check each module's license for your exact Qt version, or use the MIT alternatives listed. A commercial Qt license removes this concern.

### 4.5 Libraries per component

| Component | Libraries |
|---|---|
| **libsimcore** | Qt Core, Qt Protobuf, Qt WebSockets, toml++, spdlog |
| **Agent** | libsimcore, Qt Network, Win32 (PDH, Job Objects, IP Helper), NVML (dynamic), minizip-ng |
| **Orchestrator** | libsimcore, Qt Network, Qt HttpServer (or cpp-httplib), QUdpSocket |
| **Qt Controller** | libsimcore, Qt Widgets/Quick, Qt Graphs (or QCustomPlot) |
| **simctl** | libsimcore, QCommandLineParser |
| **Web UI** | Vue 3, Vite, ECharts (separate npm project) |

### 4.6 Threading model

Everything is **Qt event-loop based**, so most code runs single-threaded with signals/slots:

- **Agent:** `QCoreApplication` event loop; WebSocket clients, timers for heartbeat/metrics, process supervision via Job Object completion port on one worker thread forwarding events with queued signals; file tailers driven by timers.
- **Orchestrator:** `QCoreApplication`; all core state (registry, reservations, sessions) is owned by the main thread (the "state actor"), so no locks are needed. Heavy I/O (log writing, file streaming) runs on worker threads (`QThread` / `QThreadPool`).
- **Controller:** Qt GUI thread; WebSocket client lives on the GUI thread (it's asynchronous), so no worker threads are needed for networking.

---

## 5. Repository structure

```
simcontrol/
├── CMakeLists.txt
├── CMakePresets.json
├── vcpkg.json
├── proto/
│   ├── common.proto
│   ├── agent.proto
│   └── controller.proto
├── libs/
│   └── simcore/
│       ├── config/          # model, loader, layer merge, validation, variable expansion
│       ├── proto/           # generated code target (qt_add_protobuf)
│       ├── rpc/             # envelope, client, server, streams (Option A transport)
│       ├── logging/
│       └── util/
├── apps/
│   ├── agent/
│   │   ├── src/
│   │   │   ├── connection/  # orchestrator connection, reconnect, buffering
│   │   │   ├── process/     # launcher, supervisor, job objects, graceful stop
│   │   │   ├── readiness/
│   │   │   ├── logs/        # pipe capture, file tailer, rate limiter
│   │   │   ├── metrics/     # PDH, NVML, network, disks
│   │   │   ├── files/
│   │   │   └── deploy/
│   │   └── tests/
│   ├── orchestrator/
│   │   ├── src/
│   │   │   ├── api/         # AgentService, ControllerService
│   │   │   ├── web/         # REST + WebSocket gateway, static file serving
│   │   │   ├── registry/    # agents, machine identity
│   │   │   ├── sessions/    # profiles, reservations, planner, executor
│   │   │   ├── logs/        # store, subscriptions
│   │   │   ├── metrics/     # latest values, history ring buffer, alerts
│   │   │   ├── bench/       # multi-system, assignment, deploy, tests, reports
│   │   │   └── persistence/
│   │   └── tests/
│   ├── controller/          # Qt desktop app
│   └── simctl/              # CLI
├── web/                     # SPA source (npm project)
├── configs/                 # example + real configs (or separate repo)
│   ├── base/
│   ├── variants/
│   ├── customers/
│   └── systems/
├── tools/
│   ├── fake_sim_app/        # test app: prints logs, opens port, can crash on demand
│   └── load_generator/
├── installer/
└── docs/
```

> **Recommendation:** keep `configs/` and `releases/` in a **separate Git repository** so configuration changes don't require a software release.

---

## 6. Communication design

The messages are defined in `.proto` files. With **Option A** (chosen), they're sent as Protobuf over WebSockets using the envelope in 6.5; the `service` blocks below serve as the contract documentation and keep the door open for Option B (real gRPC) later.

### 6.1 Principles

- Agents **connect outbound** to the orchestrator; orchestrator never needs agent IPs.
- One long-lived **WebSocket connection per agent for control**; separate connections for **logs** and **file transfer** so heavy log traffic never delays commands.
- Endpoints (Option A): `wss://orch:7000/agent/control`, `/agent/logs`, `/agent/files`; `wss://orch:7001/controller`; `https://orch:8443/` + `wss://orch:8443/ws` for the web.
- Every message carries `system_id` and `machine_id` once assigned.
- All commands carry a `request_id`; agents reply with results referencing it.
- Protocol version in `Register`; orchestrator rejects incompatible major versions.

### 6.2 `common.proto` (draft)

```proto
syntax = "proto3";
package simcontrol;

import "google/protobuf/timestamp.proto";

enum AppState {
  APP_STATE_UNSPECIFIED = 0;
  PENDING   = 1;
  STARTING  = 2;
  READY     = 3;
  STOPPING  = 4;
  STOPPED   = 5;
  EXITED    = 6;   // exited by itself with code 0
  CRASHED   = 7;   // exited unexpectedly / non-zero
  FAILED    = 8;   // could not start / readiness timeout
}

enum LogLevel { LOG_LEVEL_UNSPECIFIED = 0; TRACE = 1; DEBUG = 2; INFO = 3; WARN = 4; ERROR = 5; FATAL = 6; }

message MachineRef { string system_id = 1; string machine_id = 2; }

message NetworkInterface {
  string name = 1;
  string mac  = 2;
  repeated string ipv4 = 3;
}

message AppStatus {
  string app_name   = 1;
  string session_id = 2;
  AppState state    = 3;
  uint32 pid        = 4;
  int32 exit_code   = 5;
  string message    = 6;
  google.protobuf.Timestamp since = 7;
}

message LogLine {
  MachineRef machine = 1;
  string app_name    = 2;
  string session_id  = 3;
  google.protobuf.Timestamp time = 4;
  LogLevel level     = 5;
  string source      = 6;   // "stdout", "stderr", "file:visual_3.log", "agent"
  string text        = 7;
}

message GpuMetrics  { string name = 1; float load = 2; float vram_used_gb = 3; float vram_total_gb = 4; float temp_c = 5; }
message DiskMetrics { string mount = 1; float used_gb = 2; float total_gb = 3; }
message ProcMetrics { string app_name = 1; uint32 pid = 2; float cpu = 3; float ram_mb = 4; }

message Metrics {
  MachineRef machine = 1;
  google.protobuf.Timestamp time = 2;
  float cpu_total = 3;
  repeated float cpu_cores = 4;
  float ram_used_gb = 5;
  float ram_total_gb = 6;
  repeated GpuMetrics gpus = 7;
  repeated DiskMetrics disks = 8;
  float net_rx_mbps = 9;
  float net_tx_mbps = 10;
  uint64 uptime_s = 11;
  repeated ProcMetrics processes = 12;
}
```

### 6.3 `agent.proto` (draft)

```proto
syntax = "proto3";
package simcontrol.agent;

import "common.proto";

service AgentService {
  // Control channel: agent opens it, both sides send messages.
  rpc Control(stream AgentToOrch) returns (stream OrchToAgent);
  // Logs: agent → orchestrator, high volume.
  rpc PushLogs(stream simcontrol.LogLine) returns (LogAck);
  // Files: orchestrator requests are delivered via Control; data uploaded here.
  rpc UploadFile(stream FileChunk) returns (FileAck);
}

// ---------- Agent → Orchestrator ----------
message AgentToOrch {
  oneof msg {
    Register       register    = 1;
    Heartbeat      heartbeat   = 2;
    simcontrol.AppStatus app_status = 3;
    simcontrol.Metrics   metrics    = 4;
    CommandResult  result      = 5;
    FileList       file_list   = 6;
    InventoryInfo  inventory   = 7;   // installed software versions
  }
}

message Register {
  string agent_version    = 1;
  uint32 protocol_major   = 2;
  string hostname         = 3;
  repeated simcontrol.NetworkInterface interfaces = 4;
  string hardware_summary = 5;        // CPU, RAM, GPU model
  repeated simcontrol.AppStatus running_apps = 6; // re-adopt after orchestrator restart
}

message Heartbeat { uint64 seq = 1; }

message CommandResult {
  string request_id = 1;
  bool ok = 2;
  string error = 3;
}

// ---------- Orchestrator → Agent ----------
message OrchToAgent {
  oneof msg {
    AssignIdentity assign      = 1;
    StartApp       start_app   = 2;
    StopApp        stop_app    = 3;
    SetMetricsRate metrics_rate= 4;
    ListFiles      list_files  = 5;
    GetFile        get_file    = 6;
    Deploy         deploy      = 7;
    Power          power       = 8;
  }
}

message AssignIdentity { string system_id = 1; string machine_id = 2; }

message ReadyCheck {
  oneof check {
    uint32 tcp_port  = 1;
    string log_regex = 2;
    string window_title_regex = 3;
    uint32 alive_for_s = 4;
  }
  uint32 timeout_s = 10;
}

message StartApp {
  string request_id = 1;
  string session_id = 2;
  string app_name   = 3;
  string path       = 4;
  repeated string args = 5;
  string working_dir   = 6;
  map<string,string> env = 7;
  ReadyCheck ready     = 8;
  bool capture_output  = 9;
  repeated string log_file_globs = 10;
  bool kill_stale      = 11;
}

message StopApp {
  string request_id = 1;
  string app_name   = 2;
  uint32 graceful_timeout_s = 3;
}

message SetMetricsRate { uint32 interval_ms = 1; }

message ListFiles { string request_id = 1; string dir = 2; }
message FileEntry { string name = 1; bool is_dir = 2; uint64 size = 3; int64 mtime = 4; }
message FileList  { string request_id = 1; repeated FileEntry entries = 2; string error = 3; }

message GetFile   { string request_id = 1; string path = 2; }
message FileChunk { string request_id = 1; uint64 offset = 2; bytes data = 3; bool last = 4; string sha256 = 5; }
message FileAck   { bool ok = 1; string error = 2; }

message Deploy {
  string request_id = 1;
  string release    = 2;
  repeated Package packages = 3;
}
message Package { string name = 1; string url = 2; string sha256 = 3; string install_to = 4; }

message InventoryInfo { repeated string installed_releases = 1; }

message Power { enum Action { SHUTDOWN = 0; REBOOT = 1; } Action action = 1; }

message LogAck { uint64 accepted = 1; uint64 dropped = 2; }
```

### 6.4 `controller.proto` (draft)

```proto
syntax = "proto3";
package simcontrol.controller;

import "common.proto";

service ControllerService {
  rpc Hello(HelloRequest) returns (HelloReply);
  rpc ListProfiles(SystemRef) returns (ProfileList);
  rpc Plan(StartSessionRequest) returns (SessionPlan);           // dry run
  rpc StartSession(StartSessionRequest) returns (stream SessionProgress);
  rpc StopSession(StopSessionRequest) returns (stream SessionProgress);
  rpc SubscribeStatus(SystemRef) returns (stream SystemStatus);
  rpc SubscribeLogs(LogFilter) returns (stream simcontrol.LogLine);
  rpc SubscribeAlerts(SystemRef) returns (stream Alert);
  rpc GetMetricsHistory(MetricsQuery) returns (MetricsHistory);
  rpc SetFocusMachine(simcontrol.MachineRef) returns (Empty);   // faster metrics while viewed
  rpc ListFiles(FileQuery) returns (FileListReply);
  rpc DownloadFile(FileQuery) returns (stream FileData);
  rpc Power(PowerRequest) returns (Empty);                       // wake / shutdown
}

message Empty {}
message SystemRef { string system_id = 1; }

message HelloRequest {
  string client_type = 1;      // "qt", "cli", "web"
  string station_hint = 2;     // optional, e.g. "trainer_a"
  string machine_mac  = 3;     // lets orchestrator resolve station automatically
  string auth_token   = 4;
}
message HelloReply {
  string system_id = 1;
  string station   = 2;
  repeated string roles = 3;   // "trainer", "technician", "admin"
}

message StartSessionRequest {
  string system_id = 1;
  string profile   = 2;
  string as_station = 3;
  map<string,string> vars = 4;  // e.g. scenario
  bool include_optional = 5;
}

message PlannedStep { uint32 index = 1; repeated PlannedApp apps = 2; }
message PlannedApp  { string machine = 1; string app = 2; string path = 3; repeated string args = 4; }
message SessionPlan { repeated string units = 1; repeated PlannedStep steps = 2; repeated string conflicts = 3; }

message SessionProgress {
  string session_id = 1;
  uint32 step = 2;
  uint32 total_steps = 3;
  repeated simcontrol.AppStatus apps = 4;
  bool done = 5;
  bool failed = 6;
  string message = 7;
}

message StopSessionRequest { string system_id = 1; string session_id = 2; bool force = 3; }

message MachineStatus {
  string machine_id = 1;
  bool online = 2;
  repeated simcontrol.AppStatus apps = 3;
  simcontrol.Metrics latest = 4;
}
message UnitStatus { string unit = 1; string state = 2; string session_id = 3; }
message SessionInfo { string id = 1; string profile = 2; string owner = 3; int64 started = 4; }

message SystemStatus {
  string system_id = 1;
  repeated MachineStatus machines = 2;
  repeated UnitStatus units = 3;
  repeated SessionInfo sessions = 4;
}

message Alert { string system_id = 1; string machine_id = 2; string level = 3; string message = 4; int64 time = 5; }

message LogFilter {
  string system_id = 1;
  repeated string machines = 2;
  repeated string apps = 3;
  simcontrol.LogLevel min_level = 4;
  string session_id = 5;
  uint32 backlog_lines = 6;   // send last N lines first
}

message MetricsQuery   { simcontrol.MachineRef machine = 1; int64 from = 2; int64 to = 3; }
message MetricsHistory { repeated simcontrol.Metrics samples = 1; }

message FileQuery     { simcontrol.MachineRef machine = 1; string path = 2; }
message FileListReply { repeated string names = 1; string error = 2; }
message FileData      { bytes data = 1; uint64 offset = 2; bool last = 3; string sha256 = 4; }

message PowerRequest { string system_id = 1; enum Action { WAKE = 0; SHUTDOWN = 1; REBOOT = 2; } Action action = 2; repeated string machines = 3; }
```

> These `.proto` files are drafts to be refined in phase 0/1. Keep field numbers stable once agents are deployed.

### 6.5 Wire format for Option A (Protobuf over WebSocket)

Each WebSocket binary frame carries one `Envelope`:

```proto
syntax = "proto3";
package simcontrol.wire;

message Envelope {
  uint32 protocol = 1;        // protocol major version
  string request_id = 2;      // set on requests; echoed on replies/stream items
  string method = 3;          // e.g. "controller.StartSession", "agent.Control"
  enum Kind { REQUEST = 0; REPLY = 1; STREAM_ITEM = 2; STREAM_END = 3; ERROR = 4; CANCEL = 5; }
  Kind kind = 4;
  bytes payload = 5;          // serialized request/response message
  uint32 error_code = 6;      // gRPC-like status codes (OK, NOT_FOUND, UNAVAILABLE...)
  string error_message = 7;
}
```

- **Unary call:** `REQUEST` → `REPLY` (or `ERROR`), matched by `request_id`, with a client-side timeout.
- **Server stream** (e.g. `SubscribeLogs`, `StartSession` progress): `REQUEST` → many `STREAM_ITEM` → `STREAM_END`. The client can send `CANCEL`.
- **Agent control:** after the `Register` handshake, both sides send `STREAM_ITEM` messages (`AgentToOrch` / `OrchToAgent`) freely.
- **Web clients** use the same envelope in **JSON** (text frames); the orchestrator detects the frame type.
- **Keepalive:** WebSocket ping/pong every 5 s plus application heartbeat.
- **Back-pressure:** the sender checks `QWebSocket::bytesToWrite()`; above a limit, log lines are dropped (and counted), while control messages are never dropped.

The `simcore/rpc` library wraps this into a small typed API, e.g.:

```cpp
// Client side
auto reply = client.call<StartSessionRequest, SessionPlan>("controller.Plan", req);
connect(reply, &RpcReply::finished, this, [=](const SessionPlan& plan) { ... });

// Server side
server.handle<StartSessionRequest, SessionPlan>("controller.Plan",
    [&](const StartSessionRequest& req, RpcContext& ctx) { return planner.plan(req); });
server.handleStream<LogFilter, LogLine>("controller.SubscribeLogs", ...);
```

---

## 7. Configuration design

### 7.1 Layering

```
base  →  variants/*  →  customers/*  →  systems/<SYSTEM>.toml   (later layers win)
```

Merge rules:
- Scalars: later value replaces earlier.
- Tables: merged key by key.
- App lists: matched by `name`; `add_apps` appends, `remove_apps` removes, an entry with same `name` overrides fields.
- `simctl config show SYSTEM` prints the fully merged result; `simctl config validate` checks schema, references (`depends_on`, units, machines), and dependency cycles.

### 7.2 Files

| File | Contents |
|---|---|
| `base/templates.toml` | App templates per unit type (server, driver, trainer) |
| `base/sessions.toml` | Session profiles (solo, joint, test profiles) |
| `base/alerts.toml` | Alert rules |
| `base/tests.toml` | Acceptance test definitions |
| `variants/*.toml` | Product variants (screen count, station count, vehicle type) |
| `customers/*.toml` | Customer-specific overrides |
| `systems/<ID>.toml` | One physical system: `extends`, software release, machines (MAC), network subnets |
| `agent.toml` (on each PC) | Orchestrator addresses (primary, backup), allowed file dirs, local options |

### 7.3 Machine identity

- Machines are identified by **MAC address** (not IP).
- IPs are taken from agent registration. For multi-NIC PCs, `network.sim_subnet` selects which address is used for `{server_ip}` etc.
- Optional `expect_ip` per machine to detect wiring/IP mistakes.

### 7.4 Example system file

```toml
system_id   = "SYS-101"
description = "Customer X – two stations, 3-screen drivers"
extends     = ["base", "variants/driver-3screen", "variants/station-x2", "customers/customer-x"]
software    = "2.4.0"

[network]
sim_subnet = "192.168.101.0/24"

[machines]
SERVER-A  = { mac = "00:1A:2B:3C:4D:01" }
SERVER-B  = { mac = "00:1A:2B:3C:4D:02" }
TRAINER-A = { mac = "00:1A:2B:3C:4D:03" }
TRAINER-B = { mac = "00:1A:2B:3C:4D:04" }
A1 = { mac = "00:1A:2B:3C:4D:11" }
A2 = { mac = "00:1A:2B:3C:4D:12" }
A3 = { mac = "00:1A:2B:3C:4D:13" }
B1 = { mac = "00:1A:2B:3C:4D:21" }
B2 = { mac = "00:1A:2B:3C:4D:22" }
B3 = { mac = "00:1A:2B:3C:4D:23" }
```

### 7.5 Template variables

| Variable | Resolved from |
|---|---|
| `{system_id}` | System file |
| `{session_id}` | Generated at session start |
| `{server_ip}` | Session's server machine, address in `sim_subnet` |
| `{install_dir}` | Release install path, e.g. `C:/Sim/2.4.0` |
| `{my_trainer}`, `{my_driver}`, `{my_server}` | Station that started the session (`[home]` table) |
| `{other_trainer}`, `{other_server}` … | Remaining stations |
| Profile `vars` | e.g. `vehicle_id`, `trainer_mode` |
| Request `vars` | e.g. `scenario` chosen in the UI |

---

## 8. Core concepts and runtime behaviour

### 8.1 Concepts

| Concept | Meaning |
|---|---|
| **System** | One complete simulator installation (e.g. SYS-101). Top-level namespace. |
| **Machine** | One PC, identified by MAC. |
| **Unit** | Group of machines used together (server, trainer, driver unit). Reserved as a whole. |
| **Template** | Apps a unit type runs, with variables. |
| **Profile** | Which units take part in a session, with which templates and variables. |
| **Session** | A running instance of a profile, owned by one station. |
| **Reservation** | Unit → session lock. All-or-nothing. |
| **Plan** | Fully expanded list of apps per machine, grouped into dependency steps. |

### 8.2 Start sequence

1. Controller sends `StartSession(profile, as_station)`.
2. Resolve station variables and profile.
3. Check all required units' machines are online (and have the right software release).
4. **Reserve all units atomically** or fail with a clear conflict message.
5. Expand templates → plan; topologically sort by `depends_on` into steps (detect cycles at config validation).
6. For each step: send `StartApp` to all apps in parallel; wait for all `READY` or timeout.
7. On failure: according to profile policy `on_start_failure = "stop_all" | "keep_running"` (default `stop_all`).
8. Report progress to all subscribers; persist session state.

### 8.3 Stop sequence

Reverse step order; `StopApp` with graceful timeout; force kill after timeout; release reservations; close session log folder.

### 8.4 Runtime supervision

- Heartbeat interval 1 s; machine offline after 5 s missing.
- App crash → `CRASHED` status, alert; optional `restart = "on_crash"` with max retries per app.
- Orchestrator restart → reload persisted sessions; agents re-register with `running_apps`; orchestrator re-adopts them.

### 8.5 Logs

- Agent rate limit per app (default 500 lines/s) with dropped-line notices.
- Agent local buffer (default 50 MB) while disconnected.
- Orchestrator storage: `logs/<date>/<system>/<session>/<machine>/<app>.log`, plus `logs/<date>/<system>/_nosession/` for agent logs.
- Retention policy configurable (e.g. 90 days).
- Level detection by configurable regex per app.

### 8.6 Metrics

- Default interval 5 s; 1 s for machines in focus.
- Orchestrator keeps ring buffer history (e.g. 24 h at 5 s resolution) in memory; optionally writes per-session CSV for reports.
- Alert rules evaluated on each sample; de-duplicated (alert raised once, cleared when condition clears).

---

## 9. Web interface design

### 9.1 Architecture

```
Qt Controller ──WebSocket (protobuf binary)──►┐
simctl        ──WebSocket (protobuf binary)──►┤
Browser (SPA) ──WebSocket (protobuf JSON)────►┤  Orchestrator RPC server (simcore/rpc)
              ──HTTP (static files, REST,    ►┤        │
                 downloads)                   │        ▼
                                              │  Internal C++ service layer
                                              │  (SessionService, StatusService, LogService, …)
                                              └───────────────────────────────────────────
```

- With Option A, the **browser speaks the same protocol** as the Qt controller (JSON instead of binary), so there is **no separate web gateway logic**: every controller method is automatically available to the web.
- HTTP (`QHttpServer` or cpp-httplib) is used only for static SPA files, file downloads, release packages for agents, and a few REST endpoints for scripting.
- All entry points call the same **internal service layer**, so logic is never duplicated.
- If Option B (gRPC) is chosen later, a gRPC `ControllerService` is added as another thin entry point on the same service layer.

### 9.2 REST endpoints (draft)

| Method | Path | Purpose |
|---|---|---|
| GET | `/api/systems` | List systems |
| GET | `/api/systems/{id}/status` | Snapshot status |
| GET | `/api/systems/{id}/profiles` | Profiles |
| POST | `/api/systems/{id}/plan` | Dry-run plan |
| POST | `/api/systems/{id}/sessions` | Start session |
| DELETE | `/api/systems/{id}/sessions/{sid}` | Stop session |
| GET | `/api/systems/{id}/machines/{m}/metrics?from&to` | Metrics history |
| GET | `/api/systems/{id}/machines/{m}/files?path=` | List files |
| GET | `/api/systems/{id}/machines/{m}/files/download?path=` | Download (streamed) |
| POST | `/api/systems/{id}/power` | Wake / shutdown |
| GET | `/api/bench/unassigned` | Unassigned agents |
| POST | `/api/bench/assign` | Assign MAC → system/machine |
| POST | `/api/systems/{id}/deploy` | Deploy release |
| POST | `/api/tests/run` | Run acceptance tests |
| GET | `/api/tests/reports/{id}` | Test report |

### 9.3 WebSocket

`/ws` uses the `Envelope` from section 6.5 in JSON form, e.g.:
```json
{ "requestId": "42", "method": "controller.SubscribeLogs", "kind": "REQUEST",
  "payload": { "systemId": "SYS-101", "minLevel": "WARN" } }

{ "requestId": "42", "kind": "STREAM_ITEM",
  "payload": { "machine": { "machineId": "A2" }, "appName": "visual_center", "level": "ERROR", "text": "..." } }
```
A small TypeScript client (`web/src/rpc.ts`, ≈ 200 lines) mirrors `simcore/rpc`. TypeScript types can be generated from the `.proto` files (e.g. with `ts-proto`) so the web and C++ always agree on message shapes.

### 9.4 Pages

1. **Systems overview** (bench): all systems, online PCs, running sessions, alerts.
2. **System dashboard**: units, PCs, app states, load table, start/stop with profile selector.
3. **Session view**: step progress, per-app status, session logs.
4. **Machine detail**: metrics graphs, app list, log stream, file browser.
5. **Logs**: multi-machine filtered log view, search, download.
6. **Bench**: unassigned PCs, assignment, deployments, test runs, reports.
7. **Config**: read-only merged config viewer and plan preview.

---

## 10. Development phases

Estimates assume **2–3 C++ developers** plus **1 part-time web developer** from phase 6. Durations are calendar weeks and overlap where noted.

### Phase 0 – Foundations (2 weeks)

| Task | Output |
|---|---|
| Repository, CMake presets, vcpkg manifest, Qt 6.8 LTS kit | Builds on Windows CI |
| Coding standards, clang-format, clang-tidy | Config files |
| First draft of `.proto` files, `qt_add_protobuf` codegen in CMake | `simcore_proto` target |
| **Transport spike (3 days):** Protobuf over Qt WebSockets with TLS, reconnect, 50k msg/s log flood vs. control latency | ADR: confirm Option A or switch to B |
| Check Qt module licenses for the Qt version/license you use (HttpServer, Graphs) | ADR |
| `simcore/rpc`: envelope, unary calls, server streams, cancel, timeouts, heartbeat | Library + tests |
| `fake_sim_app` test tool (prints logs, opens TCP port, crash/hang on command, writes log file) | Tool binary |
| Architecture Decision Records folder | `docs/adr/` |

**Exit criteria:** CI builds all empty apps + generated code; fake app usable; transport decision recorded; `simcore/rpc` passes unit tests (call, stream, cancel, timeout, reconnect).

> Phase 0 grows to **3 weeks** with the in-house RPC layer. This is offset by simpler threading and no separate web gateway in phase 6.

### Phase 1 – Agent core (3 weeks)

| Task | Output |
|---|---|
| WebSocket control connection (via `simcore/rpc`), reconnect with backoff, multiple orchestrator addresses | |
| Register (hostname, NICs/MACs, hardware summary), heartbeat | |
| Process launcher (`CreateProcess`, working dir, env, args quoting) | |
| Job Objects for process tree kill | |
| Graceful stop (`WM_CLOSE` via `EnumWindows` → timeout → terminate) | |
| Stale instance kill | |
| Readiness checks: TCP port, log regex, alive-for | |
| stdout/stderr capture (basic, to orchestrator Control stream for now) | |
| Minimal test orchestrator (in tests) | |

**Exit criteria:** agent starts/stops `fake_sim_app` on command, reports correct states for normal exit, crash, kill, and readiness timeout. Unit + integration tests pass.

### Phase 2 – Orchestrator core (4 weeks, starts in week 2 of phase 1)

| Task | Output |
|---|---|
| Config model, TOML loading, layer merge, variable expansion | `simcore/config` |
| Config validation (schema, references, cycles) | |
| Agent registry, MAC → machine mapping, online/offline | |
| Units, reservations (atomic) | |
| Profile resolution + planner (topological steps) | |
| Session executor (start steps, readiness wait, failure policy, reverse stop) | |
| State actor / threading model | |
| Session persistence and re-adoption after restart | |
| `ControllerService` minimal: Hello, ListProfiles, Plan, Start, Stop, SubscribeStatus | |

**Exit criteria:** with 5+ agents on one or more PCs (multiple agents per PC allowed in test mode with fake MACs), solo and joint profiles start in correct order; conflicts are rejected; orchestrator restart re-adopts running apps.

### Phase 3 – CLI `simctl` (1 week, parallel with end of phase 2)

`status`, `config show/validate`, `plan`, `start`, `stop`, `logs --follow` (after phase 4).

**Exit criteria:** full start/stop of a real test system from CLI. **Milestone M1: first end-to-end demo on real hardware.**

### Phase 4 – Logs and metrics (3 weeks)

| Task | Output |
|---|---|
| Separate logs connection (`/agent/logs`), rate limiter, back-pressure, local disconnect buffer | |
| Log file tailer (globs, rotation handling) | |
| Level detection by regex | |
| Orchestrator log store, folder layout, retention | |
| `SubscribeLogs` with filters and backlog | |
| Metrics: PDH CPU, memory, disks, network, uptime, per-process | |
| NVML GPU metrics with graceful fallback | |
| Metrics rate control, focus mode | |
| Metrics history ring buffer, `GetMetricsHistory` | |
| Alert rules engine + `SubscribeAlerts` | |
| File listing + chunked download with whitelist and SHA-256 | |

**Exit criteria:** logs from all apps visible live and stored per session; a log flood (fake app, 50k lines/s) does not delay stop commands; metrics within ±5 % of Task Manager; GPU temp alert fires and clears.

### Phase 5 – Qt Controller (4 weeks, starts in parallel with phase 4)

| Task | Output |
|---|---|
| App shell, connection handling, auto-reconnect, station identification | |
| System overview: units, machines, apps (model/view) | |
| Profile selector, plan preview dialog, start/stop with progress | |
| Alerts panel | |
| Log viewer (filtering, pause, search, colour by level, virtualised list for large volumes) | |
| Machine detail with metrics graphs (Qt Charts/Graphs) | |
| File browser and download | |
| Kiosk/fullscreen mode, startup at login | |
| Translations (if needed, e.g. Turkish / English) via Qt Linguist | |

**Exit criteria:** a trainer can run a full session without CLI. Usability review with a real instructor. **Milestone M2: pilot-ready for a single site.**

### Phase 6 – Web interface (3 weeks)

| Task | Output |
|---|---|
| JSON mode for `simcore/rpc` (Qt Protobuf JSON serializer) on the web port | |
| HTTP server (`QHttpServer` or cpp-httplib): static files, downloads, scripting REST endpoints | |
| TypeScript RPC client + generated types from `.proto` (`ts-proto`) | |
| Static file serving of SPA; build integration (npm build → copied into orchestrator package) | |
| SPA pages 1–5 and 7 (section 9.4) | |
| Download streaming for large files | |

**Exit criteria:** everything in the Qt controller is also possible from a browser on another PC/tablet; status updates arrive within 1 s.

### Phase 7 – Test bench features (4 weeks)

| Task | Output |
|---|---|
| Multi-system orchestrator (namespace everything by `system_id`) | |
| Unassigned agent list and assignment (writes MAC into system file / overlay) | |
| `expect_ip` and subnet checks; network warnings | |
| Release manifests, package hosting by orchestrator (HTTP), agent deploy (download, verify, extract to versioned dir), inventory reporting | |
| Pre-start software version check per session | |
| Wake-on-LAN and shutdown/reboot of whole system | |
| Acceptance test runner (`tests.toml` steps), reports (HTML/PDF + logs + metrics CSV) | |
| Bench pages in web UI (page 6) | |

**Exit criteria:** 3 systems with different variants and releases run in parallel on the bench, isolated; `simctl test` produces a report per system. **Milestone M3: bench in production use.**

### Phase 8 – Hardening and release (3 weeks)

| Task | Output |
|---|---|
| TLS (`wss://`, `https://`) everywhere; certificate generation tool | |
| Authentication: tokens for agents, users/roles for controllers and web | |
| Authorization rules (owner-only stop, technician actions) | |
| Agent auto-start at logon (Task Scheduler) + auto-logon setup guide | |
| Installers for agent, orchestrator, controller | |
| Agent self-update (optional) | |
| Optional local IPC for sim apps (ready/progress/FPS) + small C++ client library | |
| Soak test: 72 h run with periodic start/stop | |
| Documentation: admin guide, config reference, trainer quick guide | |

**Exit criteria:** security review passed; 72 h soak with no leaks/crashes; installers tested on clean Windows. **Milestone M4: v1.0 release.**

### 10.1 Timeline overview

```
Week:        1  2  3  4  5  6  7  8  9 10 11 12 13 14 15 16 17 18 19 20 21 22 23 24
Phase 0     ██ ██ ██
Phase 1              ██ ██ ██
Phase 2                 ██ ██ ██ ██
Phase 3                          ██ ██                    M1 (wk 10)
Phase 4                             ██ ██ ██
Phase 5                                ██ ██ ██ ██        M2 (wk 14)
Phase 6                                            ██ ██          (2 wks: no separate gateway)
Phase 7                                                  ██ ██ ██ ██     M3 (wk 20)
Phase 8                                                              ██ ██ ██  M4 (wk 23)
```

Total: **~23 weeks** (≈ 5–6 months) with the assumed team. A minimal usable version (M1 + basic Qt controller) is achievable in ~3 months.

### 10.2 Milestones

| Milestone | Week | Content |
|---|---|---|
| **M1** | 10 | End-to-end start/stop on real hardware via CLI |
| **M2** | 14 | Qt controller, logs, metrics – pilot at one site |
| **M3** | 20 | Web interface + test bench with multiple systems |
| **M4** | 23 | Hardened v1.0 with installers and documentation |

---

## 11. Testing strategy

| Level | What | Tools |
|---|---|---|
| Unit | Config merge, variable expansion, planner, reservations, alert rules, rate limiter | GoogleTest |
| RPC layer | Envelope encode/decode, calls, streams, cancel, timeouts, reconnect, back-pressure | Qt Test with local `QWebSocketServer` |
| Component | Agent process control with `fake_sim_app`; orchestrator with fake agents | Qt Test / GoogleTest + in-process WebSocket server |
| Integration | Orchestrator + N agents (multiple per PC with fake identities) | CI Windows runner |
| GUI | Controller models and key flows | Qt Test |
| Web | API contract tests, basic UI e2e | Playwright / Cypress (optional) |
| System | Real bench hardware, real sim apps | Manual + `simctl test` |
| Fault injection | Kill orchestrator mid-session, unplug network, crash apps, log floods, disk full | Scripts |
| Soak | 72 h repeated sessions | Scripted via `simctl` |

**Key test scenarios:**
1. Solo session start/stop on both stations simultaneously.
2. Joint session; second trainer's start is rejected with clear message.
3. App crash during session → alert, optional restart.
4. Readiness timeout → stop_all policy works.
5. Orchestrator restart mid-session → simulation unaffected, state re-adopted.
6. Agent PC reboot mid-session → offline alert, rejoin after boot.
7. Log flood does not delay stop.
8. File download of 1 GB file with checksum verification.
9. Two bench systems on separate subnets do not interfere.
10. Deploy new release, switch back to previous release.

---

## 12. Deployment and installation

### 12.1 Agent on Windows – important

- **Do not run the agent as a Windows Service.** Services run in Session 0 and cannot show windows; visual apps would run invisibly.
- Run the agent **in the interactive user session**:
  - Configure Windows **auto-logon** for the simulator user.
  - Start agent via **Task Scheduler** "At log on", highest privileges, restart on failure.
- Optional: a small watchdog service that only ensures the user session agent is running (advanced, later).

### 12.2 Orchestrator

- Can run as a Windows Service (it shows no windows) or on Linux as systemd service.
- Recommended: dedicated always-on PC/VM; cold backup copy installed on a station server.
- Data folders: `config/`, `logs/`, `state/`, `releases/`, `reports/`.

### 12.3 Controller

- Installed on trainer PCs; starts at logon; optional kiosk mode.

### 12.4 Network

- Orchestrator ports: `7000` Agent API (WebSocket), `7001` Controller API (WebSocket), `8443` Web (HTTPS + WebSocket).
- Firewall rules created by installers.
- Bench: each system on its own subnet/VLAN; orchestrator reachable from all.

---

## 13. Security

| Topic | v1 approach |
|---|---|
| Transport | TLS for all WebSocket and HTTP connections (`wss://`, `https://`), self-signed CA generated per site |
| Agent authentication | Per-site enrolment token; agent receives client certificate or long-lived token on first registration |
| User authentication | Local user list on orchestrator (hashed passwords); trainer PCs may auto-authenticate by machine identity |
| Roles | `trainer`, `technician`, `admin` |
| File access | Agent-side whitelist of directories; path traversal checks |
| Commands | Agent only executes apps from configured install dirs (no arbitrary command execution) |
| Audit | Orchestrator logs who started/stopped what and when |

---

## 14. Risks and mitigations

| Risk | Impact | Mitigation |
|---|---|---|
| Session 0 / invisible windows | Visuals don't appear | Agent in user session (12.1); verified in phase 1 |
| Simulation apps cannot run with parameters needed (vehicle, host, port) | Profiles can't be expressed | Check early (open questions); add small changes to sim apps if needed |
| SimHost cannot run two instances on one PC | Limits profiles | Current design uses one server per station – OK |
| Multicast/broadcast cross-talk on bench | Confusing bugs | Separate subnets/VLANs per system |
| In-house RPC layer bugs (Option A) | Unreliable comms | Keep it small; heavy unit tests in phase 0; spike first |
| Later need for standard gRPC interop | Rework | Shared `.proto` contracts + service layer; add gRPC entry point (Option B) without changing logic |
| Qt module licensing (HttpServer, Graphs) | Legal | Check in phase 0; MIT alternatives (cpp-httplib, QPainter graphs) or commercial Qt |
| Log floods | Commands delayed | Separate streams + rate limiting (phase 4) |
| Orchestrator single point of failure | Can't start sessions | Sim keeps running; cold backup; agents with multiple addresses |
| Scope creep (bench features) | Late v1 | M2 delivers trainer value before bench features |

---

## 15. Open questions

1. Do the simulation apps write to **stdout**, **log files**, or both? Log file naming and rotation?
2. Do all apps accept host/port/vehicle/channel as **command-line arguments**, or do they read their own config files (requiring the agent to write config files before start)?
3. **GPU vendor** on visual PCs (NVIDIA → NVML available)?
4. Are the PCs on **one network or separate management/simulation networks**?
5. Should a crashed app be **restarted automatically** during a training session, or only reported?
6. In joint mode, does **Server B** have any role (recording, second physics, AI traffic)?
7. Required **languages** for the controller UI?
8. Are there **customer IT/security requirements** (domain join, certificates, no web server allowed, etc.)?
9. Should the bench orchestrator also **deploy software**, or only configs and testing? (Affects phase 7 scope.)
10. Expected maximum **number of systems on the bench** at once, and PCs per system?

---

## 16. Glossary

| Term | Meaning |
|---|---|
| Agent | Background program on every PC that starts/stops apps and reports status |
| Orchestrator | Central program that coordinates all agents |
| Controller | Qt desktop GUI for trainers |
| Web interface | Browser UI served by the orchestrator |
| simctl | Command-line client |
| System | One complete simulator installation |
| Station | Trainer + its home server + its home driver unit |
| Unit | Group of machines reserved together |
| Profile | Definition of which units and apps form a session |
| Session | A running instance of a profile |
| Plan | Expanded, ordered list of apps to start |
| SimHost | Simulation host application on the server |
| Bench | Test environment where multiple systems are installed and tested |
