# Sessions and profiles

A **profile** describes what to run for one kind of training: which apps, on which machines, in
which order. A **session** is one run of a profile. The controller starts it, and it lives until it
is stopped or fails.

## Where profiles come from

```text
configs/
├── orchestrator.toml          [system] id = "SYS-101"  → selects systems/SYS-101.toml
├── base/sessions.toml         profiles shared by all systems
└── systems/SYS-101.toml       machines, vars, extends = ["base"], extra profiles
```

`systems/<id>.toml` is the entry point. Its `extends` list names layers relative to the config
root. A layer `x` is read from `x/sessions.toml` if `x` is a folder, otherwise from `x.toml`.
Layers are applied in order and the system file comes last. A profile with the same name as an
earlier one **replaces** it completely, so a customer system can override a base profile.

Variables (`{name}`) come from, later wins:

1. `[vars]` of each layer, in order;
2. `[vars]` of the system file;
3. the profile's `vars`;
4. built-ins: `{system_id}`, `{session_id}`, `{profile}`.

They are expanded in `path`, `args`, `working_dir` and `env` values. An unknown variable stays as
written, so the mistake is visible in the app's arguments.

## A profile

```toml
[profiles.solo_a]
description = "Station A trains alone"
station = "trainer_a"               # used to filter the controller, optional
on_start_failure = "stop_all"       # or "keep_running"

[[profiles.solo_a.apps]]
name = "server"
machine = "SERVER-A"                # from [machines] of the system
path = "{install_dir}/server/simserver.exe"
args = ["--session", "{session_id}"]
ready = { tcp_port = 5000, timeout_s = 60 }

[[profiles.solo_a.apps]]
name = "visual_left"
machine = "A1"
path = "{install_dir}/visual/visual.exe"
args = ["--server", "{server_a_ip}:5000"]
depends_on = ["server"]
ready = { alive_for_s = 3 }
stop_timeout_s = 10
```

All fields: [Configuration reference](reference/configuration.md#profiles).

The profile is checked when the config is loaded. Errors such as an unknown machine, a duplicate
app name, an unknown dependency or a dependency cycle mark that profile as invalid. The controller
shows the error and refuses to start it. The other profiles stay usable.

## Start order: steps

`depends_on` defines a graph. The orchestrator sorts it into **steps** (topological layers):

```mermaid
flowchart LR
    subgraph s1["step 1"]
        server
    end
    subgraph s2["step 2"]
        instructor
        visual_left
        visual_center
        visual_right
    end
    server --> instructor & visual_left & visual_center & visual_right
```

All apps of a step start at the same time. The next step starts only when **every** app of the
current step is READY. Within a step the file order is kept. Stopping goes the other way: last
step first, and each step waits until its apps have stopped.

## Readiness

The agent decides when an app counts as READY:

| `ready` | READY when |
|---|---|
| `{ alive_for_s = 3 }` | the process has been running for 3 s |
| `{ tcp_port = 5000, timeout_s = 60 }` | a TCP connect to `127.0.0.1:5000` succeeds within 60 s |
| *(empty)* | as soon as the process has started |

If the process exits before it is READY → `CRASHED` (or `EXITED` with code 0). If the port does
not open in time → `FAILED`.

## App states

```mermaid
stateDiagram-v2
    [*] --> PENDING
    PENDING --> STARTING: start_app
    STARTING --> READY: readiness check passed
    STARTING --> FAILED: cannot launch / ready timeout
    STARTING --> CRASHED: died during startup
    READY --> CRASHED: died (exit code ≠ 0)
    READY --> EXITED: exited with 0
    READY --> STOPPING: stop_app
    STOPPING --> STOPPED: exited / killed
```

`STOPPED`, `EXITED`, `CRASHED` and `FAILED` are final.

## Session states and failure handling

| State | Meaning |
|---|---|
| `STARTING` | steps are being started |
| `RUNNING` | every app is READY |
| `STOPPING` | stop in progress (requested, or after a failure) |
| `STOPPED` | finished normally |
| `FAILED` | finished because something went wrong; `message` says what |

Before anything is sent, **every machine of the profile must be online**. Otherwise the start
is refused with *"not online: A2, A3"*.

**An app fails during start** (CRASHED / FAILED, its machine goes offline, or no answer within the
slowest ready timeout of the step plus a margin): the remaining steps are **not** started, and the
session message names the step, app and reason, for example *"step 2: visual_left on A1 CRASHED"*.
What happens next depends on the policy:

* `on_start_failure = "stop_all"` (default): everything already started is stopped in reverse
  order, and the session ends `FAILED`.
* `"keep_running"`: the session shows `FAILED`, but the apps that did start keep running, so you
  can inspect them. Press **Stop** to stop them. The session then ends `STOPPED`.

**An app dies while RUNNING**: the session stays RUNNING. The app shows CRASHED/EXITED in red and
the session message names it. The instructor decides whether to stop.

### Machine goes offline

If a machine's agent disconnects during a session, its apps get the message *machine offline*,
since their real state is unknown. If the agent comes back, its reports update the picture again.
When a session is stopped while a machine is offline, that machine's apps are marked *machine
offline, could not stop* instead of blocking the stop. They keep running on that PC until it is
reachable again or restarted.

## Several sessions at once

A session **reserves every machine its profile uses** from start until it is finished. A second
session can start if it needs none of those machines:

* `solo_a` (SERVER-A, TRAINER-A, A1-A3) and `solo_b` (SERVER-B, TRAINER-B, B1-B3) run together;
* `joint` (needs both sides) is refused while either runs: *"A1 is in use by session 3f2a (trainer_a)"*.

Reservation is all-or-nothing: a session never starts with only some of its machines. The
controller marks profiles that are currently blocked and names the station holding the machines.
Machines in a session are also protected from [power actions](power.md) unless forced.

The orchestrator keeps the last 10 finished sessions for display.

## Reloading

*Reload* in the controller (`POST /api/config/reload`) re-reads the system file and all layers.
Running sessions keep the plan they started with. New starts use the new profiles. Connected
agents are matched to machines again, so a fixed MAC entry takes effect immediately.
