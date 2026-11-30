# Example: BSST system

This page walks through `configs/systems/BSST.toml`. It is a real setup that was moved from the old
*SimulationSystemLauncher* (one XML file per simulator) to SimControl. Use it as a template when you
convert another simulator.

The source was `SimulationSystemLauncher/BSST/SimulationSystemConfigurationsGeneric.xml`, which
`1_SimulationSystemLauncher_BSST_Generic.bat` passed to `SimulationSystemLauncher.exe`.

## The setup

Four PCs, one simulator. Every PC has the same BSST program folder (`BSSTVersionLive`).

| Machine | Test IP | Role | Programs |
|---|---|---|---|
| `SERVER` | 192.168.52.10 | simulation server | `SimulationNode.exe` (server config) |
| `EGITMEN` | 192.168.52.11 | instructor station | `simengineapp.exe`, `Tky.exe` |
| `IG` | 192.168.52.12 | driver image generator, two displays | 2 × `simengineapp.exe`, `SimulationNode.exe` |
| `KULE` | 192.168.52.13 | tower image generator | `simengineapp.exe`, `SimulationNode.exe` |

```mermaid
flowchart LR
    subgraph s1["step 1: image generators"]
        ig0["ig_engine_d0<br/>IG"]
        ig1["ig_engine_d1<br/>IG"]
        k["kule_engine<br/>KULE"]
        e["egitmen_engine<br/>EGITMEN"]
    end
    subgraph s2["step 2"]
        server["server<br/>SERVER"]
    end
    subgraph s3["step 3"]
        ign["ig_node<br/>IG"]
        kn["kule_node<br/>KULE"]
    end
    subgraph s4["step 4"]
        tky["tky<br/>EGITMEN"]
    end
    ig0 & ig1 & k & e --> server --> ign & kn --> tky
```

## Old launcher → SimControl

