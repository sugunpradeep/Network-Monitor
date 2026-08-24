#pragma once

#include <string>
#include <vector>
#include <iostream>

// One /sys/class/net/<iface>/... file this program keeps open and re-reads
// every monitoring cycle (e.g. "operstate", "statistics/rx_bytes", ...).
struct stat_file {
    std::string name;
    int fd = -1;
    std::string content = "";
};

// Reads the sysfs stat files for a single network interface and prints them
// periodically. This is intfMonitor's "monitor" mode (see packetSniffer.h
// for the alternative "sniff" mode).
class InterfaceMonitor {
    std::string interfaceName;
    std::vector<stat_file> statFiles;

public:
    // Opens a file descriptor for every entry in filesToMonitor, under
    // /sys/class/net/<ifName>/. Returns false (without throwing) if the
    // interface doesn't exist or any stat file fails to open.
    bool init(std::string ifName, std::vector<stat_file> filesToMonitor);

    // Closes every open stat file descriptor. Safe to call more than once.
    void shutdown();

    // Re-reads every stat file and prints the current values to stdout.
    void readStats();

    // Returns true if the interface's operstate is "up".
    bool isUp();

    friend std::ostream& operator<<(std::ostream& os, const InterfaceMonitor& monitor);
};
