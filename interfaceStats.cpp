#include "interfaceStats.h"
#include "netUtil.h"

#include <cstdlib>
#include <fcntl.h>
#include <unistd.h>
#include <utility>

bool InterfaceMonitor::init(std::string ifName, std::vector<stat_file> filesToMonitor) {
    this->interfaceName = std::move(ifName);

    if (!netUtil::interfaceExists(interfaceName)) {
        std::cerr << "ERROR: Interface " << interfaceName << " does not exist" << std::endl;
        return false;
    }

    const std::string path = "/sys/class/net/" + interfaceName;
    statFiles = std::move(filesToMonitor);

    // Populate file descriptors
    for (auto& statFile : statFiles) {
        statFile.fd = open((path + "/" + statFile.name).c_str(), O_RDONLY);
        if (statFile.fd == -1) {
            std::cerr << "ERROR: Failed to open file " << path << std::endl;
            return false;
        }
    }

    return true;
}

void InterfaceMonitor::shutdown() {
    for (auto& statFile : statFiles) {
        if (statFile.fd != -1) {
            close(statFile.fd);
            statFile.fd = -1;
        }
    }
}

void InterfaceMonitor::readStats() {
    for (auto& statFile : statFiles) {
        if (statFile.fd == -1) {
            std::cerr << "ERROR: File descriptor not set for file " << statFile.name << std::endl;
            continue;
        }
        lseek(statFile.fd, 0, SEEK_SET);

        char buffer[1024];
        ssize_t bytesRead = read(statFile.fd, buffer, sizeof(buffer));
        if (bytesRead == -1) {
            std::cerr << "ERROR: Failed to readStats from file " << statFile.name << std::endl;
            exit(1);
        }
        // remove trailing newline
        statFile.content = std::string(buffer, bytesRead - 1);
    }

    std::cout << *this << std::endl;
}

bool InterfaceMonitor::isUp() {
    // check if interface is up from /sys/class/net/<interface>/operstate
    const std::string path = "/sys/class/net/" + interfaceName + "/operstate";
    int fd = open(path.c_str(), O_RDONLY);
    if (fd == -1) {
        std::cerr << "ERROR: Failed to open file " << path << std::endl;
        return false;
    }

    char buffer[1024];
    ssize_t bytesRead = read(fd, buffer, sizeof(buffer));
    if (bytesRead == -1) {
        std::cerr << "ERROR: Failed to readStats from file " << path << std::endl;
        exit(1);
    }
    // remove trailing newline
    const std::string content = std::string(buffer, bytesRead - 1);
    close(fd);

    return content == "up";
}

std::ostream& operator<<(std::ostream& os, const InterfaceMonitor& monitor) {
    os << "Interface: " << monitor.interfaceName << " ";
    int filesPerLine = 4;
    int filesPrinted = 1;   // start at 1 to account for interface name
    for (const auto& statFile : monitor.statFiles) {
        if (filesPrinted % filesPerLine == 0) {
            os << std::endl;
        }
        const std::string statname = statFile.name.substr(statFile.name.find_last_of('/') + 1);
        os << statname << ": " << statFile.content << " ";
        filesPrinted++;
    }
    os << std::endl;
    return os;
}
