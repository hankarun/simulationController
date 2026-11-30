# SimControl

Starts, watches and stops the software of a distributed simulator (servers, trainer stations,
multi-PC driver units) from one place, and controls the PCs themselves (wake, restart, shut down).

| Component | |
|---|---|
| **simorchestrator** | central service: machines, session profiles, parallel sessions, power control, controller web app + HTTP API |
| **simclient** | agent on every simulator PC: launches and supervises apps, reports state, tray icon |
| **simrelease** | release manifests (files + SHA-256), patches, install checks |

## Documentation

Full documentation is in [`docs/`](docs/index.md) and reads directly on GitHub:

- [Overview](docs/index.md) · [Getting started](docs/getting-started.md) · [Windows installer](docs/installer.md)
- Concepts: [Architecture](docs/architecture.md) · [Communication](docs/communication.md) ·
  [Sessions](docs/sessions.md) · [Agent](docs/agent.md) · [Controller](docs/controller.md) ·
  [Power](docs/power.md) · [Releases](docs/releases.md)
- Reference: [Configuration](docs/reference/configuration.md) · [Agent protocol](docs/reference/protocol.md) ·
  [HTTP API](docs/reference/http-api.md) · [Release manifest](docs/reference/release-manifest.md) ·
  [simrelease CLI](docs/reference/simrelease.md)
- [Development](docs/development.md) · [Troubleshooting](docs/troubleshooting.md)

As a website or a single PDF (MkDocs):

```bash
pip install -r docs/requirements.txt
mkdocs serve              # http://127.0.0.1:8000
scripts/docs-pdf.sh       # build/simcontrol-docs.pdf
```

## Quick start

```bash
cmake --preset debug && cmake --build --preset debug && ctest --preset debug

build/debug/apps/orchestrator/simorchestrator --config configs/dev/orchestrator.toml &
build/debug/apps/client/simclient --config configs/dev/agent.toml &
build/debug/apps/client/simclient --config configs/dev/agent-b.toml &
# controller: http://localhost:18080/
```

Requirements: CMake 3.25+, a C++20 compiler, Qt 5.15 or Qt 6 (tray icon only). Everything else is
fetched by CMake. Details in [Getting started](docs/getting-started.md).
