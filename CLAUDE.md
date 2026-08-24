# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

A small C++17 network monitor for UNIX systems. It watches Linux `/sys/class/net/<iface>` stat files for one or more interfaces, prints periodic stats, auto-recovers a link that goes down (by calling `SIOCSIFFLAGS` via ioctl), and can alternatively sniff live tx/rx packets on an interface via a raw `AF_PACKET` socket. It builds two executables that communicate over a UNIX domain socket:

- **`netMonitor`** (`networkMonitor.cpp`) — the user-facing parent process. Prompts interactively for interface names/count and, per interface, a mode (`monitor` or `sniff`), `fork()`+`execvp()`s one `intfMonitor` child per interface, and multiplexes their sockets with `select()`.
- **`intfMonitor`** — the per-interface worker. Not meant to be run directly (except via its `-s` standalone debug mode). Split across several files by responsibility rather than one big source file:
  - `interfaceMonitor.cpp` — entry point (`main`), argv/mode parsing, the control-socket connection to `netMonitor`, the SIGINT handler, and the two daemon loops (`runMonitorLoop`, `runSniffLoop`) that dispatch based on mode.
  - `interfaceStats.h`/`.cpp` — the `InterfaceMonitor` class: opens/re-reads the sysfs stat file descriptors for `monitor` mode.
  - `packetSniffer.h`/`.cpp` — the `PacketSniffer` class: opens/binds the raw socket and parses captured frames for `sniff` mode.
  - `linkControl.h`/`.cpp` — `setLinkState()`, the `ioctl(SIOCSIFFLAGS)` link-recovery call used by `monitor` mode.
  - `netUtil.h`/`.cpp` — `netUtil::interfaceExists()`, the shared `/sys/class/net/<iface>` existence check both modes' `init()` use.

## Build

```
make            # cleans, then builds bin/intfMonitor and bin/netMonitor
make DEBUG=1    # same, with -g -DDEBUG (enables extra stderr/stdout tracing in networkMonitor.cpp)
make clean      # removes both binaries from ./bin
```

There is no test suite, linter, or CI config in this repo.

## Running

Run `netMonitor`; it will prompt for how many interfaces to monitor, then for each one its name (or its number from the printed `/sys/class/net` list) and its mode (`1`=monitor stats, `2`=sniff packets), then fork one `intfMonitor` per interface:

```
./bin/netMonitor
```

`intfMonitor` also supports a standalone debug mode that bypasses the socket protocol and just prints to stdout in a loop — pass `sniff` to debug packet capture instead of stats:

```
./bin/intfMonitor <interface> -s          # standalone stats monitoring
./bin/intfMonitor <interface> sniff -s    # standalone packet sniffing
```

Packet sniffing opens a raw `AF_PACKET` socket, which needs root or `CAP_NET_RAW` — without it, `intfMonitor` reports the failure (`common::response::initFailed` in daemon mode) rather than silently doing nothing.

## Architecture: the IPC protocol

All shared constants (socket path, command strings, response strings, mode names) live in `common.h` under the `common` namespace — **always update both processes together** when touching this protocol, since they only agree on behavior via these string constants.

