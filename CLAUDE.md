# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

A small C++17 network monitor for UNIX systems. It watches Linux `/sys/class/net/<iface>` stat files for one or more interfaces, prints periodic stats, and auto-recovers a link that goes down (by calling `SIOCSIFFLAGS` via ioctl). It builds two executables that communicate over a UNIX domain socket:

- **`netMonitor`** (`networkMonitor.cpp`) — the user-facing parent process. Prompts interactively for interface names/count, `fork()`+`execvp()`s one `intfMonitor` child per interface, and multiplexes their sockets with `select()`.
- **`intfMonitor`** (`interfaceMonitor.cpp`) — the per-interface worker. Not meant to be run directly (except via its `-s` standalone debug mode). Opens file descriptors under `/sys/class/net/<iface>/` and re-reads them each cycle.

## Build

```
make            # cleans, then builds bin/intfMonitor and bin/netMonitor
make DEBUG=1    # same, with -g -DDEBUG (enables extra stderr/stdout tracing in networkMonitor.cpp)
make clean      # removes both binaries from ./bin
```

There is no test suite, linter, or CI config in this repo.

## Running

Run `netMonitor`; it will prompt for how many interfaces to monitor and their names, then fork one `intfMonitor` per interface:

```
./bin/netMonitor
```

`intfMonitor` also supports a standalone debug mode that bypasses the socket protocol and just prints stats to stdout in a loop:

```
./bin/intfMonitor <interface> -s
```

## Architecture: the IPC protocol

All shared constants (socket path, command strings, response strings) live in `common.h` under the `common` namespace — **always update both processes together** when touching this protocol, since they only agree on behavior via these string constants.

- Socket path: `/tmp/netm0n.sock` (`common::netMonitorSocketPath`), a `SOCK_STREAM` UNIX domain socket. `netMonitor` binds/listens; each `intfMonitor` connects.
- Handshake: on connect, `intfMonitor` initializes its stat file descriptors and sends `"Ready"` (or `common::response::invalidInterface` if the interface doesn't exist under `/sys/class/net`). `netMonitor` accepts one connection per configured interface in that order and adds successful ones to its `select()` fd set.
- Steady-state loop (per interface, driven by `netMonitor`):
  1. `netMonitor` writes `common::commands::monitor`.
  2. `intfMonitor` replies `common::response::monitoring`, calls `readStats()` (prints current stats to its own stdout), checks `isUp()`, and replies `common::response::linkDown` if the link is down.
  3. `intfMonitor` sleeps 1s, then sends `common::response::monitoring` again.
  4. On seeing `monitoring`, `netMonitor` immediately re-sends `monitor` — this is what keeps the per-interface loop going indefinitely (there's no timer on the `netMonitor` side, it's purely response-driven).
  5. On seeing `linkDown`, `netMonitor` logs it and sends `common::commands::setLinkUp`, which makes `intfMonitor` call `setLinkState()` to force the interface's `IFF_UP` flag via `ioctl(SIOCSIFFLAGS)`.
- Shutdown: `SIGINT` on `netMonitor` writes `common::commands::shutdown` to every connected interface socket, closes it, and also sends `SIGINT` directly to each `intfMonitor` child PID as a fallback. Each `intfMonitor` replies `common::response::done`, closes its stat file descriptors (`InterfaceMonitor::shutdown()`), and exits.

## Notes for changes in this codebase

- `intfMonitor` is launched by `netMonitor` via `execvp("./intfMonitor", ...)` (interfaceMonitor.cpp:25) — this is a relative path, so `netMonitor` must be run from `./bin/` (or wherever `intfMonitor` sits alongside it) for the fork/exec to succeed.
- Stat files monitored per interface (see `filesToMonitor` in `interfaceMonitor.cpp`): `operstate`, `carrier_up_count`, `carrier_down_count`, and the `statistics/{rx,tx}_{bytes,dropped,errors,packets}` files under `/sys/class/net/<iface>/`. Add/remove entries there to change what's tracked/printed.
- `netMonitor`'s `select()` loop and its `INTERFACE_CONNECTIONS` vector are indexed in parallel with the order interfaces were entered at the prompt — keep index correspondence in mind when editing connection setup/teardown.
