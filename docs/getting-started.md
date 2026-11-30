# Getting started

## Requirements

| | |
|---|---|
| CMake | 3.25 or newer |
| Compiler | C++20: MSVC 2022, Clang 15+, GCC 12+ |
| Qt | 5.15 or 6.x (Widgets) – only for the tray icon. Set `QTDIR` (or `CMAKE_PREFIX_PATH`) to the Qt kit. |
| Internet | At the first configure: all other libraries (toml++, spdlog, CLI11, IXWebSocket, cpp-httplib, nlohmann/json, GoogleTest, Bootstrap) are downloaded by CMake `FetchContent`. Running the system needs no internet. |

## Build and test

=== "macOS / Linux"

    ```bash
    cmake --preset debug
    cmake --build --preset debug
    ctest --preset debug
    ```

=== "Windows (Visual Studio 2022)"

    ```powershell
    cmake --preset windows-msvc
    cmake --build --preset windows-debug
    ctest --preset windows-debug
    ```

Binaries end up in `build/debug/apps/…` (`build/windows-msvc/apps/…/Debug` on Windows):

| Binary | |
|---|---|
| `apps/orchestrator/simorchestrator` | central service |
| `apps/client/simclient` | agent |
| `apps/simrelease/simrelease` | release tool |
| `tests/fake_sim_app` | stand-in simulation app used by the dev profiles and tests |

## Run a local system

The dev configuration runs everything on one PC: one orchestrator and **two agents** that play the
machines `DEV-A` and `DEV-B`. The dev profiles start `fake_sim_app`, so no simulator software is needed.

=== "VS Code"

    *Run and Debug* → **Orchestrator + Client** (or **Orchestrator + Client + Controller**, which also
    opens the browser). The compound first kills leftovers of earlier runs, builds once, then starts
    the three programs under the debugger.

    Without a debugger: *Terminal → Run Task*, then **run dev (no debugger)**.

=== "Terminal"

    ```bash
    build/debug/apps/orchestrator/simorchestrator --config configs/dev/orchestrator.toml &
    build/debug/apps/client/simclient --config configs/dev/agent.toml &
    build/debug/apps/client/simclient --config configs/dev/agent-b.toml &
    ```

    Add `--headless` to run without tray icons.

Then open **<http://localhost:18080/>**.

| Dev port | What |
|---|---|
| 17000 | agent WebSocket API (7000 in production; macOS AirPlay occupies 7000) |
| 18080 | controller web app + HTTP API (8080 in production) |
| 17098 / 17097 | local status pages of agent A / B |
| UDP 7099 | discovery |

## A first session

1. In the controller pick **solo_a** and press **Start**. `server_a` starts on DEV-A, then `visual_a`.
2. Pick station **trainer_b** in the navbar, choose **solo_b**, **Start**: it runs in parallel, on DEV-B.
3. Try **demo**: it needs both machines and is refused while solo_a / solo_b run – the profile panel
   says which station holds which machine.
4. Select DEV-A in *Machines* and press **Restart**: refused while it is in a session, unless you tick
   *force*. The dev agents have `[power] simulate = true`, so your PC stays on.
5. **crash_test** shows a failing start (an app crashes during startup → everything is stopped);
   **stubborn** an app that ignores the stop request and is killed after its timeout.

The apps' console output goes to `build/dev-data/client-logs/apps/<app>.log`
(`client-b-logs` for agent B); the orchestrator log is at `build/dev-data/orchestrator/logs/`.

## Build this documentation

```bash
python3 -m venv .venv-docs && . .venv-docs/bin/activate
pip install -r docs/requirements.txt
mkdocs serve          # live preview on http://127.0.0.1:8000
mkdocs build          # static site in build/site/
```
