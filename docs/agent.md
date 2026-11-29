# Agent (simclient)

`simclient` runs on every simulator PC. It needs no per-PC configuration: the same `agent.toml`
works everywhere, because the agent finds the orchestrator by [discovery](communication.md#discovery)
and the orchestrator recognizes the PC by its MAC address.

```bash
simclient --config agent.toml            # with tray icon
simclient --config agent.toml --headless # service / autostart without desktop
```

## What it does

1. Finds the orchestrator (UDP discovery or static `addresses`).
2. Connects, sends `register` and receives its machine name (`assign`).
3. Sends a heartbeat every second.
4. Executes `start_app`, `stop_app` and `power` commands and reports every app state change.
5. Reports CPU, RAM, disk and GPU load and temperatures every 2 s, for the controller's
   [PCs tab](controller.md#pcs-tab).
6. On a lost connection, reconnects. Running apps are **not** touched.

## Launching apps

`start_app` carries the complete launch description: path, args, working dir, env, and readiness
check. The agent does not read the profiles itself.

| | Windows | macOS / Linux |
|---|---|---|
| Launch | `CreateProcess` (`CREATE_NO_WINDOW`: console apps get no window, output goes to the log) | `fork` + `execv` into a **new process group** |
| Tracking children | Job Object with *kill on close*: helper processes die with the app | process group: signals go to the app and its children |
| Graceful stop | `WM_CLOSE` to the app's windows (console apps: none, killed after the timeout) | `SIGTERM` to the group |
| Kill | `TerminateJobObject` | `SIGKILL` to the group |
| Launch errors | `CreateProcess` error text | exec error reported through a pipe ("No such file or directory") |

The app's stdout and stderr are appended to `<[logging] dir>/apps/<app>.log`, one file per app
name, so you can see why an app crashed.

**An instance that is still running.** If `start_app` arrives for an app name that is still
running, for example after an orchestrator restart, the old instance is killed first by default
(`kill_stale`). This means a new session never runs next to a leftover copy.

### Stop sequence

```mermaid
sequenceDiagram
    participant O as orchestrator
    participant A as agent
    participant P as app
    O->>A: stop_app {graceful_timeout_s: 10}
    A->>O: app_status STOPPING
    A->>P: WM_CLOSE / SIGTERM
    alt exits in time
        P-->>A: exit
    else timeout
        A->>P: TerminateJobObject / SIGKILL
    end
    A->>O: app_status STOPPED
```

The supervisor thread checks every 100 ms for exits, readiness and stop deadlines. A state change
is sent to the orchestrator immediately.

When the agent itself quits (tray *Quit*, service stop, power command), it stops all its apps
first, gracefully with a 5 s limit, then kills.

## Tray icon and status page

The tray icon is a letter **C** whose color shows the connection state. Its menu:

| Item | |
|---|---|
| Open status page | `http://127.0.0.1:7098/` – connection, machine name, apps with state and PID |
| Open controller | the orchestrator's web app |
| Reconnect | drop the connection and discover again |
| Quit | stop all apps and exit |

The status page listens on 127.0.0.1 only. Set `[status_page] port = 0` to turn it off.

## Running as a service

Use `--headless` in a service context:

* **Windows**: a scheduled task "At log on" of the simulator user, so apps get the desktop, or a
  service wrapper. GUI apps need an interactive session, so a plain Windows service (session 0)
  can start processes that are not visible.
* **Linux**: a systemd *user* unit, so apps run in the graphical session.
* **macOS**: a LaunchAgent in `~/Library/LaunchAgents`.

## Identity overrides

For a test bench where MACs change, or to run two agents on one PC (dev), set the machine name
explicitly:

```toml
[identity]
machine = "A1"
```
