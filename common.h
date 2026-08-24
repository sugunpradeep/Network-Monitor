#pragma once

#include <string>

// Constants shared between netMonitor and intfMonitor. They only agree on
// how to talk to each other through these strings/values -- if you change
// one side's use of them, update the other side too.
namespace common {
    const char* const netMonitorSocketPath = "/tmp/netm0n.sock";
    const int bufferSize = 1024;

    // Commands netMonitor sends to an intfMonitor over their control socket.
    namespace commands {
        const char* const shutdown = "Shut Down";
        const char* const monitor = "Monitor";
        const char* const setLinkUp = "Set Link Up";
    }

    // Responses an intfMonitor sends back to netMonitor over their control socket.
    namespace response {
        const char* const ready = "Ready";
        const char* const done = "Done";
        const char* const monitoring = "Monitoring";
        const char* const linkDown = "Link Down";
        const char* const invalidInterface = "Invalid Interface";
        // The interface exists, but the requested mode failed to start (e.g.
        // packet sniffing needs root / CAP_NET_RAW). Distinct from
        // invalidInterface so netMonitor can report a more useful reason.
        const char* const initFailed = "Init Failed";
    }

    // The operating modes intfMonitor can run in. netMonitor asks the user to
    // pick one per interface, then passes it as a command-line argument when
    // it forks+execs intfMonitor (see networkMonitor.cpp's
    // forkAndExecInterfaceMonitors and interfaceMonitor.cpp's main()).
    namespace modes {
        const char* const monitor = "monitor"; // poll stats + auto-recover a down link (default)
        const char* const sniff = "sniff";     // capture and print live tx/rx packets
    }
}
