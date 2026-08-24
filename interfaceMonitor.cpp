// intfMonitor: per-interface worker process for netMonitor.
//
// Launched by netMonitor as:  intfMonitor <interface> <mode>
//   <mode> is "monitor" (poll sysfs stats + auto-recover a down link) or
//   "sniff" (capture and print live tx/rx packets). See common.h for the
//   command/response strings and mode names both processes agree on.
//
// Normally intfMonitor connects back to netMonitor's UNIX socket and is
// driven by commands from it (runMonitorLoop / runSniffLoop below). Passing
// -s runs the chosen mode standalone instead, printing straight to stdout
// with no socket involved -- useful for debugging one interface by hand:
//   ./intfMonitor eth0 -s            (standalone stats monitoring)
//   ./intfMonitor eth0 sniff -s      (standalone packet sniffing)

#include "common.h"
#include "interfaceStats.h"
#include "linkControl.h"
#include "netUtil.h"
#include "packetSniffer.h"

#include <algorithm>
#include <csignal>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <sys/select.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

// Global so the SIGINT handler (which the OS can invoke at any point in
// main()) can release whichever resources are currently open, regardless of
// which mode we're running in.
InterfaceMonitor MONITOR;
PacketSniffer SNIFFER;

void signalHandler(int signum) {
    if (signum == SIGINT) {
        MONITOR.shutdown();
        SNIFFER.close();
    }
}

// sysfs files InterfaceMonitor reads each cycle in "monitor" mode.
const std::vector<stat_file> STAT_FILES_TO_MONITOR = {
        {"operstate"},
        {"carrier_up_count"},
        {"carrier_down_count"},
        {"statistics/rx_bytes"},
        {"statistics/rx_dropped"},
        {"statistics/rx_errors"},
        {"statistics/rx_packets"},
        {"statistics/tx_bytes"},
        {"statistics/tx_dropped"},
        {"statistics/tx_errors"},
        {"statistics/tx_packets"}
};

// ---------------------------------------------------------------------------
// Standalone (-s) loops: no control socket, just print to stdout until Ctrl+C.
// ---------------------------------------------------------------------------

void runStandaloneMonitor() {
    while (true) {
        MONITOR.readStats();
        sleep(1);
    }
}

void runStandaloneSniff(const std::string& interfaceName) {
    SniffedPacket packet;
    while (true) {
        if (SNIFFER.captureOnePacket(packet)) {
            printSniffedPacket(interfaceName, packet);
        }
    }
}

// ---------------------------------------------------------------------------
// Daemon loops: driven by commands from netMonitor over the control socket `sock`.
// ---------------------------------------------------------------------------

// "monitor" mode's protocol: netMonitor drives a Monitor / Monitoring
// ping-pong once a second. Each cycle, readStats() prints locally, and a
// down link is both reported to netMonitor and auto-recovered via linkControl.
void runMonitorLoop(int sock, const std::string& interfaceName) {
    char buffer[common::bufferSize];
    while (true) {
        ssize_t bytesRead = recv(sock, buffer, sizeof(buffer), 0);
        if (bytesRead <= 0) {
            std::cerr << "ERROR: Failed to read from socket" << std::endl;
            exit(1);
        }
        std::string command(buffer, bytesRead);

        if (command == common::commands::monitor) {
            send(sock, common::response::monitoring, strlen(common::response::monitoring), 0);
            MONITOR.readStats();
            if (!MONITOR.isUp()) {
                send(sock, common::response::linkDown, strlen(common::response::linkDown), 0);
            }

            // Throttle to one cycle per second; netMonitor re-sends "Monitor"
            // as soon as it sees this "Monitoring" reply, which is what keeps
            // the loop going indefinitely.
            sleep(1);
            send(sock, common::response::monitoring, strlen(common::response::monitoring), 0);
        } else if (command == common::commands::shutdown) {
            send(sock, common::response::done, strlen(common::response::done), 0);
            MONITOR.shutdown();
            return;
        } else if (command == common::commands::setLinkUp) {
            linkControl::setLinkState(interfaceName, true);
        }
    }
}

