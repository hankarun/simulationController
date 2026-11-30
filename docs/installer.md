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
| **Documentation (PDF)** | on | this manual; only present if the PDF was built first |

Selecting a module selects its options, and unselecting it removes them. When you run a newer
setup on a PC that already has SimControl, the page starts with the **modules installed before**.
Modules you unselect during an upgrade are removed.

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
SimControl-0.1.0-setup.exe /S /ORCHESTRATOR /TOOLS /DOCS

:: other folder, no firewall rules, no autostart
SimControl-0.1.0-setup.exe /S /AGENT /NOFIREWALL /NOAUTOSTART /D=D:\SimControl
```

| Option | |
|---|---|
| `/S` | silent, no pages |
| `/AGENT` `/ORCHESTRATOR` `/TOOLS` `/DOCS` | install exactly these modules (if none is given: the default or the previously installed ones) |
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

To put the PDF manual in the setup, run `scripts/docs-pdf.sh` (Git Bash) first.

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