- Socket path: `/tmp/netm0n.sock` (`common::netMonitorSocketPath`), a `SOCK_STREAM` UNIX domain socket. `netMonitor` binds/listens; each `intfMonitor` connects.
- Mode selection happens *before* the socket protocol: `netMonitor` passes each interface's chosen mode (`common::modes::monitor` or `common::modes::sniff`) as an `execvp()` argv, not over the socket — see `forkAndExecInterfaceMonitors()` and `interfaceMonitor.cpp`'s `main()` argv parsing. The two modes then follow different steady-state protocols below, chosen once at process start and fixed for that `intfMonitor`'s lifetime.
- Handshake (both modes): on connect, `intfMonitor` runs the chosen mode's `init()` (`InterfaceMonitor::init` or `PacketSniffer::init`) and sends `common::response::ready`, or on failure `common::response::invalidInterface` (interface doesn't exist under `/sys/class/net`) or `common::response::initFailed` (interface exists but the mode couldn't start — e.g. `sniff` without root/`CAP_NET_RAW`). `netMonitor` accepts one connection per configured interface in that order and adds successful ones to its `select()` fd set.
- Steady-state loop for `monitor` mode (`runMonitorLoop`, driven by `netMonitor`):
  1. `netMonitor` writes `common::commands::monitor` (skipped entirely for `sniff`-mode connections).
  2. `intfMonitor` replies `common::response::monitoring`, calls `readStats()` (prints current stats to its own stdout), checks `isUp()`, and replies `common::response::linkDown` if the link is down.
  3. `intfMonitor` sleeps 1s, then sends `common::response::monitoring` again.
  4. On seeing `monitoring`, `netMonitor` immediately re-sends `monitor` — this is what keeps the per-interface loop going indefinitely (there's no timer on the `netMonitor` side, it's purely response-driven).
  5. On seeing `linkDown`, `netMonitor` logs it and sends `common::commands::setLinkUp`, which makes `intfMonitor` call `linkControl::setLinkState()` to force the interface's `IFF_UP` flag via `ioctl(SIOCSIFFLAGS)`.
- Steady-state loop for `sniff` mode (`runSniffLoop`): unlike `monitor`, packets can arrive at any time, so `intfMonitor` `select()`s on the raw capture socket and the control socket together instead of being polled — it never sends `monitoring`/`linkDown`, and `netMonitor` never sends it `monitor`/`setLinkUp`. Each captured frame is parsed (direction from `sockaddr_ll.sll_pkttype == PACKET_OUTGOING`, EtherType/size/src+dst MAC from the Ethernet header) and printed straight to `intfMonitor`'s own stdout via `printSniffedPacket()`.
- Shutdown (both modes): `SIGINT` on `netMonitor` writes `common::commands::shutdown` to every connected interface socket, closes it, and also sends `SIGINT` directly to each `intfMonitor` child PID as a fallback. Each `intfMonitor` replies `common::response::done`, releases its mode's resources (`InterfaceMonitor::shutdown()` closes stat fds; `PacketSniffer::close()` closes the raw socket), and exits.

## Notes for changes in this codebase

- `intfMonitor` is launched by `netMonitor` via `execvp()` in `forkAndExecInterfaceMonitors()` (networkMonitor.cpp) using a path resolved from `/proc/self/exe`, so it finds `intfMonitor` next to the running `netMonitor` binary regardless of the caller's working directory — don't reintroduce a relative `"./intfMonitor"` path here, since that only works when launched from inside `./bin/`.
- On startup, `netMonitor` lists everything under `/sys/class/net` and lets the user pick each interface by name or by its number in that list (`listAvailableInterfaces()` / `promptForInterface()`), then its mode (`promptForMode()`), re-prompting on invalid input rather than passing something unchecked to `intfMonitor`. Each interface's mode is tracked in its `interfaceConnection::mode` entry in `INTERFACE_CONNECTIONS`.
- Stat files monitored per interface in `monitor` mode (see `STAT_FILES_TO_MONITOR` in `interfaceMonitor.cpp`): `operstate`, `carrier_up_count`, `carrier_down_count`, and the `statistics/{rx,tx}_{bytes,dropped,errors,packets}` files under `/sys/class/net/<iface>/`. Add/remove entries there to change what's tracked/printed.
- `sniff` mode's Ethernet parsing (`packetSniffer.cpp`) reads a raw `ether_header` directly out of the captured frame buffer — it assumes standard Ethernet II framing (14-byte header: 6-byte dst MAC, 6-byte src MAC, 2-byte EtherType) and doesn't handle 802.1Q VLAN tags shifting that layout (a tagged frame's real EtherType sits 4 bytes later); `etherTypeName()` just labels a VLAN-tagged frame's outer EtherType (`0x8100`) without unwrapping it.
- `netMonitor`'s `select()` loop and its `INTERFACE_CONNECTIONS` vector are indexed in parallel with the order interfaces were entered at the prompt — keep index correspondence in mind when editing connection setup/teardown.
