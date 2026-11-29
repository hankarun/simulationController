# Configuration

All configuration is TOML. Relative paths are relative to the **working directory** of the
process. Start the services from the install folder, or use absolute paths.

| File | Read by | |
|---|---|---|
| `orchestrator.toml` | simorchestrator (`--config`) | ports, paths, which system |
| `systems/<id>.toml` | simorchestrator | machines, variables, layers, extra profiles |
| `base/sessions.toml` (and other layers) | simorchestrator | shared profiles |
| `agent.toml` | simclient (`--config`), one per PC, usually identical everywhere | how to find the orchestrator, local settings |

## orchestrator.toml

```toml
[system]
id = "SYS-101"              # loads <config_root>/systems/SYS-101.toml

[paths]
config_root = "configs"
data_dir    = "data"        # logs/ (and releases/ later)

[network]
bind_address = "0.0.0.0"

[ports]
agent      = 7000           # agent WebSocket
controller = 7001           # reserved
web        = 8080           # controller web app + HTTP API

[discovery]
enabled = true
port    = 7099
name    = "simcontrol"      # no spaces; agents can filter on it

[agents]
timeout_ms = 5000           # agent offline after this long without a message
```

| Key | Default | |
|---|---|---|
| `system.id` | – | required to run sessions; without it the controller shows "no system loaded" |
| `paths.config_root` | `configs` | |
| `paths.data_dir` | `data` | the log goes to `<data_dir>/logs/` |
| `network.bind_address` | `0.0.0.0` | for both the agent and the web port |
| `ports.agent` | 7000 | |
| `ports.controller` | 7001 | announced, not used yet |
| `ports.web` | 8080 | |
| `discovery.enabled` | true | |
| `discovery.port` | 7099 | |
| `discovery.name` | `simcontrol` | |
| `agents.timeout_ms` | 5000 | |

## agent.toml

```toml
[orchestrator]
addresses = []              # empty = discovery; or ["10.0.0.5:7000", "10.0.0.6:7000"]
web_port = 8080             # for "Open controller" with static addresses

[discovery]
port = 7099
# name = "site-1"
timeout_ms = 1500
retry_s = 3

[logging]
dir = "logs"                # agent log; app output in <dir>/apps/<app>.log

[status_page]
port = 7098                 # 127.0.0.1 only; 0 = off

[identity]
# machine = "A1"            # skip MAC matching (test benches, several agents per PC)

[agent]
heartbeat_ms = 1000
metrics_ms = 2000           # PC load / temperature reports for the PCs tab; 0 = off

[power]
allow = true
simulate = false

[files]
allowed_dirs = ["C:/Sim/logs"]   # reserved for file access (not used yet)
```

| Key | Default | |
|---|---|---|
| `orchestrator.addresses` | `[]` | `host:port`, tried in order |
| `orchestrator.web_port` | 8080 | |
| `discovery.port` | 7099 | must match the orchestrator |
| `discovery.name` | *(any)* | accept only this orchestrator name |
| `discovery.timeout_ms` | 1500 | wait per attempt |
| `discovery.retry_s` | 3 | pause between failed rounds |
| `logging.dir` | `logs` | |
| `status_page.port` | 7098 | |
| `identity.machine` | *(empty)* | |
| `agent.heartbeat_ms` | 1000 | keep it well below the orchestrator's `timeout_ms` |
| `agent.metrics_ms` | 2000 | PC load / temperature reports; 0 = off |
| `power.allow` | true | false: refuse shutdown / restart |
| `power.simulate` | false | true: log only |

## System file { #system-file }

`<config_root>/systems/<id>.toml`, selected by `[system] id`.

```toml
system_id   = "SYS-101"
description = "Customer X – two stations"
extends     = ["base"]           # layers, applied in order, before this file

[vars]
install_dir = "C:/Sim/2.4.0"
server_a_ip = "192.168.101.10"

[machines]
SERVER-A = { mac = "00:1A:2B:3C:4D:01" }
A1       = { mac = "00:1A:2B:3C:4D:11" }
BENCH    = { hostname = "LAB-PC-07" }

# optional: profiles that only this system has, or that replace a base profile
[profiles.service_mode]
# …
```

| Key | |
|---|---|
| `system_id` | should equal the file name |
| `description` | shown in the controller |
| `extends` | layer names relative to `config_root`: `x` → `x/sessions.toml` or `x.toml` |
| `vars` | variables for all profiles |
| `machines.<name>.mac` | MAC (any notation: `00:1A:…`, `00-1a-…`); needed for matching and Wake-on-LAN |
| `machines.<name>.hostname` | alternative match when there is no MAC |

## Profiles

In any layer or the system file. A later profile with the same name replaces the earlier one.

```toml
[profiles.<name>]
description      = "…"
station          = "trainer_a"
on_start_failure = "stop_all"        # or "keep_running"
vars             = { scenario = "night" }

[[profiles.<name>.apps]]
name           = "visual_center"
machine        = "A2"
path           = "{install_dir}/visual/visual.exe"
args           = ["--server", "{server_a_ip}:5000"]
working_dir    = "{install_dir}/visual"
env            = { SIM_MODE = "train" }
depends_on     = ["server"]
ready          = { alive_for_s = 3 }             # or { tcp_port = 5000, timeout_s = 60 }
stop_timeout_s = 10
```

| Profile key | Default | |
|---|---|---|
| `description` | | |
| `station` | | groups profiles in the controller; given to the session |
| `on_start_failure` | `stop_all` | see [failure handling](../sessions.md#session-states-and-failure-handling) |
| `vars` | | extra variables, override system vars |
| `apps` | | array of tables, at least one |

| App key | Default | |
|---|---|---|
| `name` | required | unique within the profile |
| `machine` | required | a key of `[machines]` |
| `path` | required | executable; variables expanded |
| `args` | `[]` | |
| `working_dir` | *(agent's)* | |
| `env` | `{}` | added to the agent's environment; values may be strings, numbers or booleans |
| `depends_on` | `[]` | app names of the same profile |
| `ready.alive_for_s` | 0 | READY after this long (0 = immediately) |
| `ready.tcp_port` | 0 | READY when this local port accepts connections |
| `ready.timeout_s` | 30 | with `tcp_port`: give up after this long |
| `stop_timeout_s` | 10 | graceful stop, then kill |

**Variables**: `{name}` in `path`, `args`, `working_dir`, `env`. Built-ins `{system_id}`,
`{session_id}`, `{profile}`.

**Validation** (per profile, shown in the controller): unknown machine, duplicate app name, unknown
`depends_on`, dependency cycle, missing `path`, invalid `on_start_failure`.

Errors in the system file itself stop the whole system from loading, and the controller shows them
in red: missing `system_id`, a machine without `mac` or `hostname`, an invalid MAC, or a missing
layer.
