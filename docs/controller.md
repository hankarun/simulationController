# Controller web app

The controller is the instructor's view: open `http://<orchestrator>:8080/` in any browser. It is
compiled into `simorchestrator` together with Bootstrap and its icon font, so it works on networks
without internet. The light/dark theme follows the operating system.

## Layout

| Area | Contents |
|---|---|
| Navbar | system ID, **station** selector, live indicator (green = event stream connected) |
| Start a session | profile dropdown (filtered by the station), description, the apps by step, which machines are busy and why, **Start**, **Reload** |
| Sessions | one card per session: state, progress over the steps, every app with machine, state, PID and message, **Stop** |
| Machines | every machine of the system: online/offline, agent host and address, session using it, app count, last power action; checkboxes + **Wake / Restart / Shut down** |
| Unassigned agents | connected agents that match no machine, with the reason; only shown when there are any |
| Orchestrator log | the last log lines, collapsed by default |

### Stations

A *station* is a trainer position (`trainer_a`, `trainer_b`, …), taken from the `station` field of
the profiles. Selecting a station:

* shows only that station's profiles in the dropdown, plus profiles without a station;
* shows only that station's sessions;
* is sent with **Start** as the session's station.

*All stations* shows everything. The choice is kept in the browser (`localStorage`).

### Starting and stopping

**Start** sends `POST /api/sessions`. If the session cannot start, a red toast shows the reason,
for example *"A1 is in use by session 3f2a (trainer_a)"*. While starting, the progress bar moves
step by step and each app changes STARTING → READY. **Stop** stops in reverse step order.
Finished sessions stay visible, greyed out. The *Show finished* switch hides them.

### Power

Select machines and press a button. A confirmation dialog lists them. If some are in a running
session, the dialog warns and offers *force*. Forcing stops that session first. See [Power](power.md).

## Live updates

The page opens `/api/events` (server-sent events) and redraws from each full status it receives.
If the connection drops, the live dot turns red and the browser reconnects on its own. The page
keeps its own UI state across redraws: selected machines, expanded log, chosen profile.

## Files

| File | |
|---|---|
| `apps/orchestrator/web/index.html` | page structure |
| `apps/orchestrator/web/app.js` | rendering and actions, no framework |
| `apps/orchestrator/web/app.css` | small additions to Bootstrap |
| `cmake/EmbedFiles.cmake` | turns the files into byte arrays (`web_assets.cpp`) at build time |

After changing a web file, rebuild `simorchestrator`. The files are embedded, not read from disk.

## Building your own client

Your trainer application can do everything the page does through the
[HTTP API](reference/http-api.md): read `/api/status`, subscribe to `/api/events`, start and stop
sessions, and send power actions. Agents and the session logic stay unchanged.
