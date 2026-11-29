#pragma once

namespace simcore {

// Installs SIGINT/SIGTERM handlers and blocks until one arrives or requestShutdown() is called.
void waitForShutdownSignal();

// Unblocks waitForShutdownSignal() (e.g. "Quit" chosen in the tray menu).
void requestShutdown();

} // namespace simcore
