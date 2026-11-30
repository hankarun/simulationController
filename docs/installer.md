# Windows installer

One setup program contains every module. On each PC you choose what to install: usually the
**Agent** on every simulator PC and the **Orchestrator** on one central PC.

## Modules

| Component page entry | Default | Installs |
|---|---|---|
| **Agent** | on | `simclient.exe` + Qt runtime, `agent.toml`, Start-menu shortcut |
| ↳ Start at logon | on | shortcut in the common Startup folder |
| ↳ Windows Firewall rule | on | inbound allow for `simclient.exe` (discovery replies) |
| **Orchestrator + controller web app** | off | `simorchestrator.exe` + Qt runtime, `orchestrator.toml`, `base/`, `systems/`, shortcuts to the program and to the controller (`http://localhost:8080/`) |
| ↳ Start at logon | with the module | |
| ↳ Windows Firewall rule | with the module | inbound allow for `simorchestrator.exe` (TCP 7000, 8080, UDP 7099) |
| **Release tool** | off | `simrelease.exe` |
| **Documentation (PDF)** | on | this manual as one PDF; only present if the PDF was built first |
| **Documentation (web pages)** | on | this manual as web pages; only present if the pages were built first |

Selecting a module selects its options, and unselecting it removes them. When you run a newer
setup on a PC that already has SimControl, the page starts with the **modules installed before**.
Modules you unselect during an upgrade are removed.

## The options in detail

### Agent (simclient)

**Agent.** Installs `bin\simclient.exe` with the Qt DLLs it needs for its tray icon, and
`configs\agent.toml` if no such file exists yet. Adds the Start-menu shortcut *SimControl Agent*. The
shortcut starts the agent with `--config "C:\ProgramData\SimControl\configs\agent.toml"`, using
`C:\ProgramData\SimControl` as the working directory. Agent logs and app output (`logs\apps\<app>.log`)
are written there.

: **Install it on** every PC that runs simulator software: servers, image generators, instructor
  stations. Without the agent, the orchestrator cannot start anything on that PC, and the PC shows as
  offline.

