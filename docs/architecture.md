# Architecture

## Components

```mermaid
flowchart TB
    subgraph orch["simorchestrator"]
        direction TB
        WS["Agent API<br/>IXWebSocket server<br/>:7000 /agent/control"]
        REG["Agent registry<br/>connection ↔ machine"]
        SM["SessionManager<br/>reservations"]
        SR1["SessionRunner<br/>session 1"]
        SR2["SessionRunner<br/>session 2"]
        HTTP["HTTP server (cpp-httplib) :8080<br/>web app · REST · SSE"]
        DISC["Discovery responder<br/>UDP 7099"]
        CFG["Config<br/>systems/&lt;id&gt;.toml + layers"]
        WS --> REG
        REG <--> SM
        SM --> SR1 & SR2
        HTTP --> SM
        HTTP --> REG
        CFG --> SM
    end
    subgraph pc["each PC: simclient"]
        CS["ClientService<br/>discovery · connection · heartbeat"]
        PM["ProcessManager<br/>launch · readiness · stop/kill"]
        PW["Power<br/>shutdown / restart"]
        SP["Status page<br/>127.0.0.1:7098"]
        CS --> PM
        CS --> PW
    end
    CS <== "WebSocket (JSON)" ==> WS
    CS -. "UDP discover" .-> DISC
```

### simorchestrator

| Part | File | Responsibility |
|---|---|---|
| `OrchestratorService` | `apps/orchestrator/core/orchestrator_service.*` | Owns the servers; agent registry (which connection is which machine); power control; status JSON |
| `SessionManager` | `session_manager.*` | Several sessions at once; reserves machines per session; routes agent reports to the right session |
| `SessionRunner` | `session_runner.*` | One session: start steps in order, wait for READY, failure policy, stop in reverse |
| `buildPlan` | `session_plan.*` | Profile → concrete `start_app` commands (variables expanded), grouped in steps |
| Web app | `apps/orchestrator/web/*` | HTML/JS/CSS + Bootstrap, embedded into the binary at build time |
| `simcore` | `libs/simcore` | Shared: config parsing, protocol, discovery, logging, SHA-256, release manifests |

### simclient

| Part | File | Responsibility |
|---|---|---|
| `ClientService` | `apps/client/core/client_service.*` | Finds the orchestrator, keeps the connection, sends register / heartbeat, executes commands |
| `ProcessManager` | `process_manager.*` | App state machine, readiness checks, graceful stop and kill |
| `process` | `process_posix.cpp`, `process_win.cpp` | OS layer: fork/exec + process groups; CreateProcess + Job Objects |
| `power` | `power.*` | OS shutdown / restart command |
| `StatusPage` | `status_page.*` | Local page for the person at the PC |
| tray | `libs/simtray` | Tray icon (the only Qt code) |

## Threads

Nothing blocks the network threads for long; all shared state is behind a mutex per object.

| Thread | Where | Does |
|---|---|---|
| WebSocket connection threads | IXWebSocket (one per agent) | Decode messages, update the registry, forward app status |
| HTTP worker pool | cpp-httplib | REST calls; each open live-event stream holds one worker |
| Session worker | one per `SessionRunner` | Runs the start / stop sequence of that session |
| Monitor | `OrchestratorService::monitor` | Drops agents that sent nothing for `[agents] timeout_ms` |
| Discovery | `Responder` | Answers UDP queries |
| Client main loop | `ClientService::run` | Discover → connect → heartbeat loop → reconnect |
| Process supervisor | `ProcessManager::run` | Every 100 ms: exits, readiness, stop deadlines |

!!! note "Lock order"
    `OrchestratorService` never holds its own mutex while calling into `SessionManager` /
    `SessionRunner`; the runners call back into the service (send to a machine, is it online)
    without holding their locks. That rule keeps the two directions from deadlocking.

## Design choices

**Agents connect out.** PCs open no listening port for control; the orchestrator never needs to
know their IPs in advance. Discovery makes `agent.toml` identical on every PC.

**Machines are identified by MAC** (or hostname, or an explicit name on test benches), not by IP,
so a PC keeps its role when DHCP changes its address.

**Commands are answered by state.** `start_app` / `stop_app` have no reply message; the agent
reports every state change (`app_status`), so the orchestrator always learns the outcome – even of
a command it sent before a reconnect.

**The session logic has no network code.** `SessionRunner` only sees "send to machine X" and
"is X online", which makes it testable with fake agents (`tests/orchestrator`).

**One self-contained binary.** The web app and Bootstrap are compiled into `simorchestrator`, so
it works on simulator networks without internet and needs no web server.
