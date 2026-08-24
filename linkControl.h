#pragma once

#include <string>

// Forces a network interface's IFF_UP flag via ioctl(SIOCSIFFLAGS). Used by
// "monitor" mode to bring a link back up automatically once it's detected down.
namespace linkControl {
    void setLinkState(const std::string& ifName, bool active);
}
