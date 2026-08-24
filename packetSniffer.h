#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

// One captured packet's extracted fields, as needed by intfMonitor's "sniff"
// mode: direction (tx/rx), link-layer protocol type, size, and source /
// destination MAC addresses.
struct SniffedPacket {
    bool isOutgoing = false;   // true = we sent it (TX), false = we received it (RX)
    uint16_t etherType = 0;    // raw EtherType field from the Ethernet header
    size_t sizeBytes = 0;      // number of bytes captured for this frame
    unsigned char srcMac[6] = {};
    unsigned char dstMac[6] = {};
};

// Human-readable name for a well-known EtherType (IPv4, ARP, IPv6, ...), or
// "Unknown (0xXXXX)" for anything else.
std::string etherTypeName(uint16_t etherType);

// Formats a 6-byte MAC address as "aa:bb:cc:dd:ee:ff".
std::string macToString(const unsigned char mac[6]);

// Captures raw Ethernet frames (both tx and rx) on one interface via an
// AF_PACKET socket, and extracts the fields intfMonitor's "sniff" mode
// reports. This is intfMonitor's alternative to InterfaceMonitor's periodic
// stats polling (see interfaceStats.h): instead of sampling counters once a
// second, it looks at every frame as it crosses the interface.
class PacketSniffer {
    int rawSocket = -1;

public:
    // Opens and binds an AF_PACKET/SOCK_RAW socket to ifName, capturing all
    // traffic on it, including locally-generated (outgoing) frames. Returns
    // false if the interface doesn't exist, or the socket couldn't be
    // opened/bound -- raw packet capture requires root or the CAP_NET_RAW
    // capability, so a permission error here is expected when running
    // unprivileged.
    bool init(const std::string& ifName);

    // The raw socket's fd, so callers can select()/poll() it alongside the
    // control socket to netMonitor rather than blocking on it alone.
    int fd() const { return rawSocket; }

    // Blocks until one frame is available, then reads and parses it into
    // `out`. Returns false on a read error or a frame too short to hold an
    // Ethernet header.
    bool captureOnePacket(SniffedPacket& out);

    // Closes the raw socket. Safe to call more than once, or before init().
    void close();
};

// Prints one captured packet's fields to stdout as a single readable line,
// prefixed with the interface it came from.
void printSniffedPacket(const std::string& interfaceName, const SniffedPacket& packet);
