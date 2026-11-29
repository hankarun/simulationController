# Agent protocol

WebSocket `ws://<orchestrator>:<[ports] agent>/agent/control`. Every text frame is one JSON
object with `"type"`. Missing fields take their defaults, and unknown fields and types are ignored.
Defined in `libs/simcore/include/simcore/protocol.h` (protocol version **1**).

## Agent → orchestrator

### register

First message after every connect.

```json
{"type": "register", "protocol": 1, "agent_version": "0.1.0",
 "hostname": "SIM-A1", "machine": "", "instance_id": "8f3c2a…",
 "interfaces": [{"name": "eth0", "mac": "00:1a:2b:3c:4d:11", "ipv4": "192.168.101.21"}],
 "running_apps": [ /* app_status objects without "type" */ ]}
```

| Field | |
|---|---|
| `machine` | `[identity] machine` override; empty = match by MAC / hostname |
| `instance_id` | random per agent process; equal on reconnect, different for a second agent |
| `running_apps` | apps this agent still runs (after a reconnect) |

### heartbeat

```json
{"type": "heartbeat", "seq": 42}
```

Every `[agent] heartbeat_ms`. Any message counts as alive.

### app_status

Sent on every state change of an app.

```json
{"type": "app_status", "app_name": "visual_left", "session_id": "20261128-101500-1",
 "state": "READY", "pid": 4242, "exit_code": 0, "message": "", "since_ms": 1764324903000}
```

`state`: `PENDING` `STARTING` `READY` `STOPPING` `STOPPED` `EXITED` `CRASHED` `FAILED`.

### command_result

```json
{"type": "command_result", "request_id": "p7", "ok": false,
 "error": "power control is disabled on this PC ([power] allow = false)"}
```

Answer to `power`.

## Orchestrator → agent

### assign

```json
{"type": "assign", "system_id": "SYS-101", "machine_id": "A1", "reason": ""}
```

An empty `machine_id` means unassigned, and `reason` explains why. Sent after `register` and again
when a config reload or a disconnecting owner changes the assignment.

### start_app

```json
{"type": "start_app", "request_id": "r1", "session_id": "20261128-101500-1",
 "app_name": "visual_left", "path": "C:/Sim/2.4.0/visual/visual.exe",
 "args": ["--server", "192.168.101.10:5000"], "working_dir": "C:/Sim/2.4.0/visual",
 "env": {"SIM_MODE": "train"},
 "ready": {"alive_for_s": 3, "tcp_port": 0, "timeout_s": 30},
 "kill_stale": true}
```

| Field | |
|---|---|
| `ready.alive_for_s` | READY after running this long |
| `ready.tcp_port` | READY when `127.0.0.1:<port>` accepts; then `timeout_s` applies |
| `kill_stale` | if the app name is still running: kill it first (`true`) or report FAILED "already running" |

### stop_app

```json
{"type": "stop_app", "request_id": "r9", "app_name": "visual_left", "graceful_timeout_s": 10}
```

### power

```json
{"type": "power", "request_id": "p7", "action": "restart", "delay_s": 5}
```

`action`: `shutdown` or `restart`. Answered by `command_result`, then executed (see [Power](../power.md)).

## Discovery (UDP)

Request, broadcast to `[discovery] port` (7099):

```text
SIMCONTROL/1 DISCOVER
```

Reply (unicast to the sender), from every orchestrator with discovery enabled:

```text
SIMCONTROL/1 ORCHESTRATOR name=simcontrol agent_port=7000 controller_port=7001 web_port=8080
```

The orchestrator's address is the reply's source address. Names must not contain spaces.