: **Configure:** usually nothing. With the default `agent.toml` the agent finds the orchestrator by
  UDP broadcast (discovery, port 7099). If broadcasts are blocked between the PCs, set
  `[orchestrator] addresses = ["<central PC>:7000"]`. All keys:
  [agent.toml](reference/configuration.md#agenttoml).

**Start at logon.** Puts the same shortcut in the *common Startup* folder
(`C:\ProgramData\Microsoft\Windows\Start Menu\Programs\StartUp`), so the agent starts whenever **any**
user logs on.

: **Leave it on** for simulator PCs. Together with Windows auto-logon, a PC that is woken or
  restarted from the controller comes back online by itself.
: **Turn it off** on a PC where you only start the agent by hand, for example a developer PC.
: The agent is not a Windows service on purpose, see the note below.

**Windows Firewall rule.** Adds the inbound rule *SimControl Agent* that allows `simclient.exe`
(any port, all network profiles).

: **Why it is needed:** the agent asks for the orchestrator with a broadcast, and the reply comes
  back as an incoming UDP packet. Windows Firewall drops that reply without the rule, especially
  on networks marked *Public*. The agent's connection to the orchestrator is outgoing and needs
  no rule.
: **Turn it off** only if the firewall is managed centrally (group policy) or if you use fixed
  `addresses` in `agent.toml`.

### Orchestrator (simorchestrator)

**Orchestrator + controller web app.** Installs `bin\simorchestrator.exe` (with the Qt DLLs for its
tray icon) and these configuration files, if they do not exist yet:

| File | |
|---|---|
| `configs\orchestrator.toml` | ports, folders, and **which system** to load (`[system] id`) |
| `configs\base\sessions.toml` | example profiles shared by all systems |
| `configs\systems\*.toml` | example systems (`SYS-101`, `BSST`); add your own here |

It also adds two Start-menu shortcuts: *SimControl Orchestrator*, which starts the program with
`--config "…\configs\orchestrator.toml"`, and *SimControl Controller*, which opens
`http://localhost:8080/`. The controller web app is built into `simorchestrator.exe`, so there is
nothing else to install. Other PCs open it at `http://<central PC>:8080/`.

: **Install it on** exactly **one** PC per site. Several orchestrators on one network would each
  answer discovery, so agents might connect to the wrong one. If you really need two, give them
  different `[discovery] name` values.
: **Configure:** set `[system] id` in `orchestrator.toml` and describe your PCs and programs in
  `configs\systems\<id>.toml`. Worked example: [BSST system](examples/bsst.md).

**Start at logon.** Startup-folder shortcut for the orchestrator, like the agent's.

: Turn it on if the central PC should be ready without anybody starting the program, for example
  a PC that is always on or that is woken together with the simulators.

**Windows Firewall rule (agent 7000, web 8080, discovery UDP 7099).** Adds the inbound rule
*SimControl Orchestrator* for `simorchestrator.exe`.

: **Needed** so that agents can connect (TCP 7000), browsers on other PCs can open the controller
  (TCP 8080), and discovery broadcasts reach the orchestrator (UDP 7099). Without it, only
  `localhost` can use the orchestrator.
: The rule is tied to the program, not to the ports, so it keeps working if you change the ports in
  `orchestrator.toml`.

### Release tool (simrelease)

Installs `bin\simrelease.exe`, a command-line tool that builds and checks release manifests
(the file list with SHA-256 hashes of a simulator software version). It has no shortcut: run it
from a command prompt.

: **Install it on** the build machine or on the central PC, where releases are prepared. Simulator
  PCs do not need it. See [Releases](releases.md) and [simrelease CLI](reference/simrelease.md).

### Documentation (PDF)

Installs `docs\simcontrol-docs.pdf`, the complete manual in one file, and the Start-menu shortcut
*SimControl Documentation*.

: Good for printing and reading on PCs without a browser. Shown only if the setup was built
  with the PDF (`scripts/docs-pdf.sh`).

### Documentation (web pages)

Installs this manual as static web pages in `docs\html\` and the Start-menu shortcut
*SimControl Documentation (web)*, which opens `docs\html\index.html` in the default browser.

: The pages work **without a web server and without network access**: navigation, dark mode and
  search work from disk. The diagrams need internet access to draw. Offline, you see their source
  text (the PDF has them drawn).
: Every upgrade replaces the pages completely, so they always match the installed version.
: Shown only if the setup was built with the pages (`scripts\build-installer.bat` builds them
  when `uv` or `mkdocs` is installed).

### Folder page

The *Destination folder* page sets the program folder (default `C:\Program Files\SimControl`). The
data folder `C:\ProgramData\SimControl` cannot be changed. On an upgrade, the folder of the
existing installation is used.

### Finish page

* **Start the installed programs now**: starts the orchestrator and/or agent as the logged-in
  user, not as administrator, through their shortcuts.
* **Open the configuration folder**: opens `C:\ProgramData\SimControl\configs` to edit the files
  right away.

## Where things go

| Path | |
|---|---|
| `C:\Program Files\SimControl\bin\` | programs, Qt and MSVC runtime DLLs (no VC++ redistributable needed) |
| `C:\Program Files\SimControl\docs\` | PDF manual |
| `C:\ProgramData\SimControl\configs\` | `agent.toml`, `orchestrator.toml`, `base\`, `systems\` |
| `C:\ProgramData\SimControl\logs\`, `data\` | written by the programs |

The programs run as the logged-in user, which cannot write to *Program Files*. Their shortcuts
therefore use `ProgramData\SimControl` as the working directory. Relative paths in the configs
(`logs`, `data`, `configs`) resolve there, and the installer gives the *Users* group write access
to that folder.

**Configuration files are never overwritten.** An upgrade only replaces programs. New example
files are added only where none exists yet. After the first install, edit:

* on the orchestrator PC: `configs\orchestrator.toml` (`[system] id`) and `configs\systems\<id>.toml`
  (machines with their MACs, variables);
* on simulator PCs: nothing, as long as discovery works. Otherwise set `[orchestrator] addresses`.

The finish page can start the programs right away and open the configuration folder.

!!! note "Why at logon and not as a Windows service"
    The agent starts simulator apps with windows (visuals, instructor UI). A Windows service runs
    in session 0, where windows are invisible. Starting at logon of the simulator user puts the
    apps on that user's desktop. Configure Windows auto-logon on the simulator PCs.

## Silent installation (roll-out)

```bat
:: simulator PCs
SimControl-0.1.0-setup.exe /S /AGENT

:: central PC
SimControl-0.1.0-setup.exe /S /ORCHESTRATOR /TOOLS /DOCS /WEBDOCS

:: other folder, no firewall rules, no autostart
SimControl-0.1.0-setup.exe /S /AGENT /NOFIREWALL /NOAUTOSTART /D=D:\SimControl
```

| Option | |
|---|---|
| `/S` | silent, no pages |
| `/AGENT` `/ORCHESTRATOR` `/TOOLS` `/DOCS` `/WEBDOCS` | install exactly these modules (if none is given: the default or the previously installed ones). `/DOCS` is the PDF, `/WEBDOCS` the web pages. A module flag also selects that module's *Start at logon* and *Firewall* options |
| `/NOAUTOSTART` | no Startup shortcuts |
| `/NOFIREWALL` | no firewall rules |
| `/D=path` | install folder; must be the last option |

A silent install stops running SimControl programs and does not start them again. They start at
the next logon, or reboot the PCs with the controller's **Restart** button.

## Uninstall

*Settings → Apps → SimControl*, or `"C:\Program Files\SimControl\uninstall.exe" /S`. It stops the
programs and removes the files, shortcuts and firewall rules. It asks whether to delete
`ProgramData\SimControl` as well; a silent uninstall keeps it.

## Building the installer

On Windows, with Visual Studio 2022, Qt 5.15 or Qt 6 (msvc, 64-bit) and
[NSIS 3](https://nsis.sourceforge.io) installed, run:

```bat
scripts\build-installer.bat C:\Qt\5.15.2\msvc2019_64
```

The argument is the Qt kit; without it `QTDIR` is used. The script does the same as:

```bat
cmake --preset windows-msvc -DCMAKE_PREFIX_PATH=%QTDIR%
cmake --build --preset windows-installer
```

Documentation in the setup:

* **Web pages**: the script builds them first with `mkdocs build` (through
  [uv](https://docs.astral.sh/uv/) if it is installed, otherwise a `mkdocs` on `PATH`). With neither
  installed, the setup has no *Documentation (web pages)* module. By hand: run
  `mkdocs build` before `cmake --preset …`, because the pages are picked up at configure time.
* **PDF**: run `scripts/docs-pdf.sh` (Git Bash, needs Chrome) first.

Result: `build\windows-msvc\SimControl-<version>-setup.exe`. The version comes from `project()` in
the top-level `CMakeLists.txt`.

How it works:

1. Every program and config file belongs to a CMake **install component** (`cmake/Installer.cmake`):
   `agent`, `orchestrator`, `tools`, `docs`, plus `runtime` for the MSVC DLLs. `windeployqt` (Qt 6: the deploy script) runs
   as part of the `agent` and `orchestrator` components.
2. The `installer` target (`cmake/BuildInstaller.cmake`) installs each component into its own folder
   under `build\windows-msvc\installer-stage\`.
3. `makensis` compiles `installer/windows/simcontrol.nsi`. Each module section copies its stage
   folder: programs to *Program Files*, configs to *ProgramData*.

To add a file to a module, give its `install()` rule the right `COMPONENT`. The installer picks it
up without changes to the `.nsi`, as long as it is not under `configs/`.
