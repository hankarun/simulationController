# FAQ

Short answers with links to the details. For error messages, see
[Troubleshooting](troubleshooting.md).

## Installation

### What do I install on which PC?

The **Agent** goes on every simulator PC, and the **Orchestrator** goes on one central PC. The central
PC can also be a simulator PC; then install both. The release tool and the documentation are
optional. See [Windows installer](installer.md#modules).

### Do the PCs need internet, Qt or a Visual C++ redistributable?

No. The setup brings the Qt and MSVC runtime DLLs along (in `C:\Program Files\SimControl\bin\`).
SimControl only needs the local network.

### How do I install on many PCs at once?

Run the setup silently, for example from a share or a remote shell:

```bat
SimControl-0.1.0-setup.exe /S /AGENT
```

All options: [Silent installation](installer.md#silent-installation-roll-out).

### Does an upgrade overwrite my configuration?

No. Files in `C:\ProgramData\SimControl\configs\` are never overwritten. An upgrade replaces
only the programs and adds example files that do not exist yet. It also keeps the modules you
installed before.

### Why does the agent start at logon and not as a Windows service?

A Windows service runs in session 0 and cannot show windows. The simulator apps that the agent
starts (image generators, instructor UI) must appear on the user's desktop. Configure Windows
auto-logon on the simulator PCs, so the agent starts after every reboot.

### Where is the documentation after installing?

Start menu → *SimControl* → **SimControl Documentation (web)** opens these pages in the browser
from `C:\Program Files\SimControl\docs\html\`. They work without network access, search included.
**SimControl Documentation** opens the PDF version, if it was included in the setup.

## Configuration

### Which files do I have to edit?

On the **central PC** you edit two files:

* `configs\orchestrator.toml`: set `[system] id`.
* `configs\systems\<id>.toml`: machines (MACs), variables, profiles.

On the **simulator PCs** you usually edit nothing. The agent finds the orchestrator by itself.

### How do I switch to another system (for example from SYS-101 to BSST)?

1. Put `BSST.toml` in `configs\systems\`.
2. Set `[system] id = "BSST"` in `orchestrator.toml`.
3. Restart the orchestrator. Tray icon → *Quit*, then start it from the Start menu.

The **Reload** button only re-reads the system that is already loaded. It does not switch to another one.

### How do I find a PC's MAC address?

You have three ways:

* On the PC: `getmac /v` (Windows) or `ip link` (Linux).
* From the agent's status page on the PC: `http://127.0.0.1:7098/`.
* In the controller: an agent whose MAC is not in the system file is listed under
  *Unassigned agents*, with its MACs.

### I changed the system file. Do I have to restart?

No. Press **Reload** (↻) in the controller. Sessions that are already running keep their old plan,
and new starts use the new file. A syntax error is shown at the top of the controller, and the old
configuration stays active until the file is fixed.

### How do I write Windows paths in TOML?

Use single quotes: `'C:\BSST\SimulationNode.exe'`. Single quotes are literal strings, so backslashes
stay as they are. In double quotes every backslash must be doubled (`"C:\\BSST\\…"`). Forward slashes
(`"C:/BSST/…"`) also work for the program path. For arguments, it depends on the app.

### My app uses relative paths like `.\Data\…`. What do I do?

Set `working_dir` to the folder those paths are relative to. Without it the app runs in the
agent's working directory (`C:\ProgramData\SimControl`). See the [BSST example](examples/bsst.md).

### How do I start apps one after the other with a pause, like the old launcher's `waitTime`?

Use `depends_on` for the order and `ready = { alive_for_s = N }` for the pause. Better, if the app
opens a TCP port, use `ready = { tcp_port = …, timeout_s = … }`. Apps with no dependency between them
start in parallel. See [Start order](sessions.md#start-order-steps).

### Can two trainers run sessions at the same time?

Yes, as long as their profiles use different machines. A session reserves all of its machines,
and a profile that needs a busy machine is refused with the name of the session that holds it.
See [Several sessions at once](sessions.md#several-sessions-at-once).

### Can a machine run several apps of one profile?

Yes. Give each app its own `name`, for example `ig_engine_d0` and `ig_engine_d1` both on `IG`.

### Can I run two agents on one PC?

Only for tests. Give each its own `agent.toml` with `[identity] machine = "…"` and its own
`[status_page] port`. See `configs/dev/agent-b.toml`.

## Operation

### How do I start the orchestrator?

From the Start-menu shortcut *SimControl Orchestrator*, or automatically at logon if you chose that
option in the installer. By hand, from `C:\ProgramData\SimControl`:

```bat
"C:\Program Files\SimControl\bin\simorchestrator.exe" -c configs\orchestrator.toml
```

Add `--headless` to run it without a tray icon.

### Where is the controller?

At `http://<central PC>:8080/` from any browser on the network. On the central PC, use Start menu →
*SimControl Controller*, or the orchestrator's tray icon → *Open controller*.

### A session fails to start. Where do I look?

1. The session card names the step, app and reason (*not online*, *CRASHED*, *FAILED*).
2. The app's console output is in `C:\ProgramData\SimControl\logs\apps\<app>.log` **on the PC
   that ran it**.
3. The orchestrator log is in the controller (*Orchestrator log*) and in `data\logs\`.

More in [Troubleshooting](troubleshooting.md#session-does-not-start).

### Why does *Stop* take 10 seconds for some apps?

Each app gets `stop_timeout_s` (default 10 s) to close after the stop request, and then it is killed.
On Windows, console programs cannot receive the close request from the agent, so they always wait
the full timeout. Set a lower `stop_timeout_s` for such apps, for example `stop_timeout_s = 3`.

### What happens to the apps if I quit the agent?

They are stopped too. The agent runs them in a Windows job object, so they end with it. This also
happens during an upgrade: the setup stops the agent first.

### Can I wake, restart or shut down the PCs?

Yes, from the *Machines* tab. Wake needs Wake-on-LAN enabled in the BIOS and on the network adapter,
and the orchestrator must be in the same subnet. Machines in a running session are protected unless
you tick *force*. See [Power control](power.md).

### Does it work without the controller page open?

Yes. Sessions run in the orchestrator. The page only shows them and sends commands. Several
browsers can have the page open at once, and they all see the same state.

## Documentation

### How do I build the documentation myself?

```bash
uv run --no-project --with-requirements docs/requirements.txt mkdocs serve   # live preview
```

Or with pip: see [Getting started](getting-started.md#build-this-documentation). The PDF is built by
`scripts/docs-pdf.sh`, and `scripts\build-installer.bat` builds the web pages for the setup.

### The diagrams are missing in the installed pages.

The diagrams are drawn by a script (Mermaid) that the browser loads from the internet. On a PC
without internet access the diagram text is shown instead. The PDF contains the drawn diagrams.
