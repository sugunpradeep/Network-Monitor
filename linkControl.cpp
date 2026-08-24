#include "linkControl.h"

#include <cstring>
#include <iostream>
#include <net/if.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <unistd.h>

namespace linkControl {
    // modified from here: https://stackoverflow.com/a/17997505
    void setLinkState(const std::string& ifName, bool active) {
        struct ifreq ifr;
        int sockfd = socket(AF_INET, SOCK_DGRAM, 0);

        if (sockfd < 0) {
            std::cerr << "ERROR: Failed to create socket for setting link up" << std::endl;
            return;
        }

        memset(&ifr, 0, sizeof ifr);
        strncpy(ifr.ifr_name, ifName.c_str(), IFNAMSIZ);

        if (active) {
            ifr.ifr_flags |= IFF_UP;
        } else {
            ifr.ifr_flags &= ~IFF_UP;
        }

        ioctl(sockfd, SIOCSIFFLAGS, &ifr);
        close(sockfd);
    }
}
