#pragma once

#include <string>

// Small helpers shared by intfMonitor's different modes (stats reading in
// interfaceStats.*, packet sniffing in packetSniffer.*).
namespace netUtil {
    // Returns true if <interfaceName> exists as a network interface on this
    // system, i.e. /sys/class/net/<interfaceName> exists.
    bool interfaceExists(const std::string& interfaceName);
}
