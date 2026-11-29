# Power control

The controller can **shut down**, **restart** and **wake** simulator PCs, one, several or all.

```mermaid
sequenceDiagram
    participant C as controller
    participant O as orchestrator
    participant A as agent (PC)
    C->>O: POST /api/power {action: restart, machines: [A1]}
    O->>A: power {action: restart, delay_s: 5}
    A-->>O: command_result {ok: true}
    O-->>C: results [{machine: A1, ok: true}]
    A->>A: stop all apps (≤ 10 s)
    A->>A: wait delay_s
    A->>A: restart OS
```

## Shutdown and restart

The orchestrator sends `power` to each selected machine's agent. The agent:

1. replies `command_result` right away, or refuses if `[power] allow = false`;
2. stops all its apps, gracefully with a 10 s limit;
3. waits `delay_s` (5 s), which gives the reply and logs time to go out;
4. runs the OS command:

| OS | Command |
|---|---|
| Windows | `shutdown.exe /s` or `/r /t 0 /f` |
| macOS | `osascript -e 'tell application "System Events" to shut down'` (or `restart`) |
| Linux | `systemctl poweroff` / `reboot` (polkit allows this for the active local user) |

The agent must run as a user that may shut the PC down, which is normally the logged-in user.

### Protection of running sessions

A machine that belongs to an active session is **refused**:
*"in session 3f2a (trainer_a): stop it first, or force"*. With `force: true` the orchestrator first stops
that session (all its apps, on all its machines), then sends the power command.

### Results

The API answers per machine:

```json
{"results": [
  {"machine": "A1", "ok": true,  "message": "restart requested"},
  {"machine": "A2", "ok": false, "message": "offline"}
]}
```

The *Machines* table shows the last power action per machine. Afterwards the log shows
*"A1: PC went offline"* and, after a restart, *"A1: back online"*.

## Wake (Wake-on-LAN)

`wake` sends a magic packet (6 × `FF` + 16 × MAC) as UDP broadcast to port 9, from the
orchestrator. Requirements:

* the machine has a `mac` in the system file. Otherwise the result is *"no MAC address in
  [machines]: cannot send Wake-on-LAN"*;
* Wake-on-LAN is enabled in the BIOS/UEFI and the network adapter settings;
* the orchestrator is in the same broadcast domain (subnet / VLAN) as the PC.

Machines that are already online are reported as *already online* and skipped.

## Development: simulate

```toml
# agent.toml
[power]
allow = true
simulate = true     # log "simulated restart" and stay on
```

The dev configs use `simulate = true`, so you can try the buttons on your own PC. With
`allow = false` the agent refuses every power command. Use that for the orchestrator's own PC or
machines that must never be switched remotely.