| SimulationSystemLauncher XML | SimControl | Notes |
|---|---|---|
| `<simulator name="GenericSimulator">` | one system file, `system_id = "BSST"` | one system per site |
| `<node name="SERVER" ip=… mac=…/>` | `[machines] SERVER = { mac = "…" }` | the agent on the PC finds the orchestrator itself, so the IP is not needed. The MAC identifies the PC and is used for Wake-on-LAN |
| `broadcastIp`, `multicastPort="9"` | nothing | the orchestrator sends Wake-on-LAN as a broadcast to UDP port 9; it must be in the same subnet as the PCs ([power control](../power.md#wake-wake-on-lan)) |
| `<nodeCommand>` + `<start start_exe=… args=…/>` | `[[profiles.generic.apps]]` with `path`, `args` | one entry per program |
| `start_exe` relative to the launcher folder | `path = '{bsst_dir}\…'`, `working_dir = "{bsst_dir}"` | the working directory keeps the relative `.\Data\…` arguments valid |
| `waitTime` (seconds, strictly one after the other) | `depends_on` + `ready = { alive_for_s = … }` | programs without a dependency between them start **at the same time**, so the whole start is faster |
| `--serverAddress=192.168.45.100` | `--serverAddress={server_ip}` | the IP is set once in `[vars]` |
| *OPEN PC / CLOSE PC / PC STATUS* buttons | *Machines* tab: Wake, Restart, Shut down, online state | |
| `<ExternalProgramsToRun>` (Hardware Test Utility, Action Review) | not migrated | start them by hand, or as a separate profile |
| `SimulationNodeLauncherYonetici_BSST.vbs` (copies scenarios / terrain from a share) | not migrated | SimControl does not copy data yet |

## The file, part by part

### Header and variables

```toml
system_id   = "BSST"
description = "BSST Generic simulator: server, driver IG, tower (kule) IG, instructor (egitmen)"
extends     = []

[vars]
bsst_dir  = 'C:\BSSTVersionLive'
server_ip = "192.168.52.10"
```

* `system_id` must match the file name (`systems/BSST.toml`) and `[system] id` in `orchestrator.toml`.
* `extends = []`: BSST does not use the shared profiles in `base/`.
* `bsst_dir` is the **local** folder on each PC that holds `SimulationNode.exe`, `Tky.exe` and
  `SimIGExecutables\`. It must be the same path on all four PCs. If it is not, give each app its
  own path instead of the variable.
* Single quotes (`'…'`) are TOML *literal strings*: backslashes stay as they are. In double quotes
  you would have to write `"C:\\BSSTVersionLive"`.

### Machines

```toml
[machines]
SERVER  = { mac = "2C:4D:54:58:7B:C9" }   # 192.168.52.10
EGITMEN = { mac = "2C:4D:54:57:D3:CA" }   # 192.168.52.11
IG      = { mac = "18:31:BF:27:07:84" }   # 192.168.52.12
KULE    = { mac = "2C:4D:54:58:79:7A" }   # 192.168.52.13
```

When the agent on a PC connects, it reports all MAC addresses of the PC, and the orchestrator
gives it the machine name with a matching MAC. If no MAC matches, the agent appears under
*Unassigned agents* in the controller with its MACs. Copy the right one into this table and press
**Reload**.

!!! warning "Check the MACs"
    The MACs in the old XML files were copied between simulators and are not reliable: the IG of
    the test system has a different MAC than its XML. Read the real MAC on each PC with `getmac /v`,
    from the agent's status page (`http://127.0.0.1:7098/`), or from *Unassigned agents*.

### Image generators (step 1)

```toml
[[profiles.generic.apps]]
name = "ig_engine_d0"
machine = "IG"
path = '{bsst_dir}\SimIGExecutables\simengineapp.exe'
args = ["-d", "0", "SaveIGNetworkData", "false", "InitMessagePort", "1206", "LocalListenPort", "1208"]
working_dir = "{bsst_dir}"
ready = { alive_for_s = 2 }
```

* `args` is a list: one entry per word. The old XML had one string
  (`args ="-d 0 SaveIGNetworkData false …"`); split it at the spaces. An argument that contains a
  space stays one entry.
* No `depends_on`, so all four image generators start at the same time.
* `ready = { alive_for_s = 2 }`: the app counts as started when it is still running after 2 s.
  This replaces `waitTime = "2.0"`. If the app dies within those 2 s, the session start fails
  and shows the app as `CRASHED`.
* `egitmen_engine` uses `alive_for_s = 10`, like `waitTime = "10"` in the XML.

### Simulation server (step 2)

```toml
[[profiles.generic.apps]]
name = "server"
machine = "SERVER"
path = '{bsst_dir}\SimulationNode.exe'
args = ['--configFile=.\Data\configuration\BSSTGenericSimulatorServer\SimulationNodeCfg.xml']
working_dir = "{bsst_dir}"
depends_on = ["ig_engine_d0", "ig_engine_d1", "kule_engine", "egitmen_engine"]
ready = { alive_for_s = 5 }
```

`depends_on` keeps the old order: the server starts only after all image generators are ready.

!!! tip "Better: wait for the port"
    If the server listens on a known TCP port, use `ready = { tcp_port = <port>, timeout_s = 60 }`.
    The next step then starts as soon as the server really accepts connections, instead of after
    a fixed time that is too long on a fast PC and too short on a slow one.

### Nodes and instructor station (steps 3 and 4)

```toml
[[profiles.generic.apps]]
name = "ig_node"
machine = "IG"
path = '{bsst_dir}\SimulationNode.exe'
args = ['--configFile=.\Data\configuration\BSSTGenericSimulatorSurucuIG1\SimulationNodeCfg.xml',
        "--serverAddress={server_ip}"]
working_dir = "{bsst_dir}"
depends_on = ["server"]
ready = { alive_for_s = 5 }

[[profiles.generic.apps]]
name = "tky"
machine = "EGITMEN"
path = '{bsst_dir}\Tky.exe'
args = ['.\Data\Configuration\BSSTGenericSimulatorEgitmen\trainer.xml',
        "--serverAddress={server_ip}", "--externalNodeCount=4"]
working_dir = "{bsst_dir}"
depends_on = ["ig_node", "kule_node"]
ready = { alive_for_s = 5 }
```

`{server_ip}` is replaced when the session starts. To move the system to other PCs, you only change
`[vars]` and `[machines]`.

## Putting it into operation

1. **Every BSST PC**: run the setup with the **Agent** module (`SimControl-…-setup.exe /S /AGENT`
   for a silent install). Set up Windows auto-logon, so the agent and the BSST programs run on the
   desktop after a reboot.
2. **Central PC** (one of the four, or another PC): run the setup with the **Orchestrator** module.
3. Copy `BSST.toml` to `C:\ProgramData\SimControl\configs\systems\` and set the system in
   `C:\ProgramData\SimControl\configs\orchestrator.toml`:

    ```toml
    [system]
    id = "BSST"
    ```

4. Start the orchestrator (Start menu → *SimControl Orchestrator*, or log on again) and open
   **SimControl Controller** (`http://localhost:8080/`).
5. Check that the four machines are online. Fix MACs under *Unassigned agents* if needed, then
   press **Reload**.
6. Choose the profile **generic** and press **Start**. The session card shows each app as it
   starts. **Stop** closes them in reverse order.

## Variants (Devriye, Kamyon, Kule, TTZA…)

The other launcher XMLs (`SimulationSystemConfigurationsGeneric<Variant>.xml`) describe other
simulators with the same programs but different configuration folders and PCs. Two ways to model them:

* **One site, several simulators**: one system file with all PCs, and one profile per simulator
  (`[profiles.devriye]`, `[profiles.kamyon]`, …). Profiles on different PCs can run at the same
  time; see [several sessions at once](../sessions.md#several-sessions-at-once).
* **Each simulator at its own site**: one system file per site (`systems/BSST-DEVRIYE.toml`, …).
  Shared profiles can go in a layer (for example `bsst/sessions.toml`) that each site file pulls
  in with `extends = ["bsst"]`, overriding only `[vars]` and `[machines]`.

Example: a Ford Devriye profile where all programs run on one PC (`SimulationSystemConfigurationsGenericDevriyeTasinabilir.xml`):

```toml
[profiles.devriye_tasinabilir]
description = "Ford Devriye, portable: everything on the instructor PC"

[[profiles.devriye_tasinabilir.apps]]
name = "ig_d0"
machine = "EGITMEN"
path = '{bsst_dir}\SimIGExecutables\simengineapp.exe'
args = ["-d", "0", "SaveIGNetworkData", "false", "InitMessagePort", "1206", "LocalListenPort", "1208"]
working_dir = "{bsst_dir}"
ready = { alive_for_s = 2 }

[[profiles.devriye_tasinabilir.apps]]
name = "ig_d1"
machine = "EGITMEN"
path = '{bsst_dir}\SimIGExecutables\simengineapp.exe'
args = ["-d", "1", "SaveIGNetworkData", "false", "InitMessagePort", "1210", "LocalListenPort", "1211"]
working_dir = "{bsst_dir}"
ready = { alive_for_s = 2 }

[[profiles.devriye_tasinabilir.apps]]
name = "tky"
machine = "EGITMEN"
path = '{bsst_dir}\Tky.exe'
args = ['.\Data\Configuration\BSSTGenericSimulatorEgitmen\trainer.xml',
        '--frameworkConfigFile=.\data\configuration\BSSTMilitaryModifiedFordTransit\SimulationNodeCfg.xml',
        "--externalNodeCount=3"]
working_dir = "{bsst_dir}"
depends_on = ["ig_d0", "ig_d1"]
ready = { alive_for_s = 5 }
```

## Checklist when converting another launcher XML

- [ ] One `[machines]` entry per `<node>`, with the MAC **read from the PC**.
- [ ] One app per `<start>`, `name` unique within the profile.
- [ ] `args` split into a list; Windows paths in single quotes.
- [ ] `working_dir` set wherever the arguments use relative paths.
- [ ] Order expressed with `depends_on`; `waitTime` → `ready.alive_for_s` (or better `tcp_port`).
- [ ] Fixed IPs in arguments replaced by a variable.
- [ ] Reload, then check the profile in the controller: an invalid profile shows the reason in red.
