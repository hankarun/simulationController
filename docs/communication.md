# Communication

Three channels connect the parts of the system:

| Channel | From → to | Transport | Used for |
|---|---|---|---|
| Discovery | agent → orchestrator | UDP broadcast, port 7099 | finding the orchestrator without configured addresses |
| Agent API | agent ↔ orchestrator | WebSocket, `ws://<orch>:7000/agent/control`, JSON text frames | identity, heartbeats, app commands and state, power |
| HTTP API | browser / trainer app → orchestrator | HTTP, port 8080 | the controller web app, REST calls, live events (SSE) |

## Discovery

If `[orchestrator] addresses` is empty in `agent.toml`, the agent broadcasts

```text
SIMCONTROL/1 DISCOVER
```

to UDP 7099 and waits up to `[discovery] timeout_ms` for replies. Every orchestrator with
`[discovery] enabled = true` answers with its name and ports (agent and web). The agent ignores
replies whose name differs from its `[discovery] name`, if that is set. This lets several systems
share one network. Without a reply it retries every `retry_s` seconds.

With static addresses (`addresses = ["10.0.0.5:7000", "10.0.0.6:7000"]`) discovery is skipped and
the addresses are tried in order: primary first, then backups.

## Connection lifecycle

```mermaid
sequenceDiagram
    participant A as simclient
    participant O as simorchestrator
    A->>O: UDP "SIMCONTROL/1 DISCOVER"
    O-->>A: name, agent port, web port
    A->>O: WebSocket connect /agent/control
    A->>O: register {hostname, machine?, instance_id, interfaces, running_apps}
    O-->>A: assign {system_id, machine_id | reason}
    loop every heartbeat_ms (1 s)
        A->>O: heartbeat {seq}
    end
    O->>A: start_app {...}
    A->>O: app_status STARTING → READY
    Note over A,O: connection lost
    A->>O: reconnect + register (same instance_id, running_apps)
```

### Identity: which PC is which machine

The system file lists the machines (`[machines] A1 = { mac = "…" }`). When an agent registers,
the orchestrator matches it in this order:

1. `machine` – an explicit name from `[identity] machine` in `agent.toml` (test benches, dev);
2. **MAC address** – any of the reported network interfaces;
3. **hostname** – `hostname = "…"` in the machine entry.

The answer is an `assign` message: `machine_id` is set on a match. If there is no match, it is
empty and `reason` says why, for example *"no machine in SYS-101 matches MACs …"*. An unmatched
agent stays connected and appears under *Unassigned agents* in the controller. After you fix the
system file, *Reload* matches it again without reconnecting.

### Reconnects and duplicates

Every agent process picks a random `instance_id` at start.

* **Same instance_id** as the current owner of the machine → a reconnect. The new connection
  takes over and the old one is closed.
* **Different instance_id** while the owner is still connected → a second agent claims the same
  machine, for example because two copies are running or two PCs have a cloned identity. The
  newcomer is *parked*: it stays connected but unassigned, with the reason *"machine X is already
  connected from …"*. When the owner disconnects, the parked agent is promoted automatically.

This prevents two agents from taking a machine away from each other in a loop.

### Liveness

The agent sends `heartbeat` every `[agent] heartbeat_ms` (1 s). The orchestrator considers an
agent gone after `[agents] timeout_ms` (5 s) without any message, or immediately when the socket
closes. A session using that machine is told the machine went offline (see
[Sessions](sessions.md#machine-goes-offline)).

The agent reconnects on its own after the connection drops. Its apps **keep running** during the
outage. The `running_apps` list in the new `register` tells the orchestrator what is still alive.

## Messages

Each frame is one JSON object with a `"type"` field. Unknown fields are ignored, and unknown types
are logged and dropped, so either side can be upgraded first. The full field list is in
[Protocol reference](reference/protocol.md).

| Direction | type | Meaning |
|---|---|---|
| agent → orch | `register` | first message after connect |
| agent → orch | `heartbeat` | I am alive |
| agent → orch | `app_status` | an app changed state (STARTING, READY, CRASHED, …) |
| agent → orch | `metrics` | CPU / RAM / disk / GPU load and temperatures, every 2 s (PCs tab) |
| agent → orch | `command_result` | accepted / refused, for commands that need an answer (power) |
| orch → agent | `assign` | your machine identity |
| orch → agent | `start_app` | launch an app (path, args, env, readiness check) |
| orch → agent | `stop_app` | stop an app gracefully, kill after the timeout |
| orch → agent | `power` | shut down / restart this PC |

`start_app` and `stop_app` get no direct reply. The outcome arrives as `app_status` messages,
which also report crashes that happen later.

## HTTP API and live events

The controller page is plain HTML/JS served by the orchestrator. It uses the same public
[HTTP API](reference/http-api.md) that any other program can use. Your own trainer application
can start and stop sessions, power machines and show live state without touching the agent
protocol:

```bash
curl -X POST http://orch:8080/api/sessions -d '{"profile":"solo_a","station":"trainer_a"}'
curl -N http://orch:8080/api/events          # server-sent events, one full status per change
```

`/api/events` sends `data: <status JSON>` whenever anything changes and at least every 2 seconds.
Every event carries the complete state, the same as `GET /api/status`, so a client never has to
merge partial updates.

!!! warning "No authentication yet"
    The HTTP API and the agent API accept anyone who can reach the ports. Run the system on an
    isolated simulator network, or put a firewall in front of ports 7000 / 8080.
