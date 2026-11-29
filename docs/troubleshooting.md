# Troubleshooting

## Where are the logs?

| | |
|---|---|
| Orchestrator | `<data_dir>/logs/` and the *Orchestrator log* panel in the controller |
| Agent | `<[logging] dir>/` on each PC, and its status page `http://127.0.0.1:7098/` |
| App output | `<[logging] dir>/apps/<app>.log` on the PC that ran it |

Info lines are written in batches. Warnings and errors are flushed immediately. If a log looks
behind, wait a moment or stop the process.

## Agent does not connect

* **Discovery blocked**: UDP 7099 broadcasts must reach the orchestrator. Firewalls (Windows
  Defender "Public" profile) often drop them. Allow the port, or set
  `[orchestrator] addresses = ["<ip>:7000"]`.
* **Name filter**: `[discovery] name` in `agent.toml` must equal the orchestrator's name.
* **Port**: TCP 7000 (agent) must be open on the orchestrator.
* **macOS dev**: port 7000 belongs to AirPlay Receiver. That is why the dev configs use 17000.

## Agent connected but "unassigned"

The controller lists it under *Unassigned agents* with the reason:

| Reason | Fix |
|---|---|
| *no machine in SYS-… matches MACs …* | add the PC's MAC (shown on its status page) to `[machines]`, then **Reload** |
| *machine X is already connected from …* | two agents claim the same machine: a second copy running on the PC, or `[identity] machine` set the same on two PCs. Stop the duplicate. It takes over automatically when the owner leaves |
| *no system loaded* | fix the error shown at the top of the controller |

## "It reconnects all the time"

Repeated *connected / disconnected* lines for the same machine usually mean **two agents with the
same identity**. Old agent versions took the machine from each other in a loop. Now the second one
is parked (see above), so check *Unassigned agents* and find which host it is. Also check that
`heartbeat_ms` is well below the orchestrator's `[agents] timeout_ms`.

## Session does not start

| Message | |
|---|---|
| *not online: A2* | that PC's agent is not connected |
| *A1 is in use by session … (trainer_b)* | another session holds the machine. Stop it, or use a profile without A1 |
| *profile 'x': …* | the profile is invalid. The message names the problem (see [validation](reference/configuration.md#profiles)) |
| *step 1: server on SERVER-A FAILED (…)* | the app could not be launched: wrong `path`, missing file, or the TCP port never opened. See the app log |
| *… CRASHED* | the app exited during start. Its exit code is in the session card, its output in `apps/<app>.log` |
| *already running (pid …)* | `kill_stale` was off and a copy was still running |

## Stop takes long

Each app gets `stop_timeout_s` (10 s) to exit after the stop request before it is killed. Steps
stop one after the other. A console app on Windows cannot receive a close request from the
windowless agent, so it is always killed after the timeout. Lower `stop_timeout_s` for such apps.

## Power buttons do nothing

* The agent refused: *power control is disabled* → `[power] allow = true`.
* Dev configs have `simulate = true`, so they only log.
* Linux: the agent's user needs polkit permission for `systemctl poweroff`.
* **Wake** needs a MAC in `[machines]`, WoL enabled in BIOS and NIC, and the same subnet.

## VS Code: only some programs start, no tray icons

**Debugger.** The launch configurations use CodeLLDB on macOS / Linux. With the C/C++
extension's `cppdbg` (lldb-mi), starting three programs at once often leaves one or two of them
*stopped at launch*: `ps` shows them with state `T`, and they never connect. Install CodeLLDB
(`vadimcn.vscode-lldb`) and use the provided configurations.

**Leftovers.**

Earlier debug runs can leave **stopped** processes behind (state `T` in `ps`). They still hold the
ports, so new instances fail to bind or connect as duplicates. Kill them:

```bash
pkill -9 -f 'build/debug/apps/(client/simclient|orchestrator/simorchestrator)'
pkill -9 -f build/debug/tests/fake_sim_app
```

The *Orchestrator + Client* compound runs the *kill dev processes* task first, which does the same.
