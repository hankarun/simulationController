# Development

## Repository layout

```text
apps/
  client/            simclient     core/ (testable logic) + src/main.cpp (tray, CLI)
  orchestrator/      simorchestrator  core/ + web/ (embedded controller) + src/
  simrelease/        release CLI
libs/
  simcore/           shared library: config, sessions, protocol, discovery, netinfo, logging, release, sha256
  simtray/           tray icon (Qt) – the only Qt dependency
cmake/               Dependencies.cmake (FetchContent), EmbedFiles.cmake, Installer.cmake
installer/windows/   NSIS script for the Windows setup
configs/             production examples + dev/ configs for local runs
docs/                this documentation (MkDocs)
tests/               GoogleTest suites + fake_sim_app
```

Each app is split into a `*_core` static library and a thin executable, so tests link the real
logic without tray or CLI code.

## Dependencies

All are fetched by `cmake/Dependencies.cmake` at configure time. Qt is the only one you install.

| Library | Used for |
|---|---|
| toml++ | config files |
| nlohmann/json | protocol, HTTP API, manifests |
| spdlog | logging |
| CLI11 | command lines |
| IXWebSocket | agent ↔ orchestrator WebSocket |
| cpp-httplib | web server, status page |
| GoogleTest | tests |
| Bootstrap 5.3 + icons | controller UI (embedded) |
| Qt 5.15 / Qt 6 Widgets | tray icon |

## Tests

```bash
ctest --preset debug                 # all
ctest --preset debug -R Session      # by name
```

| Suite | Covers |
|---|---|
| `simcore_tests` | protocol encode/decode, profile parsing, layering, steps, variables, release format/store/diff; also loads every file in `configs/` (`RepositoryConfigsAreValid`) |
| `client_tests` | ProcessManager against `fake_sim_app`: readiness, crash, stop, kill after timeout, stale instances |
| `orchestrator_tests` | SessionRunner / SessionManager with fake agents: order, failure policies, offline machines, reservations |

### fake_sim_app

A stand-in simulator used by the tests and the dev profiles:

| Option | |
|---|---|
| `--name X` | printed in its output |
| `--run-for S` | exit after S seconds (default: run until stopped) |
| `--exit-code N` | exit code when `--run-for` expires |
| `--startup-delay S` | wait before opening the port |
| `--port P` | listen on TCP P (for `tcp_port` readiness) |
| `--ignore-term` | ignore SIGTERM / WM_CLOSE, to test the kill path |

## Dev configuration

`configs/dev/` runs a whole system on one PC with high ports (17000 / 18080), so it does not
collide with a real orchestrator. `configs/systems/dev.toml` defines the machines `DEV-A` and
`DEV-B` and profiles that start `fake_sim_app`:

| Profile | Shows |
|---|---|
| `demo` | both machines, dependencies across machines |
| `solo_a` / `solo_b` | parallel sessions on separate machines |
| `crash_test` | an app crashing during start → stop_all |
| `stubborn` | an app ignoring the stop request → killed after the timeout |

## VS Code

Install the recommended extensions (VS Code offers them when the folder is opened): **CodeLLDB**
(`vadimcn.vscode-lldb`) is the debugger on macOS / Linux. The Visual Studio debugger is used on
Windows.

| Configuration | |
|---|---|
| Orchestrator / Client / Client B / Controller (web) | single programs |
| **Orchestrator + Client** | compound; first runs the *prepare dev* task: kill leftovers, build |
| Task *run dev (no debugger)* | starts all three in a terminal |

## Coding notes

* C++20. Platform code lives in separate files
  (`process_posix.cpp` / `process_win.cpp`) chosen by CMake.
* The protocol structs in `protocol.h` are the single definition of the wire format; add a field
  there and to `encode` / `decode`, with a default so old peers still work.
* Do not hold `OrchestratorService::mutex_` while calling into `SessionManager`. See
  [Architecture](architecture.md#threads).
* Web assets are embedded at build time. Edit `apps/orchestrator/web/*` and rebuild.

## Documentation

```bash
pip install -r docs/requirements.txt
mkdocs serve                 # http://127.0.0.1:8000, reloads on save
mkdocs build                 # build/site/
scripts/docs-pdf.sh          # build/simcontrol-docs.pdf, all pages in one file
```
