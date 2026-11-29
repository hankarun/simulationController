# SimControl

SimControl starts, watches and stops the software of a distributed simulator – servers,
trainer stations and multi-PC driver units – from one place, and controls the PCs themselves
(wake, restart, shut down).

```mermaid
flowchart LR
    subgraph PCs["Simulator PCs"]
        A1["simclient<br/>SERVER-A"]
        A2["simclient<br/>A1 / A2 / A3"]
        A3["simclient<br/>TRAINER-A"]
    end
    O["simorchestrator<br/>(central service)"]
    W["Controller web app<br/>(browser)"]
    T["Your trainer app"]
    A1 & A2 & A3 -- "WebSocket<br/>register · status · start/stop" --> O
    W -- "HTTP + live events" --> O
    T -- "HTTP API" --> O
```

| Component | What it is | Runs on |
|---|---|---|
| **simclient** (agent) | Starts and supervises the simulation apps on its PC, reports their state, executes power commands. Tray icon + local status page. | Every simulator PC |
| **simorchestrator** | Knows the system (machines, profiles), runs sessions, keeps track of every agent, serves the controller web app and the HTTP API. | One central PC / VM |
| **Controller web app** | Profile selection, Start / Stop per station, live app status, machine power. Embedded in the orchestrator. | Any browser |
| **simrelease** | Builds product releases (file list + SHA-256) for distribution to the PCs. | Build machine |

## What happens when a trainer presses *Start*

1. The orchestrator expands the chosen **profile** into a **plan**: which app runs on which machine,
   with which arguments, grouped into **steps** by `depends_on`.
2. It **reserves** every machine of the plan. A second trainer can start another session at the same
   time as long as it uses other machines.
3. Step by step it sends `start_app` to the agents and waits until every app of the step is
   **READY** (alive for N seconds, or a TCP port open).
4. The page shows every state change live. *Stop* runs the steps in reverse.

## Where to go next

- **Try it locally:** [Getting started](getting-started.md)
- **Understand the pieces:** [Architecture](architecture.md) → [Communication](communication.md) → [Sessions](sessions.md)
- **Write config:** [Configuration files](reference/configuration.md)
- **Connect your own trainer app:** [HTTP API](reference/http-api.md)

!!! info "Status"
    Implemented: discovery, agent protocol, process control, sessions (parallel, with machine
    reservations), power control, controller web app, release manifests and the `simrelease` tool.
    Not yet: syncing releases to the PCs, log streaming, metrics, authentication, TLS.
    The full roadmap is in `SimControl_Development_Plan.md`.
