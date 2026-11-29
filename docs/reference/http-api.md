# HTTP API

Base URL `http://<orchestrator>:8080` (`[ports] web`). Bodies are JSON. Errors are
`{"error": "text"}` with a 4xx status. There is no authentication yet. See the
[warning](../communication.md#http-api-and-live-events).

| Method | Path | |
|---|---|---|
| GET | `/` | controller web app |
| GET | `/assets/<file>` | embedded CSS / JS / fonts |
| GET | `/api/status` | full status |
| GET | `/api/events` | server-sent events, the full status on every change |
| POST | `/api/sessions` | start a session |
| DELETE | `/api/sessions/{id}` | stop a session |
| POST | `/api/power` | shut down / restart / wake machines |
| POST | `/api/config/reload` | re-read the system and profile files |

## POST /api/sessions

```json
{"profile": "solo_a", "station": "trainer_a"}
```

| Status | Body |
|---|---|
| 201 | `{"id": "20261128-101500-1"}` |
| 400 | body is not JSON |
| 409 | `{"error": "A1 is in use by session … (trainer_b)"}`, unknown / invalid profile, machine not online |

`station` is optional. If it is empty, the profile's own station is used.

## DELETE /api/sessions/{id}

Starts the stop and returns at once (`202 {"id": …}`). Follow the progress on `/api/events`.
`404` if the session is unknown or already finished.

## POST /api/power

```json
{"action": "restart", "machines": ["A1", "A2"], "force": false}
```

| Field | |
|---|---|
| `action` | `shutdown`, `restart` or `wake` |
| `machines` | machine names; empty = all machines of the system |
| `force` | also machines in an active session (that session is stopped first) |

Response `200` if at least one machine accepted, otherwise `409`:

```json
{"results": [
  {"machine": "A1", "ok": true,  "message": "restart requested"},
  {"machine": "A2", "ok": false, "message": "in session 2026…-1 (trainer_a): stop it first, or force"},
  {"machine": "X9", "ok": false, "message": "not a machine of this system"}
]}
```

## POST /api/config/reload

`200 {"ok": true}` or `409 {"error": "…"}` when the system file cannot be loaded. Running
sessions are not affected.

## GET /api/status

```jsonc
{
  "name": "simcontrol",               // [discovery] name
  "version": "0.1.0",
  "agentPort": 7000, "discovery": true, "discoveryPort": 7099,
  "system": {"id": "SYS-101", "description": "…"},   // null if not loaded
  "systemError": "",
  "sessions": [{
    "id": "20261128-101500-1", "profile": "solo_a", "station": "trainer_a",
    "state": "RUNNING",                // STARTING RUNNING STOPPING STOPPED FAILED
    "step": 2, "total_steps": 2, "message": "", "started_ms": 1764324900000,
    "apps": [{"machine": "A1", "app": "visual_left", "step": 2, "state": "READY",
              "pid": 4242, "exit_code": 0, "message": "", "since_ms": 1764324903000}]
  }],
  "profiles": [{
    "name": "solo_a", "description": "…", "station": "trainer_a",
    "error": "",                       // non-empty: invalid, cannot start
    "source": "base/sessions.toml",
    "steps": [[{"app": "server", "machine": "SERVER-A"}], [{"app": "visual_left", "machine": "A1"}]],
    "busy": [{"machine": "A1", "session": "…", "station": "trainer_b"}]
  }],
  "stations": ["trainer_a", "trainer_b"],
  "machines": [{
    "name": "A1", "mac": "00:1A:…", "hostname": "",
    "agent": {                         // null = offline
      "id": "…", "ip": "192.168.101.21", "since": 1764324000, "registered": true,
      "hostname": "SIM-A1", "reason": "", "version": "0.1.0",
      "interfaces": [{"name": "eth0", "mac": "…", "ipv4": "…"}],
      "apps": [ /* app_status objects */ ],
      "metrics": { /* latest "metrics" message, see Agent protocol; null until the first one */ },
      "metrics_age_ms": 850
    },
    "session": {"id": "…", "station": "trainer_a"},   // null = free
    "power": {"text": "restart requested", "ok": true, "time_ms": 1764324950000}  // last action
  }],
  "unassigned": [ /* agent objects (as above) whose "reason" says why */ ],
  "clients": 11,
  "logs": [ /* recent log lines */ ]
}
```

## GET /api/events

`text/event-stream`. Each event is one line `data: <the /api/status JSON>` followed by a blank
line. An event is sent on every change, and at least every 2 s.

```js
const es = new EventSource('http://orch:8080/api/events');
es.onmessage = e => render(JSON.parse(e.data));
```
