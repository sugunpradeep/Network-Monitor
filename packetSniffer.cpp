#include "packetSniffer.h"
#include "netUtil.h"

#include <arpa/inet.h>
#include <cerrno>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <net/ethernet.h>
#include <net/if.h>
#include <netpacket/packet.h>
#include <sys/socket.h>
#include <unistd.h>

namespace {
    // AF_PACKET protocol number meaning "capture every EtherType" (don't
    // filter down to just IP, or just ARP, etc). Defined by hand instead of
    // pulling in <linux/if_ether.h>, whose macros can clash with the glibc
    // headers above -- it's one well-known constant, 0x0003.
    constexpr uint16_t ETH_P_ALL_PROTOCOL = 0x0003;
}

std::string etherTypeName(uint16_t etherType) {
    switch (etherType) {
        case ETHERTYPE_IP:   return "IPv4";
        case ETHERTYPE_ARP:  return "ARP";
        case ETHERTYPE_IPV6: return "IPv6";
        case 0x8100:         return "VLAN (802.1Q)";
        default: {
            char buf[16];
            std::snprintf(buf, sizeof(buf), "0x%04x", etherType);
            return std::string("Unknown (") + buf + ")";
        }
    }
}

std::string macToString(const unsigned char mac[6]) {
    char buf[18];
    std::snprintf(buf, sizeof(buf), "%02x:%02x:%02x:%02x:%02x:%02x",
                  mac[0], mac[1], mac[2], mac[3], mac[4], mac[5]);
    return std::string(buf);
}

bool PacketSniffer::init(const std::string& ifName) {
    if (!netUtil::interfaceExists(ifName)) {
        std::cerr << "ERROR: Interface " << ifName << " does not exist" << std::endl;
        return false;
    }

    // AF_PACKET + SOCK_RAW gives us whole Ethernet frames, header included.
    // ETH_P_ALL_PROTOCOL means "every protocol", so IPv4/IPv6/ARP/etc frames
    // are all captured, not just one kind.
    rawSocket = socket(AF_PACKET, SOCK_RAW, htons(ETH_P_ALL_PROTOCOL));
    if (rawSocket < 0) {
        std::cerr << "ERROR: Failed to open raw socket for sniffing on " << ifName << ": "
                   << strerror(errno) << " (packet capture requires root or CAP_NET_RAW)" << std::endl;
        return false;
    }

    unsigned int ifIndex = if_nametoindex(ifName.c_str());
    if (ifIndex == 0) {
        std::cerr << "ERROR: Failed to resolve interface index for " << ifName << std::endl;
        close();
        return false;
    }

    // Bind the raw socket to this specific interface only, so we don't also
    // capture traffic from every other interface on the system.
    struct sockaddr_ll bindAddr;
    memset(&bindAddr, 0, sizeof(bindAddr));
    bindAddr.sll_family = AF_PACKET;
    bindAddr.sll_protocol = htons(ETH_P_ALL_PROTOCOL);
    bindAddr.sll_ifindex = static_cast<int>(ifIndex);

    if (bind(rawSocket, reinterpret_cast<struct sockaddr*>(&bindAddr), sizeof(bindAddr)) < 0) {
        std::cerr << "ERROR: Failed to bind raw socket to " << ifName << ": " << strerror(errno) << std::endl;
        close();
        return false;
    }

    return true;
}

bool PacketSniffer::captureOnePacket(SniffedPacket& out) {
    // Room for a full Ethernet frame; larger than any standard MTU + header.
    unsigned char buffer[65536];

    struct sockaddr_ll fromAddr;
    socklen_t fromLen = sizeof(fromAddr);

    ssize_t bytesRead = recvfrom(rawSocket, buffer, sizeof(buffer), 0,
                                  reinterpret_cast<struct sockaddr*>(&fromAddr), &fromLen);
    if (bytesRead < static_cast<ssize_t>(sizeof(struct ether_header))) {
        // Read error, or a frame too short to even hold an Ethernet header.
        return false;
    }

    // PACKET_OUTGOING marks frames the kernel captured on their way OUT of
    // this host, i.e. ones we transmitted. Every other pkttype value
    // (PACKET_HOST, PACKET_BROADCAST, PACKET_MULTICAST, PACKET_OTHERHOST) is
    // traffic that arrived off the wire -- received.
    out.isOutgoing = (fromAddr.sll_pkttype == PACKET_OUTGOING);
    out.sizeBytes = static_cast<size_t>(bytesRead);

    const struct ether_header* eth = reinterpret_cast<const struct ether_header*>(buffer);
    out.etherType = ntohs(eth->ether_type);
    memcpy(out.srcMac, eth->ether_shost, sizeof(out.srcMac));
    memcpy(out.dstMac, eth->ether_dhost, sizeof(out.dstMac));

    return true;
}

void PacketSniffer::close() {
    if (rawSocket != -1) {
        ::close(rawSocket);
        rawSocket = -1;
    }
}

void printSniffedPacket(const std::string& interfaceName, const SniffedPacket& packet) {
    std::cout << "[" << interfaceName << "] "
              << (packet.isOutgoing ? "TX" : "RX") << "  "
              << "type=" << etherTypeName(packet.etherType) << "  "
              << "size=" << packet.sizeBytes << " bytes  "
              << "src=" << macToString(packet.srcMac) << "  "
              << "dst=" << macToString(packet.dstMac)
              << std::endl;
}