// "sniff" mode's protocol: unlike stats polling, packets can arrive at any
// moment, so we select() on both the raw capture socket and the control
// socket together, reacting to whichever is ready. This prints a packet as
// soon as it's captured while still responding promptly to Shut Down.
void runSniffLoop(int sock, const std::string& interfaceName) {
    int rawFd = SNIFFER.fd();
    int maxFd = std::max(sock, rawFd);

    while (true) {
        fd_set readFdSet;
        FD_ZERO(&readFdSet);
        FD_SET(sock, &readFdSet);
        FD_SET(rawFd, &readFdSet);

        if (select(maxFd + 1, &readFdSet, NULL, NULL, NULL) == -1) {
            std::cerr << "ERROR: select() failed while sniffing" << std::endl;
            exit(1);
        }

        if (FD_ISSET(rawFd, &readFdSet)) {
            SniffedPacket packet;
            if (SNIFFER.captureOnePacket(packet)) {
                printSniffedPacket(interfaceName, packet);
            }
        }

        if (FD_ISSET(sock, &readFdSet)) {
            char buffer[common::bufferSize];
            ssize_t bytesRead = recv(sock, buffer, sizeof(buffer), 0);
            if (bytesRead <= 0) {
                std::cerr << "ERROR: Failed to read from socket" << std::endl;
                return;
            }
            std::string command(buffer, bytesRead);
            if (command == common::commands::shutdown) {
                send(sock, common::response::done, strlen(common::response::done), 0);
                SNIFFER.close();
                return;
            }
            // "Monitor" / "Set Link Up" are meaningless in sniff mode, and
            // netMonitor never sends them to a sniff-mode connection -- so
            // anything else here is unexpected. Ignore it rather than crash.
        }
    }
}

int main(int argc, char** argv) {
    if (argc < 2) {
        std::cerr << "Usage: " << argv[0] << " <interface> [monitor|sniff] [-s]" << std::endl;
        std::cerr << "  monitor : poll interface stats + auto-recover a down link (default)" << std::endl;
        std::cerr << "  sniff   : capture and print live tx/rx packets on the interface" << std::endl;
        std::cerr << "  -s      : run standalone, printing to stdout (no netMonitor socket)" << std::endl;
        exit(1);
    }
    std::string interfaceName = argv[1];

    // Parse the optional mode ("monitor"/"sniff", default "monitor") and the
    // optional standalone (-s) flag from the remaining arguments, in any order.
    std::string mode = common::modes::monitor;
    bool standalone = false;
    for (int i = 2; i < argc; i++) {
        std::string arg = argv[i];
        if (arg == "-s") {
            standalone = true;
        } else if (arg == common::modes::monitor || arg == common::modes::sniff) {
            mode = arg;
        } else {
            std::cerr << "ERROR: Unrecognized argument \"" << arg << "\"" << std::endl;
            exit(1);
        }
    }

    signal(SIGINT, signalHandler);

    if (standalone) {
        if (mode == common::modes::sniff) {
            if (!SNIFFER.init(interfaceName)) {
                exit(1);
            }
            runStandaloneSniff(interfaceName);
        } else {
            if (!MONITOR.init(interfaceName, STAT_FILES_TO_MONITOR)) {
                std::cerr << "ERROR: Failed to initialize interface monitor" << std::endl;
                exit(1);
            }
            runStandaloneMonitor();
        }
        return 0;
    }

    // Daemon mode: connect back to netMonitor's UNIX socket and wait to be driven.
    int sock = socket(AF_UNIX, SOCK_STREAM, 0);
    if (sock == -1) {
        std::cerr << "ERROR: Failed to create socket" << std::endl;
        exit(1);
    }

    struct sockaddr_un addr;
    addr.sun_family = AF_UNIX;
    strcpy(addr.sun_path, common::netMonitorSocketPath);
    if (connect(sock, (struct sockaddr *) &addr, sizeof(addr)) == -1) {
        std::cerr << "ERROR: Failed to connect to socket: " << addr.sun_path << std::endl;
        exit(1);
    }
    std::cout << " |-- IntfMonitor - " << interfaceName << " (PID " << getpid()
              << ", mode=" << mode << ") : Connected to socket: " << addr.sun_path << std::endl;

    bool initOk = (mode == common::modes::sniff)
                  ? SNIFFER.init(interfaceName)
                  : MONITOR.init(interfaceName, STAT_FILES_TO_MONITOR);

    if (!initOk) {
        // Distinguish "no such interface" from "interface exists but this
        // mode couldn't start" (e.g. sniffing without CAP_NET_RAW), so
        // netMonitor can report something more useful than a generic failure.
        const char* reason = netUtil::interfaceExists(interfaceName)
                              ? common::response::initFailed
                              : common::response::invalidInterface;
        send(sock, reason, strlen(reason), 0);
        close(sock);
        exit(1);
    }

    send(sock, common::response::ready, strlen(common::response::ready), 0);

    if (mode == common::modes::sniff) {
        runSniffLoop(sock, interfaceName);
    } else {
        runMonitorLoop(sock, interfaceName);
    }

    close(sock);
    return 0;
}
